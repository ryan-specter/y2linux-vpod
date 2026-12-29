package org.vpod.classic;

import android.app.Activity;
import android.app.AlertDialog;
import android.content.Intent;
import android.content.SharedPreferences;
import android.graphics.Color;
import android.media.AudioFormat;
import android.media.AudioManager;
import android.media.AudioTrack;
import android.net.Uri;
import android.os.Build;
import android.os.Bundle;
import android.view.Gravity;
import android.view.KeyEvent;
import android.view.View;
import android.view.WindowManager;
import android.widget.FrameLayout;
import android.widget.TextView;
import android.widget.Toast;

import java.io.File;
import java.io.FileInputStream;
import java.io.FileOutputStream;
import java.io.IOException;
import java.nio.charset.Charset;
import java.util.ArrayList;
import java.util.List;

public class MainActivity extends Activity implements VpodView.EventListener {
    static {
        System.loadLibrary("vpodrunner");
    }

    private static native boolean nativeStart(String body, String disk, String tmp, String log, String mode);
    static native void nativeSendKey(int key);
    private static native void nativeStop();
    private static native int nativeGetCapabilities();
    private static native String nativeExtensionCmd(String tool, String verb, String arg);

    private static final int REQ_SYNC_TREE = 1001;
    private static final String PREFS = "vpod_prefs";
    private static final String PREF_SYSTEM = "guest_system";
    private static final String PREF_MODE = "emu_mode";

    private static final String[] SYSTEM_LABELS = { "RepriseOS", "Rockbox", "OSOS", "PodBox", "RockPod" };
    private static final String[] SYSTEM_FILES  = { "reprise.bin", "rockbox.bin", "osos.bin", "podbox.bin", "rockpod.bin" };

    private VpodView view;
    private final StringBuilder status = new StringBuilder("Starting vPod…");
    private volatile boolean audioRunning;
    private volatile int audioRateHz = 44100;
    private volatile float audioGain = 1.0f;
    private volatile boolean restartAudio;
    private Thread audioThread;
    private SharedPreferences prefs;

    @Override
    protected void onCreate(Bundle savedInstanceState) {
        super.onCreate(savedInstanceState);
        prefs = getSharedPreferences(PREFS, MODE_PRIVATE);
        getWindow().addFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON);
        getWindow().addFlags(WindowManager.LayoutParams.FLAG_FULLSCREEN);

        FrameLayout root = new FrameLayout(this);
        view = new VpodView(this);
        view.setEventListener(this);
        root.addView(view, new FrameLayout.LayoutParams(
                FrameLayout.LayoutParams.MATCH_PARENT, FrameLayout.LayoutParams.MATCH_PARENT));

        TextView menuPill = new TextView(this);
        menuPill.setText("vPod");
        menuPill.setTextColor(Color.argb(220, 232, 238, 246));
        menuPill.setTextSize(12f);
        menuPill.setPadding(24, 10, 24, 10);
        menuPill.setBackgroundColor(Color.argb(120, 28, 34, 42));
        menuPill.setOnClickListener(v -> showControlsMenu());
        FrameLayout.LayoutParams lp = new FrameLayout.LayoutParams(
                FrameLayout.LayoutParams.WRAP_CONTENT, FrameLayout.LayoutParams.WRAP_CONTENT);
        lp.gravity = Gravity.TOP | Gravity.END;
        lp.setMargins(0, 16, 16, 0);
        root.addView(menuPill, lp);

        setContentView(root);
        hideSystemUi();
        startRunner();
    }

    private void hideSystemUi() {
        if (Build.VERSION.SDK_INT >= 19) {
            getWindow().getDecorView().setSystemUiVisibility(
                    View.SYSTEM_UI_FLAG_IMMERSIVE_STICKY
                    | View.SYSTEM_UI_FLAG_FULLSCREEN
                    | View.SYSTEM_UI_FLAG_HIDE_NAVIGATION
                    | View.SYSTEM_UI_FLAG_LAYOUT_STABLE
                    | View.SYSTEM_UI_FLAG_LAYOUT_FULLSCREEN
                    | View.SYSTEM_UI_FLAG_LAYOUT_HIDE_NAVIGATION);
        }
    }

    @Override
    public void onWindowFocusChanged(boolean hasFocus) {
        super.onWindowFocusChanged(hasFocus);
        if (hasFocus) hideSystemUi();
    }

    private File findData(String name) {
        File ext = getExternalFilesDir(null);
        if (ext != null) {
            File f = new File(ext, name);
            if (f.isFile()) return f;
        }
        File internal = getFilesDir();
        File f = new File(internal, name);
        if (f.isFile()) return f;
        return null;
    }

    private void showControlsMenu() {
        final String curSys = prefs.getString(PREF_SYSTEM, "reprise.bin");
        final String curMode = prefs.getString(PREF_MODE, "performance");
        final List<String> items = new ArrayList<>();
        final List<Runnable> actions = new ArrayList<>();

        for (int i = 0; i < SYSTEM_FILES.length; i++) {
            final String file = SYSTEM_FILES[i];
            final String label = SYSTEM_LABELS[i];
            boolean present = (findData(file) != null) || i < 2;
            if (!present) continue;
            String mark = file.equals(curSys) ? " [active]" : "";
            items.add("System: " + label + mark);
            actions.add(() -> {
                prefs.edit().putString(PREF_SYSTEM, file).apply();
                Toast.makeText(this, "Restart vPod to boot " + label, Toast.LENGTH_SHORT).show();
            });
        }

        final String nextMode = "accurate".equals(curMode) ? "performance" : "accurate";
        items.add("Mode: " + ("accurate".equals(curMode) ? "Accurate -> Performance" : "Performance -> Accurate"));
        actions.add(() -> {
            prefs.edit().putString(PREF_MODE, nextMode).apply();
            Toast.makeText(this, "Mode saved (" + nextMode + "). Restart vPod to apply.", Toast.LENGTH_SHORT).show();
        });

        items.add("Sync Media Folder to iTunesDB");
        actions.add(this::launchFolderSync);

        items.add("YouTube Music (Host Bridge)");
        actions.add(() -> runExtBridge("iridium-youtube-ctl", "auth-state", "YouTube Music"));

        items.add("Get More Extensions");
        actions.add(() -> runExtBridge("iridium-extension-catalog", "update", "Get More"));

        new AlertDialog.Builder(this)
                .setTitle("vPod Controls")
                .setItems(items.toArray(new String[0]), (d, which) -> actions.get(which).run())
                .setNegativeButton("Close", null)
                .show();
    }

    private void runExtBridge(final String tool, final String verb, final String label) {
        new Thread(() -> {
            final String res = nativeExtensionCmd(tool, verb, "");
            runOnUiThread(() -> new AlertDialog.Builder(this)
                    .setTitle(label)
                    .setMessage(res == null || res.isEmpty() ? "No response from " + tool : res)
                    .setPositiveButton("OK", null)
                    .show());
        }, "vpod-ext").start();
    }

    private void launchFolderSync() {
        if (Build.VERSION.SDK_INT >= 21) {
            Intent i = new Intent(Intent.ACTION_OPEN_DOCUMENT_TREE);
            i.addFlags(Intent.FLAG_GRANT_READ_URI_PERMISSION | Intent.FLAG_GRANT_PERSISTABLE_URI_PERMISSION);
            try {
                startActivityForResult(i, REQ_SYNC_TREE);
                return;
            } catch (Exception ignored) { }
        }
        File ext = getExternalFilesDir("SyncDrop");
        Toast.makeText(this, "Place audio files in " + (ext != null ? ext.getAbsolutePath() : "SyncDrop"), Toast.LENGTH_LONG).show();
    }

    @Override
    protected void onActivityResult(int requestCode, int resultCode, Intent data) {
        super.onActivityResult(requestCode, resultCode, data);
        if (requestCode == REQ_SYNC_TREE && resultCode == RESULT_OK && data != null) {
            Uri tree = data.getData();
            if (tree != null) {
                File out = new File(getExternalFilesDir(null) != null ? getExternalFilesDir(null) : getFilesDir(), "sync-source.uri");
                try (FileOutputStream fos = new FileOutputStream(out)) {
                    fos.write((tree.toString() + "\n").getBytes(Charset.forName("UTF-8")));
                    Toast.makeText(this, "Sync folder saved for iTunesDB hook", Toast.LENGTH_SHORT).show();
                } catch (IOException e) {
                    Toast.makeText(this, "Sync hook failed: " + e.getMessage(), Toast.LENGTH_SHORT).show();
                }
            }
        }
    }

    private void startAudioReader(final String audioFifoPath) {
        audioRunning = true;
        audioThread = new Thread(() -> {
            File fifo = new File(audioFifoPath);
            while (audioRunning && !fifo.exists()) {
                try { Thread.sleep(100); } catch (InterruptedException e) { return; }
            }
            if (!audioRunning) return;
            AudioTrack track = null;
            int activeRate = 0;
            byte[] buf = new byte[4096];
            try (FileInputStream in = new FileInputStream(fifo)) {
                while (audioRunning) {
                    int n = in.read(buf);
                    if (n <= 0) break;
                    if (track == null || restartAudio || activeRate != audioRateHz) {
                        if (track != null) { track.stop(); track.release(); }
                        activeRate = Math.max(8000, Math.min(96000, audioRateHz));
                        restartAudio = false;
                        int minBuf = AudioTrack.getMinBufferSize(
                                activeRate, AudioFormat.CHANNEL_OUT_STEREO, AudioFormat.ENCODING_PCM_16BIT);
                        track = new AudioTrack(
                                AudioManager.STREAM_MUSIC, activeRate,
                                AudioFormat.CHANNEL_OUT_STEREO, AudioFormat.ENCODING_PCM_16BIT,
                                Math.max(minBuf, 8192), AudioTrack.MODE_STREAM);
                        track.setStereoVolume(audioGain, audioGain);
                        track.play();
                    }
                    track.setStereoVolume(audioGain, audioGain);
                    track.write(buf, 0, n);
                }
            } catch (IOException ignored) {
            } finally {
                if (track != null) { track.stop(); track.release(); }
            }
        }, "vpod-audio");
        audioThread.start();
    }

    @Override
    public void onAudioRate(int rateHz) {
        if (rateHz >= 8000 && rateHz <= 96000 && rateHz != audioRateHz) {
            audioRateHz = rateHz;
            restartAudio = true;
        }
    }

    @Override
    public void onVolume(int packedCb) {
        int leftCb = packedCb & 0xffff;
        audioGain = (leftCb == 0xffff) ? 0f : (float) Math.pow(10.0, -(leftCb / 200.0));
    }

    private void startRunner() {
        final String chosen = prefs.getString(PREF_SYSTEM, "reprise.bin");
        final String mode = prefs.getString(PREF_MODE, "performance");
        File body = findData(chosen);
        if (body == null) body = findData("reprise.bin");
        final File disk = findData("disk.img");
        final File tmp = new File(getFilesDir(), "run");
        if (!tmp.exists()) tmp.mkdirs();
        if (body == null || disk == null) {
            String ext = getExternalFilesDir(null) != null
                    ? getExternalFilesDir(null).getAbsolutePath()
                    : getFilesDir().getAbsolutePath();
            status.setLength(0);
            status.append("Missing Classic data.\n\nPush reprise.bin (or rockbox.bin) and disk.img to:\n")
                    .append(ext)
                    .append("\n\nThen restart vPod.");
            view.setStatus(status.toString());
            return;
        }
        final String tmpPath = tmp.getAbsolutePath();
        final String bodyPath = body.getAbsolutePath();
        File extDir = getExternalFilesDir(null);
        final String logPath = new File(extDir != null ? extDir : tmp, "runner.log").getAbsolutePath();
        Thread t = new Thread(() -> {
            boolean ok = nativeStart(bodyPath, disk.getAbsolutePath(), tmpPath, logPath, mode);
            if (!ok) {
                runOnUiThread(() -> {
                    status.setLength(0);
                    status.append("The Classic runner did not start.\nSee ").append(logPath);
                    view.setStatus(status.toString());
                });
                return;
            }
            view.startReader(tmpPath + File.separator + "frames.fifo");
            startAudioReader(tmpPath + File.separator + "audio.fifo");
        }, "vpod-start");
        t.start();
    }

    @Override
    public boolean dispatchKeyEvent(KeyEvent event) {
        if (view != null && view.handleKeyEvent(event)) return true;
        return super.dispatchKeyEvent(event);
    }

    @Override
    public void onBackPressed() {
        if (view != null) view.sendMenu();
    }

    @Override
    protected void onDestroy() {
        audioRunning = false;
        if (view != null) view.stopReader();
        nativeStop();
        super.onDestroy();
    }
}
