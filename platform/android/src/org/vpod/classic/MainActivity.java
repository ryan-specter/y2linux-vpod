package org.vpod.classic;

import android.app.Activity;
import android.app.AlertDialog;
import android.content.Intent;
import android.content.SharedPreferences;
import android.content.res.Configuration;
import android.graphics.Color;
import android.graphics.drawable.GradientDrawable;
import android.media.AudioFormat;
import android.media.AudioManager;
import android.media.AudioTrack;
import android.media.session.MediaSession;
import android.media.session.PlaybackState;
import android.net.Uri;
import android.os.Build;
import android.os.Bundle;
import android.os.Environment;
import android.os.Looper;
import android.provider.Settings;
import android.util.Log;
import android.util.TypedValue;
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
import java.security.MessageDigest;
import java.security.NoSuchAlgorithmException;
import java.util.ArrayList;
import java.util.List;

public class MainActivity extends Activity implements VpodView.EventListener {
    private static boolean crashGuardInstalled = false;

    static {
        installVendorPriorityCrashGuard();
        System.loadLibrary("vpodrunner");
    }

    /**
     * MediaTek Android 17 (Titan 2 / Titan 2 Elite) spawns vendor HandlerThreads
     * (FramePolicy and other framework threads) that call
     * Process.setThreadPriority(-2) inside HandlerThread.run(), throwing
     * SecurityException("Cannot set priority to -2") under the app sandbox.
     * Catch and swallow only those non-UI vendor priority SecurityExceptions
     * before Android's KillApplicationHandler terminates the process.
     */
    private static synchronized void installVendorPriorityCrashGuard() {
        if (crashGuardInstalled) return;
        crashGuardInstalled = true;
        final Thread.UncaughtExceptionHandler prev = Thread.getDefaultUncaughtExceptionHandler();
        Thread.setDefaultUncaughtExceptionHandler((t, e) -> {
            if (isHarmlessVendorPriorityCrash(t, e)) {
                Log.w("vPod", "Swallowed vendor thread priority exception on "
                        + (t != null ? t.getName() : "unknown") + ": " + e);
                return;
            }
            if (prev != null) prev.uncaughtException(t, e);
        });
    }

    private static boolean isHarmlessVendorPriorityCrash(Thread t, Throwable e) {
        if (t == Looper.getMainLooper().getThread()) return false;
        String tn = (t == null || t.getName() == null) ? "" : t.getName();
        if (tn.contains("FramePolicy") || tn.contains("FrameTracker")) return true;
        for (Throwable cur = e; cur != null; cur = cur.getCause()) {
            if (cur instanceof SecurityException) {
                String msg = cur.getMessage();
                if (msg != null && msg.contains("Cannot set priority")) return true;
                for (StackTraceElement ste : cur.getStackTrace()) {
                    if ("android.os.Process".equals(ste.getClassName())
                            && "setThreadPriority".equals(ste.getMethodName())) {
                        return true;
                    }
                }
            }
        }
        return false;
    }

    private static native boolean nativeStart(String body, String disk, String fw, String tmp, String log, String mode);
    static native void nativeSendKey(int key);
    static native void nativeSendKeys(String keys);
    static native void nativeSendWheelPos(int pos);
    static native void nativeWheelLift();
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
    private TextView menuControl;
    private MediaSession mediaSession;
    private final StringBuilder status = new StringBuilder("Starting vPod…");
    private volatile boolean audioRunning;
    private volatile int audioRateHz = 44100;
    private volatile float audioGain = 1.0f;
    private volatile boolean restartAudio;
    private Thread audioThread;
    private SharedPreferences prefs;
    private File driveFolder;
    private boolean bundledResourceValid;
    private String systemLabel = "RepriseOS";

    @Override
    protected void onCreate(Bundle savedInstanceState) {
        installVendorPriorityCrashGuard();
        super.onCreate(savedInstanceState);
        prefs = getSharedPreferences(PREFS, MODE_PRIVATE);
        getWindow().addFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON);
        getWindow().addFlags(WindowManager.LayoutParams.FLAG_FULLSCREEN);
        if (Build.VERSION.SDK_INT >= 28) {
            WindowManager.LayoutParams lp = getWindow().getAttributes();
            lp.layoutInDisplayCutoutMode = WindowManager.LayoutParams.LAYOUT_IN_DISPLAY_CUTOUT_MODE_SHORT_EDGES;
            getWindow().setAttributes(lp);
        }

        FrameLayout root = new FrameLayout(this);
        view = new VpodView(this);
        view.setEventListener(this);
        view.setNightMode(isNightMode());
        driveFolder = resolveDriveFolder();
        extractBundledAssets();
        view.setDriveLabel(driveFolder != null ? driveFolder.getAbsolutePath() : "");
        root.addView(view, new FrameLayout.LayoutParams(
                FrameLayout.LayoutParams.MATCH_PARENT, FrameLayout.LayoutParams.MATCH_PARENT));

        if (!view.isLegacy240p()) {
            menuControl = new TextView(this);
            menuControl.setGravity(Gravity.CENTER);
            menuControl.setOnClickListener(v -> showControlsMenu());
            menuControl.setOnLongClickListener(v -> {
                if (view != null) view.sendMenu();
                return true;
            });
            menuControl.setElevation(dp(4));
            FrameLayout.LayoutParams lp = new FrameLayout.LayoutParams(
                    FrameLayout.LayoutParams.WRAP_CONTENT, FrameLayout.LayoutParams.WRAP_CONTENT);
            lp.gravity = Gravity.TOP | Gravity.END;
            lp.setMargins(0, dp(14), dp(14), 0);
            root.addView(menuControl, lp);
            applyControlOverlayStyle();
        }

        setContentView(root);
        hideSystemUi();
        setupMediaSession();
        startRunner();
    }

    /**
     * Wire Android MediaSession (notification / lock-screen / headset / BT /
     * Android Auto head-unit buttons) onto the Classic Mikey Remote input path.
     */
    private void setupMediaSession() {
        if (Build.VERSION.SDK_INT < 21) return;
        try {
            mediaSession = new MediaSession(this, "vPod");
            mediaSession.setFlags(MediaSession.FLAG_HANDLES_MEDIA_BUTTONS
                    | MediaSession.FLAG_HANDLES_TRANSPORT_CONTROLS);
            mediaSession.setCallback(new MediaSession.Callback() {
                @Override public void onPlay() { if (view != null) view.sendPlayPause(); }
                @Override public void onPause() { if (view != null) view.sendPlayPause(); }
                @Override public void onStop() { if (view != null) view.sendPlayPause(); }
                @Override public void onSkipToNext() { if (view != null) view.sendNext(); }
                @Override public void onSkipToPrevious() { if (view != null) view.sendPrev(); }
            });
            PlaybackState state = new PlaybackState.Builder()
                    .setActions(PlaybackState.ACTION_PLAY
                            | PlaybackState.ACTION_PAUSE
                            | PlaybackState.ACTION_PLAY_PAUSE
                            | PlaybackState.ACTION_SKIP_TO_NEXT
                            | PlaybackState.ACTION_SKIP_TO_PREVIOUS)
                    .setState(PlaybackState.STATE_PLAYING, 0L, 1.0f)
                    .build();
            mediaSession.setPlaybackState(state);
            mediaSession.setActive(true);
        } catch (Exception e) {
            Log.w("vPod", "MediaSession unavailable: " + e);
        }
    }

    private boolean isNightMode() {
        int uiMode = getResources().getConfiguration().uiMode & Configuration.UI_MODE_NIGHT_MASK;
        return uiMode == Configuration.UI_MODE_NIGHT_YES;
    }

    private int dp(int v) {
        return (int) TypedValue.applyDimension(TypedValue.COMPLEX_UNIT_DIP, v, getResources().getDisplayMetrics());
    }

    private void applyControlOverlayStyle() {
        if (menuControl == null || view == null) return;
        boolean night = isNightMode();
        boolean compact = view.isCompactSquareForm();
        GradientDrawable bg = new GradientDrawable();
        if (compact) {
            // Subtle AssistiveTouch-like floating disc for square/compact devices.
            bg.setShape(GradientDrawable.OVAL);
            bg.setColor(Color.argb(88, 28, 32, 38));
            bg.setStroke(dp(1), Color.argb(90, 230, 236, 245));
            menuControl.setBackground(bg);
            menuControl.setText("◎");
            menuControl.setTextSize(15f);
            menuControl.setTextColor(Color.argb(185, 240, 244, 250));
            int sz = dp(36);
            menuControl.setPadding(0, 0, 0, 0);
            FrameLayout.LayoutParams lp = (FrameLayout.LayoutParams) menuControl.getLayoutParams();
            lp.width = sz;
            lp.height = sz;
            menuControl.setLayoutParams(lp);
        } else {
            // Sleek pill above the portrait Classic fascia.
            bg.setShape(GradientDrawable.RECTANGLE);
            bg.setCornerRadius(dp(16));
            bg.setColor(night ? Color.argb(150, 28, 28, 34) : Color.argb(175, 252, 251, 255));
            bg.setStroke(dp(1), night ? Color.argb(55, 255, 255, 255) : Color.argb(40, 20, 20, 30));
            menuControl.setBackground(bg);
            menuControl.setText("Controls");
            menuControl.setTextSize(12f);
            menuControl.setTextColor(night ? Color.rgb(245, 245, 247) : Color.rgb(28, 28, 30));
            menuControl.setPadding(dp(14), dp(6), dp(14), dp(6));
            FrameLayout.LayoutParams lp = (FrameLayout.LayoutParams) menuControl.getLayoutParams();
            lp.width = FrameLayout.LayoutParams.WRAP_CONTENT;
            lp.height = FrameLayout.LayoutParams.WRAP_CONTENT;
            menuControl.setLayoutParams(lp);
        }
    }

    @Override
    public void onConfigurationChanged(Configuration newConfig) {
        super.onConfigurationChanged(newConfig);
        boolean night = (newConfig.uiMode & Configuration.UI_MODE_NIGHT_MASK) == Configuration.UI_MODE_NIGHT_YES;
        if (view != null) view.setNightMode(night);
        applyControlOverlayStyle();
        hideSystemUi();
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

    private File resolveDriveFolder() {
        File shared = null;
        File root = Environment.getExternalStorageDirectory();
        if (root != null) shared = new File(root, "vPod");
        if (ensureFolder(shared)) return shared;
        File ext = getExternalFilesDir(null);
        if (ext == null) ext = getFilesDir();
        File appExternal = new File(ext, "vPod");
        if (ensureFolder(appExternal)) return appExternal;
        File internal = new File(getFilesDir(), "vPod");
        ensureFolder(internal);
        return internal;
    }

    private static final String CLASSIC_RESOURCE_SHA256 =
            "9450c5b51f8785d41c1eef041eac3c7a521d0b325d730f591759b49d041086aa";

    private static String fileSha256(File file) throws IOException, NoSuchAlgorithmException {
        MessageDigest hash = MessageDigest.getInstance("SHA-256");
        try (FileInputStream input = new FileInputStream(file)) {
            byte[] buf = new byte[32768];
            int n;
            while ((n = input.read(buf)) != -1) hash.update(buf, 0, n);
        }
        StringBuilder value = new StringBuilder(64);
        for (byte b : hash.digest()) value.append(String.format(java.util.Locale.ROOT, "%02x", b & 0xff));
        return value.toString();
    }

    /** Replace the private resource seed only after the complete asset is verified. */
    private void extractClassicResource(File base) {
        File out = new File(base, "classic-rsrc.img");
        File temp = null;
        try {
            if (out.isFile() && CLASSIC_RESOURCE_SHA256.equals(fileSha256(out))) {
                bundledResourceValid = true;
                return;
            }
            try (java.io.InputStream input = getAssets().open("classic-rsrc.img")) {
                temp = File.createTempFile("classic-rsrc-", ".tmp", base);
                try (FileOutputStream output = new FileOutputStream(temp)) {
                    byte[] buf = new byte[32768];
                    int n;
                    while ((n = input.read(buf)) != -1) output.write(buf, 0, n);
                    output.getFD().sync();
                }
            }
            if (!CLASSIC_RESOURCE_SHA256.equals(fileSha256(temp))) {
                throw new IOException("Classic resource checksum mismatch");
            }
            if (!temp.renameTo(out)) throw new IOException("Cannot install Classic resources");
            bundledResourceValid = true;
        } catch (IOException | NoSuchAlgorithmException e) {
            Log.w("vPod", "Classic resources unavailable: " + e);
        } finally {
            if (temp != null && temp.exists() && !temp.delete()) {
                Log.w("vPod", "Could not remove temporary Classic resources");
            }
        }
    }

    private void extractBundledAssets() {
        try {
            File base = getFilesDir();
            extractClassicResource(base);
            String[] assets = { "reprise.bin", "osos.bin", "rockbox.bin", "rockpod.bin" };
            for (String name : assets) {
                File out = new File(base, name);
                if (out.exists() && out.length() > 0) continue;
                try (java.io.InputStream is = getAssets().open(name);
                     FileOutputStream fos = new FileOutputStream(out)) {
                    byte[] buf = new byte[32768];
                    int n;
                    while ((n = is.read(buf)) > 0) fos.write(buf, 0, n);
                } catch (IOException ignored) { }
            }
            // Seed bundled RepriseOS .rvx extensions into <driveFolder>/Reprise/Extensions/
            File extTarget = (driveFolder != null)
                    ? new File(new File(driveFolder, "Reprise"), "Extensions")
                    : new File(base, "extensions");
            extTarget.mkdirs();
            String[] extFiles = getAssets().list("extensions");
            if (extFiles != null) {
                for (String name : extFiles) {
                    File out = new File(extTarget, name);
                    if (out.exists() && out.length() > 0) continue;
                    try (java.io.InputStream is = getAssets().open("extensions/" + name);
                         FileOutputStream fos = new FileOutputStream(out)) {
                        byte[] buf = new byte[8192];
                        int n;
                        while ((n = is.read(buf)) > 0) fos.write(buf, 0, n);
                    } catch (IOException ignored) { }
                }
            }
        } catch (Exception ignored) { }
    }

    private boolean ensureFolder(File dir) {
        if (dir == null) return false;
        try {
            if (!dir.isDirectory() && !dir.mkdirs()) return false;
            File probe = new File(dir, ".vpod-write-test");
            if (!probe.exists() && !probe.createNewFile()) return false;
            boolean ok = dir.canWrite() && probe.canWrite();
            probe.delete();
            if (!ok) return false;
            new File(dir, "Music").mkdirs();
            new File(dir, "Movies").mkdirs();
            new File(dir, "iPod_Control").mkdirs();
            return true;
        } catch (Exception ignored) {
            return false;
        }
    }

    private File findData(String name) {
        File ext = getExternalFilesDir(null);
        if (ext != null) {
            File f = new File(ext, name);
            if (f.isFile()) return f;
            if (driveFolder != null) {
                f = new File(driveFolder.getParentFile() != null ? driveFolder.getParentFile() : driveFolder, name);
                if (f.isFile()) return f;
                f = new File(driveFolder, name);
                if (f.isFile()) return f;
            }
        }
        File internal = getFilesDir();
        File f = new File(internal, name);
        if (f.isFile()) return f;
        return null;
    }

    private boolean folderHasContent(File dir) {
        if (dir == null || !dir.isDirectory()) return false;
        File[] files = dir.listFiles();
        if (files == null) return false;
        for (File f : files) {
            String n = f.getName();
            if (n.startsWith(".vpod-")) continue;
            if (f.isDirectory()) {
                if (folderHasContent(f)) return true;
            } else if (!n.startsWith(".") && f.length() >= 0) {
                return true;
            }
        }
        return false;
    }

    private void requestAllFilesAccess() {
        if (Build.VERSION.SDK_INT >= 30) {
            try {
                Intent i = new Intent(Settings.ACTION_MANAGE_APP_ALL_FILES_ACCESS_PERMISSION);
                i.setData(Uri.parse("package:" + getPackageName()));
                startActivity(i);
                return;
            } catch (Exception ignored) { }
        }
        Toast.makeText(this, "Folder: " + (driveFolder != null ? driveFolder.getAbsolutePath() : "unavailable"),
                Toast.LENGTH_LONG).show();
    }

    private void showControlsMenu() {
        final String curSys = prefs.getString(PREF_SYSTEM, "reprise.bin");
        final String curMode = prefs.getString(PREF_MODE, "performance");
        final List<String> items = new ArrayList<>();
        final List<Runnable> actions = new ArrayList<>();

        items.add("Menu / Back");
        actions.add(() -> { if (view != null) view.sendMenu(); });
        items.add("Play / Pause");
        actions.add(() -> { if (view != null) view.sendPlayPause(); });
        items.add("Hold Switch: " + (view != null && view.isHoldOn() ? "ON -> OFF" : "OFF -> ON"));
        actions.add(() -> { if (view != null) view.toggleHold(); });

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

        items.add("Drive folder: " + (driveFolder != null ? driveFolder.getAbsolutePath() : "unavailable"));
        actions.add(this::requestAllFilesAccess);

        items.add("Sync Media Folder to iTunesDB");
        actions.add(this::launchFolderSync);

        items.add("YouTube Music");
        actions.add(this::showYouTubeDialog);

        items.add("Get More Extensions");
        actions.add(this::showGetMoreCatalog);

        new AlertDialog.Builder(this)
                .setTitle("vPod Controls")
                .setItems(items.toArray(new String[0]), (d, which) -> actions.get(which).run())
                .setNegativeButton("Close", null)
                .show();
    }

    private void showYouTubeDialog() {
        String summary = VpodAndroidBridge.youtubeStatusSummary(this);
        new AlertDialog.Builder(this)
                .setTitle("YouTube Music")
                .setMessage(summary)
                .setPositiveButton("Search YouTube Music", (d, w) -> {
                    final android.widget.EditText input = new android.widget.EditText(this);
                    input.setHint("Song or artist...");
                    new AlertDialog.Builder(this)
                            .setTitle("Search YouTube Music")
                            .setView(input)
                            .setPositiveButton("Search", (d2, w2) -> {
                                final String q = input.getText().toString().trim();
                                if (q.isEmpty()) return;
                                Toast.makeText(this, "Searching YouTube Music…", Toast.LENGTH_SHORT).show();
                                new Thread(() -> {
                                    String msg;
                                    try {
                                        msg = VpodAndroidBridge.youtubeSearch(q);
                                    } catch (Exception e) {
                                        msg = "YouTube Music search failed: " + e.getMessage();
                                    }
                                    final String out = msg;
                                    runOnUiThread(() -> new AlertDialog.Builder(this)
                                            .setTitle("YouTube Music Results")
                                            .setMessage(out)
                                            .setPositiveButton("OK", null)
                                            .show());
                                }, "vpod-yt").start();
                            })
                            .setNegativeButton("Cancel", null)
                            .show();
                })
                .setNegativeButton("Close", null)
                .show();
    }

    private void showGetMoreCatalog() {
        Toast.makeText(this, "Loading RepriseOS extension catalog…", Toast.LENGTH_SHORT).show();
        final File extDir = (driveFolder != null)
                ? new File(new File(driveFolder, "Reprise"), "Extensions")
                : new File(getFilesDir(), "extensions");
        new Thread(() -> {
            try {
                final List<VpodAndroidBridge.CatalogItem> items = VpodAndroidBridge.fetchExtensionCatalog(extDir);
                final String[] labels = new String[items.size()];
                for (int i = 0; i < items.size(); i++) {
                    VpodAndroidBridge.CatalogItem it = items.get(i);
                    labels[i] = it.name + (it.version.isEmpty() ? "" : " " + it.version)
                            + (it.installed ? " [Installed]" : "");
                }
                runOnUiThread(() -> new AlertDialog.Builder(this)
                        .setTitle("Get More Extensions (" + items.size() + ")")
                        .setItems(labels, (d, which) -> {
                            final VpodAndroidBridge.CatalogItem chosen = items.get(which);
                            Toast.makeText(this, "Installing " + chosen.name + "…", Toast.LENGTH_SHORT).show();
                            new Thread(() -> {
                                String msg;
                                try {
                                    File saved = VpodAndroidBridge.downloadExtension(chosen, extDir);
                                    msg = "Installed " + chosen.name + " to " + saved.getName()
                                            + ". Restart vPod to load.";
                                } catch (Exception e) {
                                    msg = "Install failed: " + e.getMessage();
                                }
                                final String fmsg = msg;
                                runOnUiThread(() -> Toast.makeText(this, fmsg, Toast.LENGTH_LONG).show());
                            }, "vpod-ext-dl").start();
                        })
                        .setNegativeButton("Close", null)
                        .show());
            } catch (Exception e) {
                runOnUiThread(() -> new AlertDialog.Builder(this)
                        .setTitle("Get More Extensions")
                        .setMessage("Could not load catalog: " + e.getMessage())
                        .setPositiveButton("OK", null)
                        .show());
            }
        }, "vpod-catalog").start();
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
                File base = getExternalFilesDir(null);
                File out = new File(base != null ? base : getFilesDir(), "sync-source.uri");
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
            byte[] buf = new byte[8192];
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
                                Math.max(minBuf, 16384), AudioTrack.MODE_STREAM);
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

    @Override
    public void onBacklight(int level) {
        boolean phoneHost = (getResources().getConfiguration().smallestScreenWidthDp < 600);
        if (view != null) view.setBacklightLevel(level);
        if (!phoneHost) return;
        float brightness = (level <= 0) ? 0.05f : Math.max(0.05f, Math.min(1.0f, level / 32f));
        try {
            WindowManager.LayoutParams lp = getWindow().getAttributes();
            lp.screenBrightness = brightness;
            getWindow().setAttributes(lp);
        } catch (Exception ignored) { }
    }

    private void startRunner() {
        final String chosen = prefs.getString(PREF_SYSTEM, "reprise.bin");
        final String mode = prefs.getString(PREF_MODE, "performance");
        File body = findData(chosen);
        if (body == null) body = findData("reprise.bin");
        if (driveFolder == null) driveFolder = resolveDriveFolder();
        for (int i = 0; i < SYSTEM_LABELS.length; i++) {
            if (SYSTEM_FILES[i].equals(chosen)) systemLabel = SYSTEM_LABELS[i];
        }
        view.setSystemLabel(systemLabel);
        final File legacyDisk = findData("disk.img");
        final boolean useFolder = folderHasContent(driveFolder) || legacyDisk == null;
        final File disk = useFolder ? driveFolder : legacyDisk;
        final File tmp = new File(getFilesDir(), "run");
        if (!tmp.exists()) tmp.mkdirs();
        if (body == null || disk == null) {
            String ext = getExternalFilesDir(null) != null
                    ? getExternalFilesDir(null).getAbsolutePath()
                    : getFilesDir().getAbsolutePath();
            status.setLength(0);
            status.append("Missing Classic data.\n\nAdd reprise.bin to:\n")
                    .append(ext)
                    .append("\n\nThe drive folder is:\n")
                    .append(driveFolder != null ? driveFolder.getAbsolutePath() : "unavailable")
                    .append("\n\nThen restart vPod.");
            view.setStatus(status.toString());
            return;
        }
        final String tmpPath = tmp.getAbsolutePath();
        final String bodyPath = body.getAbsolutePath();
        final String diskPath = disk.getAbsolutePath();
        File fwFile = findData("classic-rsrc.img");
        if (fwFile != null && fwFile.equals(new File(getFilesDir(), "classic-rsrc.img"))
                && !bundledResourceValid) fwFile = null;
        if (fwFile == null) fwFile = findData("Firmware-38.9.0.5");
        final String fwPath = (fwFile != null) ? fwFile.getAbsolutePath() : "";
        File extDir = getExternalFilesDir(null);
        final String logPath = new File(extDir != null ? extDir : tmp, "runner.log").getAbsolutePath();
        Thread t = new Thread(() -> {
            boolean ok = nativeStart(bodyPath, diskPath, fwPath, tmpPath, logPath, mode);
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
        if (mediaSession != null) {
            mediaSession.setActive(false);
            mediaSession.release();
            mediaSession = null;
        }
        if (view != null) view.stopReader();
        nativeStop();
        super.onDestroy();
    }
}
