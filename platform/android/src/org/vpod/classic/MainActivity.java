package org.vpod.classic;

import android.app.Activity;
import android.os.Bundle;
import android.view.KeyEvent;
import android.view.View;
import android.view.WindowManager;
import java.io.File;

public class MainActivity extends Activity {
    static {
        System.loadLibrary("vpodrunner");
    }

    private static native boolean nativeStart(String body, String disk, String tmp, String log);
    static native void nativeSendKey(int key);
    private static native void nativeStop();

    private VpodView view;
    private final StringBuilder status = new StringBuilder("Starting vPod…");

    @Override
    protected void onCreate(Bundle savedInstanceState) {
        super.onCreate(savedInstanceState);
        getWindow().addFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON);
        getWindow().addFlags(WindowManager.LayoutParams.FLAG_FULLSCREEN);
        view = new VpodView(this);
        setContentView(view);
        hideSystemUi();
        startRunner();
    }

    private void hideSystemUi() {
        getWindow().getDecorView().setSystemUiVisibility(
                View.SYSTEM_UI_FLAG_IMMERSIVE_STICKY
                | View.SYSTEM_UI_FLAG_FULLSCREEN
                | View.SYSTEM_UI_FLAG_HIDE_NAVIGATION
                | View.SYSTEM_UI_FLAG_LAYOUT_STABLE
                | View.SYSTEM_UI_FLAG_LAYOUT_FULLSCREEN
                | View.SYSTEM_UI_FLAG_LAYOUT_HIDE_NAVIGATION);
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

    private void startRunner() {
        final File body = findData("reprise.bin");
        final File disk = findData("disk.img");
        final File tmp = new File(getFilesDir(), "run");
        if (!tmp.exists()) tmp.mkdirs();
        if (body == null || disk == null) {
            String ext = getExternalFilesDir(null) != null
                    ? getExternalFilesDir(null).getAbsolutePath()
                    : getFilesDir().getAbsolutePath();
            status.setLength(0);
            status.append("Missing Classic data.\n\nPush reprise.bin and disk.img to:\n")
                    .append(ext)
                    .append("\n\nThen restart vPod.");
            view.setStatus(status.toString());
            return;
        }
        final String tmpPath = tmp.getAbsolutePath();
        File extDir = getExternalFilesDir(null);
        final String logPath = new File(extDir != null ? extDir : tmp, "runner.log").getAbsolutePath();
        Thread t = new Thread(() -> {
            boolean ok = nativeStart(body.getAbsolutePath(), disk.getAbsolutePath(),
                    tmpPath, logPath);
            if (!ok) {
                runOnUiThread(() -> {
                    status.setLength(0);
                    status.append("The Classic runner did not start.\nSee ")
                            .append(logPath);
                    view.setStatus(status.toString());
                });
                return;
            }
            view.startReader(tmpPath + File.separator + "frames.fifo");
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
        if (view != null) view.stopReader();
        nativeStop();
        super.onDestroy();
    }
}
