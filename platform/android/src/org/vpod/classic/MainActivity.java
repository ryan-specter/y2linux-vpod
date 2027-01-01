package org.vpod.classic;

import android.app.Activity;
import android.app.AlertDialog;
import android.content.BroadcastReceiver;
import android.content.Context;
import android.content.Intent;
import android.content.IntentFilter;
import android.content.SharedPreferences;
import android.content.res.Configuration;
import android.database.Cursor;
import android.graphics.Color;
import android.graphics.drawable.GradientDrawable;
import android.media.AudioFormat;
import android.media.AudioManager;
import android.media.AudioTrack;
import android.media.session.MediaSession;
import android.media.session.PlaybackState;
import android.net.Uri;
import android.os.BatteryManager;
import android.os.Build;
import android.os.Bundle;
import android.os.Environment;
import android.os.Handler;
import android.os.Looper;
import android.os.SystemClock;
import android.os.VibrationEffect;
import android.os.Vibrator;
import android.provider.DocumentsContract;
import android.provider.Settings;
import android.util.Log;
import android.util.TypedValue;
import android.view.Gravity;
import android.view.HapticFeedbackConstants;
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
    private static native void nativeSaveForRestart();
    private static native int nativeGetCapabilities();
    private static native String nativeGuid();
    private static native String nativeExtensionCmd(String tool, String verb, String arg);
    private static native void nativeSetHostPower(String path);

    private static final int REQ_SYNC_TREE = 1001;
    private static final int REQ_DRIVE_TREE = 1002;
    private static final int REQ_GAME_FILE = 1003;
    private static final String PREFS = "vpod_prefs";
    private static final String PREF_SYSTEM = "guest_system";
    private static final String PREF_MODE = "emu_mode";
    private static final String PREF_STORAGE_ASKED = "storage_asked";
    private static final String PREF_BATTERY = "battery_passthrough";
    private static final String PREF_DRIVE_LOCATION = "drive_location";
    private static final String PREF_ONBOARDED = "storage_onboarded";
    private static final String PREF_FRESH_PENDING = "fresh_pending";
    /** The RepriseOS toggle: iPod Classic boots RepriseOS (on) or the stock firmware (off). */
    private static final String PREF_REPRISEOS = "repriseos";
    /** True when this APK carries the store-flavour marker (no RepriseOS toggle). */
    private boolean storeFlavour;
    /** The runner and its drive belong to the process, so they are set up once. */
    private static boolean runnerStarted;
    /** Only RepriseOS writes its settings on sleep and wakes again afterwards. */
    private static boolean savesInBackground;
    private boolean restarting;

    private VpodView view;
    private TextView menuControl;
    private MediaSession mediaSession;
    private final StringBuilder status = new StringBuilder("Starting vPod…");
    private volatile boolean audioRunning;
    private volatile int audioRateHz = 44100;
    private volatile float audioGain = 1.0f;
    /** Guest volume drives the phone's media volume; AudioTrack stays full scale. */
    private volatile boolean deviceVolumeSynced;
    private AudioManager audioManager;
    private int lastMediaVolume = -1;
    private volatile boolean restartAudio;
    private Thread audioThread;
    private SharedPreferences prefs;
    private File driveFolder;
    private boolean bundledResourceValid;
    private String systemLabel = "iPod Classic";
    private boolean waitingForStorage;
    private boolean askedFromMenu;
    private boolean pendingDrivePick;
    private File powerFile;
    private boolean batteryRegistered;
    private String lastPowerJson;
    private final Handler batteryHandler = new Handler(Looper.getMainLooper());

    private final BroadcastReceiver batteryReceiver = new BroadcastReceiver() {
        @Override public void onReceive(Context context, Intent intent) {
            applyBattery(intent);
        }
    };

    private final Runnable batteryTick = new Runnable() {
        @Override public void run() {
            refreshBattery();
            batteryHandler.postDelayed(this, 1000);
        }
    };

    @Override
    protected void onCreate(Bundle savedInstanceState) {
        installVendorPriorityCrashGuard();
        super.onCreate(savedInstanceState);
        prefs = getSharedPreferences(PREFS, MODE_PRIVATE);
        audioManager = (AudioManager) getSystemService(AUDIO_SERVICE);
        powerFile = new File(new File(getFilesDir(), "run"), "power.json");
        startBattery();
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
        // Without all-files access the shared /vPod folder and a card's real
        // path are unreachable, so ask once before the first start picks a drive.
        if (Build.VERSION.SDK_INT >= 30 && !runnerStarted && !Environment.isExternalStorageManager()
                && !prefs.getBoolean(PREF_STORAGE_ASKED, false)) {
            prefs.edit().putBoolean(PREF_STORAGE_ASKED, true).apply();
            new AlertDialog.Builder(this)
                    .setTitle("Where should vPod keep its drive?")
                    .setMessage("vPod's own folder is private to the app. With all-files access, the vPod folder on your phone's storage works too, where you can copy music into it — and you can pick a folder or a microSD card: the folder itself becomes the vPod drive and vPod keeps its metadata in .vpod-store inside it. Avoid picking your Music library folder.")
                    .setCancelable(false)
                    .setPositiveButton("Allow", (d, w) -> {
                        waitingForStorage = true;
                        if (!requestAllFilesAccess()) begin();
                    })
                    .setNeutralButton("Pick a folder or card…", (d, w) -> {
                        waitingForStorage = true;
                        pendingDrivePick = true;
                        if (!requestAllFilesAccess()) begin();
                    })
                    .setNegativeButton("Not now", (d, w) -> begin())
                    .show();
            return;
        }
        begin();
    }

    /** Pick the drive, install bundled firmware and start the guest. */
    private void begin() {
        waitingForStorage = false;
        driveFolder = resolveDriveFolder();
        if (pendingDrivePick) {
            pendingDrivePick = false;
            openDrivePicker();
            return;
        }
        applyFreshPending();
        extractBundledAssets();
        view.setDriveLabel(driveFolder.getAbsolutePath());
        // The onboarding question runs once, before the first start on a drive
        // that already holds content: keep everything, or start fresh.
        if (!prefs.getBoolean(PREF_ONBOARDED, false) && DriveSetup.driveHasContent(driveFolder)) {
            askKeepOrFresh(driveFolder, isAppOwnedDrive(driveFolder),
                    () -> {
                        prefs.edit().putBoolean(PREF_ONBOARDED, true).apply();
                        startRunner();
                    });
            return;
        }
        prefs.edit().putBoolean(PREF_ONBOARDED, true).apply();
        startRunner();
    }

    /** Apply a fresh start queued from the Controls menu, before the runner opens the drive. */
    private void applyFreshPending() {
        if (!prefs.getBoolean(PREF_FRESH_PENDING, false)) return;
        prefs.edit().putBoolean(PREF_FRESH_PENDING, false).commit();
        try {
            DriveSetup.startFresh(driveFolder, isAppOwnedDrive(driveFolder));
        } catch (IOException e) {
            Toast.makeText(this, e.getMessage(), Toast.LENGTH_LONG).show();
        }
    }

    private boolean batteryEnabled() {
        return prefs.getBoolean(PREF_BATTERY, true);
    }

    /** Follow the phone's battery and charger state for the runner's power file. */
    private void startBattery() {
        if (batteryRegistered) return;
        try {
            IntentFilter filter = new IntentFilter(Intent.ACTION_BATTERY_CHANGED);
            if (Build.VERSION.SDK_INT >= 33) {
                registerReceiver(batteryReceiver, filter, Context.RECEIVER_NOT_EXPORTED);
            } else {
                registerReceiver(batteryReceiver, filter);
            }
            batteryRegistered = true;
        } catch (Exception e) {
            Log.w("vPod", "Battery receiver unavailable: " + e);
            refreshBattery();
        }
    }

    /** Map one battery broadcast into the runner's host power file. */
    private void applyBattery(Intent b) {
        if (powerFile == null) return;
        VpodBattery state;
        if (b == null) {
            state = VpodBattery.ABSENT;
        } else {
            state = VpodBattery.fromBroadcast(batteryEnabled(),
                    b.getBooleanExtra(BatteryManager.EXTRA_PRESENT, true),
                    b.getIntExtra(BatteryManager.EXTRA_LEVEL, -1),
                    b.getIntExtra(BatteryManager.EXTRA_SCALE, 0),
                    b.getIntExtra(BatteryManager.EXTRA_STATUS, BatteryManager.BATTERY_STATUS_UNKNOWN),
                    b.getIntExtra(BatteryManager.EXTRA_PLUGGED, 0),
                    b.getIntExtra(BatteryManager.EXTRA_VOLTAGE, -1));
        }
        String json = state.toJson();
        if (!json.equals(lastPowerJson)) {
            try {
                state.write(powerFile);
                lastPowerJson = json;
            } catch (IOException e) {
                Log.w("vPod", "power file: " + e);
            }
        }
        nativeSetHostPower(powerFile.getAbsolutePath());
    }

    private void refreshBattery() {
        Intent b = null;
        try {
            b = registerReceiver(null, new IntentFilter(Intent.ACTION_BATTERY_CHANGED));
        } catch (Exception ignored) { }
        applyBattery(b);
    }

    @Override
    protected void onResume() {
        super.onResume();
        if (waitingForStorage) begin();
        // Access granted from the Controls menu: move to the shared drive.
        else if (askedFromMenu && Environment.isExternalStorageManager()) restart();
        askedFromMenu = false;
    }

    /** Wake the guest that onStop put to sleep. */
    @Override
    protected void onStart() {
        super.onStart();
        if (savesInBackground) nativeSendKey('W');
        batteryHandler.removeCallbacks(batteryTick);
        batteryHandler.postDelayed(batteryTick, 1000);
    }

    /**
     * Android may end a background app without onDestroy, so the guest saves
     * its settings now. The runner skips this while music plays.
     */
    @Override
    protected void onStop() {
        batteryHandler.removeCallbacks(batteryTick);
        if (savesInBackground && !restarting && !isFinishing()) nativeSendKey('S');
        super.onStop();
    }

    /**
     * Save the drive and start again in a new process. The runner cannot be
     * started twice in one process, so the new activity is requested only
     * after the guest has saved its settings and the drive is flushed.
     */
    private void restart() {
        if (restarting) return;
        restarting = true;
        final Runnable relaunch = () -> {
            startActivity(Intent.makeRestartActivityTask(getComponentName()));
            android.os.Process.killProcess(android.os.Process.myPid());
        };
        if (!runnerStarted) {
            relaunch.run();
            return;
        }
        Toast.makeText(this, "Saving and restarting…", Toast.LENGTH_LONG).show();
        new Thread(() -> {
            nativeSaveForRestart();
            runOnUiThread(relaunch);
        }, "vpod-restart").start();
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
        // A folder the user picked through the onboarding or the Controls menu
        // wins: the folder itself is the drive with metadata in .vpod-store
        // (legacy nested .vpod-store/drive is still used). A place that is
        // gone or not vPod's falls back.
        String saved = prefs.getString(PREF_DRIVE_LOCATION, "");
        if (!saved.isEmpty()) {
            try {
                return DriveSetup.claimStore(new File(saved));
            } catch (IOException e) {
                Toast.makeText(this, "vPod's folder there is not usable ("
                        + e.getMessage() + "); using the app folder", Toast.LENGTH_LONG).show();
            }
        }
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

    /** True when the drive is a folder the app made itself, not a user-picked
     * store: a fresh start may empty the whole folder. */
    private static boolean isAppOwnedDrive(File drive) {
        return !DriveSetup.isStoreDrive(drive);
    }

    /** Open the system folder picker for the drive location. */
    private void openDrivePicker() {
        try {
            startActivityForResult(new Intent(Intent.ACTION_OPEN_DOCUMENT_TREE), REQ_DRIVE_TREE);
            return;
        } catch (Exception ignored) { }
        Toast.makeText(this, "This Android offers no folder picker", Toast.LENGTH_LONG).show();
    }

    /** The real folder a SAF tree points at, when all-files access can reach it. */
    private String pathFromTreeUri(Uri tree) {
        String id = DocumentsContract.getTreeDocumentId(tree);
        int colon = id.indexOf(':');
        if (colon < 0) return null;
        String volume = id.substring(0, colon);
        String rest = id.substring(colon + 1);
        String base;
        if ("primary".equals(volume)) {
            File root = Environment.getExternalStorageDirectory();
            if (root == null) return null;
            base = root.getAbsolutePath();
        } else {
            base = "/storage/" + volume;
        }
        return rest.isEmpty() ? base : new File(base, rest).getPath();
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
            // Only this method writes these copies, so the bundle always wins.
            List<String> bundled = java.util.Arrays.asList(getAssets().list(""));
            storeFlavour = VpodSystems.storeFlavour(bundled);
            List<String> bodies = new java.util.ArrayList<>(java.util.Arrays.asList(VpodSystems.FILES));
            bodies.add(VpodSystems.STOCK_FILE);   // the RepriseOS toggle's stock body
            for (String name : bodies) {
                if (bundled.contains(name)) DriveSetup.refresh(getAssets()::open, name, new File(base, name));
            }
        } catch (IOException e) {
            Log.e("vPod", "Cannot install bundled firmware", e);
        }
    }

    /**
     * Write what the guest expects on its drive. Runs before the runner opens
     * the folder; a failure is logged and the guest still starts.
     */
    private void prepareDrive(File body) {
        String applied = pendingInstallNames();
        try {
            DriveSetup.applyImports(driveFolder);
            // Get More game/app/click-wheel downloads and removals apply for
            // every guest; extensions wait for prepareReprise below.
            DriveSetup.applyCatalog(driveFolder);
            String name = body.getName();
            if (!"reprise.bin".equals(name) && !"osos.bin".equals(name)) return;
            DriveSetup.seedPreferences(getAssets()::open, driveFolder);
            if ("reprise.bin".equals(name)) {
                DriveSetup.prepareReprise(getAssets()::open, getAssets().list("extensions"), body, driveFolder);
            }
        } catch (IOException e) {
            Log.e("vPod", "Cannot prepare the drive", e);
        }
        buildLibrary();
        announceAppliedInstalls(applied);
    }

    /** Names of the extensions waiting in the pending folder, without .rvx. */
    private String pendingInstallNames() {
        return driveFolder == null ? "" : VpodNotices.pendingNames(DriveSetup.pending(driveFolder));
    }

    /**
     * The done-notice: the restart completed the installs this app had asked
     * about (docs/GUEST-RESTART-NOTICES.md). Empty names mean nothing was
     * pending, so there is nothing to announce.
     */
    private void announceAppliedInstalls(String names) {
        if (names.isEmpty()) return;
        runOnUiThread(() -> Toast.makeText(this, VpodNotices.doneLine(names), Toast.LENGTH_LONG).show());
    }

    /** Index the drive's media folders into its iTunesDB with podium-library. */
    private void buildLibrary() {
        File state = DriveSetup.stateDir(driveFolder);
        state.mkdirs();
        File log = new File(state, "library.log");
        List<String> cmd = new ArrayList<>(java.util.Arrays.asList(
                getApplicationInfo().nativeLibraryDir + "/libvpodlibrary.so",
                "--no-yt-originals", "--guid", nativeGuid()));
        if (new File(driveFolder, "iPod_Control/iTunes/iTunesDB").length() == 0) cmd.add("--force");
        cmd.add(driveFolder.getAbsolutePath());
        cmd.add(new File(state, "library.manifest").getAbsolutePath());
        if (DriveSetup.isRootStore(driveFolder)) {
            // The selected folder is the whole drive; podium-library skips
            // game sounds, voice memos and non-Music iPod_Control data.
            cmd.add(driveFolder.getAbsolutePath());
        } else {
            for (String dir : new String[] { "Music", "Audiobooks", "Movies", "iPod_Control/Music" }) {
                File f = new File(driveFolder, dir);
                if (f.isDirectory()) cmd.add(f.getAbsolutePath());
            }
        }
        try {
            // redirectOutput(File) needs API 26, so the output is copied here.
            Process proc = new ProcessBuilder(cmd).redirectErrorStream(true).start();
            DriveSetup.copy(proc.getInputStream(), log);
            int rc = proc.waitFor();
            if (rc != 0) Log.w("vPod", "Library build failed (" + rc + "), see " + log);
        } catch (IOException | InterruptedException e) {
            Log.w("vPod", "Library build failed: " + e);
        }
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

    /** Open the all-files access page; false when this Android has none. */
    private boolean requestAllFilesAccess() {
        if (Build.VERSION.SDK_INT >= 30) {
            try {
                Intent i = new Intent(Settings.ACTION_MANAGE_APP_ALL_FILES_ACCESS_PERMISSION);
                i.setData(Uri.parse("package:" + getPackageName()));
                startActivity(i);
                return true;
            } catch (Exception ignored) { }
        }
        Toast.makeText(this, "Folder: " + (driveFolder != null ? driveFolder.getAbsolutePath() : "unavailable"),
                Toast.LENGTH_LONG).show();
        return false;
    }

    /** Fold the removed stock-firmware row into iPod Classic and carry the
     * RepriseOS toggle state over, once per process. */
    private void migrateSystemChoice() {
        String stored = prefs.getString(PREF_SYSTEM, null);
        if (stored == null) return;
        SharedPreferences.Editor e = prefs.edit();
        boolean changed = false;
        if (VpodSystems.startsStockFirmware(stored)) {
            e.putBoolean(PREF_REPRISEOS, false);
            changed = true;
        }
        String canon = VpodSystems.canonicalFile(stored);
        if (!canon.equals(stored)) {
            e.putString(PREF_SYSTEM, canon);
            changed = true;
        }
        if (changed) e.apply();
    }

    private void showControlsMenu() {
        migrateSystemChoice();
        final String curSys = prefs.getString(PREF_SYSTEM, VpodSystems.DEFAULT_FILE);
        final boolean repriseos = prefs.getBoolean(PREF_REPRISEOS, true);
        final String curMode = prefs.getString(PREF_MODE, "performance");
        final List<String> items = new ArrayList<>();
        final List<Runnable> actions = new ArrayList<>();

        items.add("Menu / Back");
        actions.add(() -> { if (view != null) view.sendMenu(); });
        items.add("Play / Pause");
        actions.add(() -> { if (view != null) view.sendPlayPause(); });
        items.add("Hold Switch: " + (view != null && view.isHoldOn() ? "ON -> OFF" : "OFF -> ON"));
        actions.add(() -> { if (view != null) view.toggleHold(); });
        items.add("Battery passthrough: " + (batteryEnabled() ? "ON -> OFF" : "OFF -> ON"));
        actions.add(() -> {
            prefs.edit().putBoolean(PREF_BATTERY, !batteryEnabled()).commit();
            refreshBattery();
        });

        for (int i = 0; i < VpodSystems.FILES.length; i++) {
            final String file = VpodSystems.FILES[i];
            final String label = VpodSystems.LABELS[i];
            boolean present = (findData(file) != null) || i < 2;
            if (!present) continue;
            String mark = file.equals(curSys) ? " [active]" : "";
            items.add("System: " + label + mark);
            actions.add(() -> {
                // commit(): the process ends right after this.
                prefs.edit().putString(PREF_SYSTEM, file).commit();
                restart();
            });
        }

        // The RepriseOS toggle decides what iPod Classic boots. Store builds
        // never offer it; elsewhere the stock body must be present for the
        // off state to boot anything.
        if (!storeFlavour && VpodSystems.DEFAULT_FILE.equals(curSys) && findData(VpodSystems.STOCK_FILE) != null) {
            items.add("RepriseOS: " + (repriseos ? "ON -> OFF" : "OFF -> ON"));
            actions.add(() -> {
                prefs.edit().putBoolean(PREF_REPRISEOS, !repriseos).commit();
                restart();
            });
        }

        final String nextMode = "accurate".equals(curMode) ? "performance" : "accurate";
        items.add("Mode: " + ("accurate".equals(curMode) ? "Accurate -> Performance" : "Performance -> Accurate"));
        actions.add(() -> {
            prefs.edit().putString(PREF_MODE, nextMode).commit();
            restart();
        });

        items.add("Drive folder: " + (driveFolder != null ? driveFolder.getAbsolutePath() : "unavailable"));
        actions.add(this::showDriveMenu);

        items.add("Import Music Folder");
        actions.add(this::launchFolderSync);

        items.add("Restart vPod");
        actions.add(this::restart);

        items.add("Get More…");
        actions.add(this::showGetMoreCatalog);

        new AlertDialog.Builder(this)
                .setTitle("vPod Controls")
                .setItems(items.toArray(new String[0]), (d, which) -> actions.get(which).run())
                .setNegativeButton("Close", null)
                .show();
    }

    /** The vPod drive: pick a folder or a microSD card, use the app folder, or
     * start fresh. Only vPod's own drive files are ever erased. */
    private void showDriveMenu() {
        final boolean allFiles = Build.VERSION.SDK_INT < 30 || Environment.isExternalStorageManager();
        List<String> items = new ArrayList<>();
        List<Runnable> actions = new ArrayList<>();
        items.add("Choose a folder or microSD…" + (allFiles ? "" : " (needs all-files access)"));
        actions.add(() -> {
            if (!allFiles) {
                boolean had = false;
                askedFromMenu = requestAllFilesAccess() && !had;
                return;
            }
            openDrivePicker();
        });
        items.add("Use the app folder");
        actions.add(() -> {
            prefs.edit().putString(PREF_DRIVE_LOCATION, "").commit();
            Toast.makeText(this, "vPod uses its own folder again", Toast.LENGTH_SHORT).show();
            restart();
        });
        items.add("Start fresh…");
        actions.add(() -> {
            if (driveFolder == null) return;
            confirmStartFresh(driveFolder, isAppOwnedDrive(driveFolder), this::restart);
        });
        new AlertDialog.Builder(this)
                .setTitle("vPod Drive")
                .setItems(items.toArray(new String[0]), (d, which) -> actions.get(which).run())
                .setNegativeButton("Close", null)
                .show();
    }

    /** Onboarding question: keep what is on the drive (recommended), or start
     * fresh. A fresh start is only ever this explicit choice. */
    private void askKeepOrFresh(File drive, boolean appOwned, Runnable afterKeep) {
        new AlertDialog.Builder(this)
                .setTitle("Keep what's on this drive?")
                .setMessage("Everything stays as it is — recommended. Start fresh only when you want an empty drive: that erases the files in the selected vPod drive folder (or vPod's own app folder).")
                .setPositiveButton("Keep Everything", (d, w) -> {
                    prefs.edit().putBoolean(PREF_ONBOARDED, true).apply();
                    afterKeep.run();
                })
                .setNegativeButton("Start Fresh…", (d, w) -> confirmStartFresh(drive, appOwned, afterKeep))
                .show();
    }

    /** Second, destructive confirmation before anything is erased. */
    private void confirmStartFresh(File drive, boolean appOwned, Runnable afterKeep) {
        new AlertDialog.Builder(this)
                .setTitle("Start fresh from an empty drive?")
                .setMessage("The selected vPod drive folder is emptied: music, videos, photos, extensions, settings and any other files in it are erased. Use a dedicated folder for vPod.")
                .setPositiveButton("Erase vPod's Drive Files", (d, w) -> {
                    // A running guest owns the drive: queue the erase for the
                    // next start, after it has saved its settings.
                    if (runnerStarted) {
                        prefs.edit().putBoolean(PREF_FRESH_PENDING, true).commit();
                        restart();
                        return;
                    }
                    runFreshNow(drive, appOwned, afterKeep);
                })
                .setNegativeButton("Keep Everything", (d, w) -> {
                    prefs.edit().putBoolean(PREF_ONBOARDED, true).apply();
                    afterKeep.run();
                })
                .show();
    }

    private void runFreshNow(File drive, boolean appOwned, Runnable after) {
        new Thread(() -> {
            try {
                DriveSetup.startFresh(drive, appOwned);
            } catch (IOException e) {
                runOnUiThread(() -> Toast.makeText(this, e.getMessage(), Toast.LENGTH_LONG).show());
            }
            runOnUiThread(() -> {
                prefs.edit().putBoolean(PREF_ONBOARDED, true).apply();
                after.run();
            });
        }, "vpod-fresh").start();
    }

    /** Get More: click-wheel games, homebrew games and apps, and extensions. */
    private void showGetMoreCatalog() {
        Toast.makeText(this, "Loading the Get More catalog…", Toast.LENGTH_SHORT).show();
        new Thread(() -> {
            try {
                final List<VpodAndroidBridge.CatalogItem> items = VpodAndroidBridge.fetchCatalog(driveFolder);
                runOnUiThread(() -> showGetMoreKinds(items));
            } catch (Exception e) {
                runOnUiThread(() -> new AlertDialog.Builder(this)
                        .setTitle("Get More")
                        .setMessage("Could not load catalog: " + e.getMessage())
                        .setPositiveButton("OK", null)
                        .show());
            }
        }, "vpod-catalog").start();
    }

    /** First Get More page: the four catalog groups, like the Mac submenus. */
    private void showGetMoreKinds(final List<VpodAndroidBridge.CatalogItem> all) {
        final String[] kinds = {
                VpodAndroidBridge.KIND_CLICKWHEEL, VpodAndroidBridge.KIND_GAME,
                VpodAndroidBridge.KIND_APP, VpodAndroidBridge.KIND_EXTENSION};
        final String[] titles = {"Click-wheel Games", "Games", "Apps", "Extensions"};
        final List<String> labels = new ArrayList<>();
        final List<String> shownKinds = new ArrayList<>();
        final List<String> shownTitles = new ArrayList<>();
        for (int k = 0; k < kinds.length; k++) {
            int n = 0;
            for (VpodAndroidBridge.CatalogItem it : all) if (it.kind.equals(kinds[k])) n++;
            if (n == 0) continue;
            labels.add(titles[k] + " (" + n + ")");
            shownKinds.add(kinds[k]);
            shownTitles.add(titles[k]);
        }
        new AlertDialog.Builder(this)
                .setTitle("Get More…")
                .setItems(labels.toArray(new String[0]), (d, which) ->
                        showGetMoreKind(all, shownKinds.get(which), shownTitles.get(which)))
                .setNegativeButton("Close", null)
                .show();
    }

    /** Items of one Get More group, with state: installed or restart needed.
     * The Games group also offers Install from File… (unencrypted zip/.ipg). */
    private void showGetMoreKind(final List<VpodAndroidBridge.CatalogItem> all,
                                 final String kind, final String title) {
        final List<VpodAndroidBridge.CatalogItem> items = new ArrayList<>();
        for (VpodAndroidBridge.CatalogItem it : all) if (it.kind.equals(kind)) items.add(it);
        final boolean games = VpodAndroidBridge.KIND_GAME.equals(kind);
        final String[] labels = new String[items.size() + (games ? 1 : 0)];
        for (int i = 0; i < items.size(); i++) {
            VpodAndroidBridge.CatalogItem it = items.get(i);
            boolean pending = VpodAndroidBridge.pendingChange(driveFolder, it);
            String state = pending ? " [Restart needed]" : (it.installed ? " [Installed]" : "");
            labels[i] = it.name + (it.version.isEmpty() ? "" : " " + it.version) + state;
        }
        if (games) labels[items.size()] = "Install from File…";
        new AlertDialog.Builder(this)
                .setTitle(title + " (" + items.size() + ")")
                .setItems(labels, (d, which) -> {
                    if (games && which == items.size()) pickLocalGameFile();
                    else askGetMoreToggle(all, items.get(which));
                })
                .setNegativeButton("Back", (d, w) -> showGetMoreKinds(all))
                .show();
    }

    /** Games > Install from File…: an unencrypted zip or .ipg game bundle. */
    private void pickLocalGameFile() {
        Intent i = new Intent(Build.VERSION.SDK_INT >= 19
                ? Intent.ACTION_OPEN_DOCUMENT : Intent.ACTION_GET_CONTENT);
        i.addCategory(Intent.CATEGORY_OPENABLE);
        i.setType("*/*");
        try {
            startActivityForResult(i, REQ_GAME_FILE);
        } catch (Exception e) {
            Toast.makeText(this, "No file picker is available on this device.", Toast.LENGTH_LONG).show();
        }
    }

    /** Copy the picked file, check it, ask, stage it and offer the restart. */
    private void importLocalGame(final Uri uri) {
        Toast.makeText(this, "Checking the game file…", Toast.LENGTH_SHORT).show();
        new Thread(() -> {
            final File tmp = new File(getCacheDir(), "vpod-game-import");
            String err = null;
            VpodAndroidBridge.LocalBundle bundle = null;
            try {
                try (java.io.InputStream in = getContentResolver().openInputStream(uri);
                     FileOutputStream out = new FileOutputStream(tmp)) {
                    if (in == null) throw new IOException("Could not read that file.");
                    byte[] buf = new byte[32768];
                    int n;
                    while ((n = in.read(buf)) != -1) out.write(buf, 0, n);
                }
                bundle = VpodAndroidBridge.inspectLocalGame(tmp);
            } catch (Exception e) {
                err = e.getMessage() == null ? "That file is not a zip or .ipg game bundle." : e.getMessage();
            }
            final VpodAndroidBridge.LocalBundle found = bundle;
            final String why = err;
            runOnUiThread(() -> {
                if (found == null) {
                    Toast.makeText(this, why, Toast.LENGTH_LONG).show();
                    tmp.delete();
                    return;
                }
                new AlertDialog.Builder(this)
                        .setTitle(VpodNotices.installAskTitle(found.name))
                        .setMessage(VpodNotices.installBeforeBody())
                        .setPositiveButton(VpodNotices.installConfirmButton(), (d, w) -> {
                            Toast.makeText(this, "Installing " + found.name + "…", Toast.LENGTH_SHORT).show();
                            new Thread(() -> {
                                try {
                                    VpodAndroidBridge.installLocalGame(driveFolder, tmp);
                                    runOnUiThread(() -> offerInstallRestart(found.name));
                                } catch (Exception e) {
                                    runOnUiThread(() -> Toast.makeText(this,
                                            "Install failed: " + e.getMessage(), Toast.LENGTH_LONG).show());
                                } finally {
                                    tmp.delete();
                                }
                            }, "vpod-game-local").start();
                        })
                        .setNegativeButton("Not Now", (d, w) -> tmp.delete())
                        .show();
            });
        }, "vpod-game-check").start();
    }

    /** Confirm an install or a removal; it restarts the guest when chosen. */
    private void askGetMoreToggle(final List<VpodAndroidBridge.CatalogItem> all,
                                  final VpodAndroidBridge.CatalogItem item) {
        if (VpodAndroidBridge.pendingChange(driveFolder, item)) {
            offerRestart("Restart vPod to finish",
                    "The change to " + item.name + " is ready and waits for a restart.");
            return;
        }
        if (item.installed) {
            new AlertDialog.Builder(this)
                    .setTitle(VpodNotices.removeAskTitle(item.name))
                    .setMessage(VpodNotices.removeAskBody())
                    .setPositiveButton(VpodNotices.removeConfirmButton(), (d, w) -> {
                        Toast.makeText(this, "Removing " + item.name + "…", Toast.LENGTH_SHORT).show();
                        new Thread(() -> {
                            try {
                                VpodAndroidBridge.remove(item, driveFolder);
                                runOnUiThread(() -> offerRestart(
                                        "Finish removing " + item.name + "?",
                                        VpodNotices.removeAskBody()));
                            } catch (Exception e) {
                                runOnUiThread(() -> Toast.makeText(this,
                                        "Remove failed: " + e.getMessage(), Toast.LENGTH_LONG).show());
                            }
                        }, "vpod-remove").start();
                    })
                    .setNegativeButton("Not Now", null)
                    .show();
            return;
        }
        new AlertDialog.Builder(this)
                .setTitle(VpodNotices.installAskTitle(item.name))
                .setMessage(VpodNotices.installBeforeBody()
                        + (item.size > 0 ? "\n\nSize: " + (item.size / (1024 * 1024) + 1) + " MB" : ""))
                .setPositiveButton(VpodNotices.installConfirmButton(), (d, w) -> {
                    Toast.makeText(this, "Downloading " + item.name + "…", Toast.LENGTH_SHORT).show();
                    new Thread(() -> {
                        try {
                            VpodAndroidBridge.install(item, all, driveFolder);
                            runOnUiThread(() -> offerInstallRestart(item.name));
                        } catch (Exception e) {
                            runOnUiThread(() -> Toast.makeText(this,
                                    "Install failed: " + e.getMessage(), Toast.LENGTH_LONG).show());
                        }
                    }, "vpod-getmore-dl").start();
                })
                .setNegativeButton("Not Now", null)
                .show();
    }

    /**
     * Ask whether to restart now so the downloaded item reaches the guest
     * (docs/GUEST-RESTART-NOTICES.md: the install ask).
     */
    private void offerInstallRestart(String name) {
        offerRestart(VpodNotices.finishInstallTitle(name), VpodNotices.installAskBody());
    }

    /** The ask for an imported library batch. */
    private void offerImportRestart(int n) {
        offerRestart(VpodNotices.importAskTitle(n), VpodNotices.importAskBody());
    }

    /** Ask whether to restart now so staged files reach the guest. */
    private void offerRestart(String title, String body) {
        if (isFinishing()) return;
        new AlertDialog.Builder(this)
                .setTitle(title)
                .setMessage(body)
                .setPositiveButton("Restart now", (d, w) -> restart())
                .setNegativeButton("Later", null)
                .show();
    }

    /** True when the extension waits in the pending folder, not on the drive yet. */
    private boolean pendingOnly(String id) {
        return driveFolder != null
                && !new File(driveFolder, "Reprise/Extensions/" + id + ".rvx").isFile()
                && new File(DriveSetup.pending(driveFolder), id + ".rvx").isFile();
    }

    private void launchFolderSync() {
        if (Build.VERSION.SDK_INT >= 21) {
            Intent i = new Intent(Intent.ACTION_OPEN_DOCUMENT_TREE);
            try {
                startActivityForResult(i, REQ_SYNC_TREE);
                return;
            } catch (Exception ignored) { }
        }
        Toast.makeText(this, "Place audio files in " + new File(driveFolder, "Music"), Toast.LENGTH_LONG).show();
    }

    @Override
    protected void onActivityResult(int requestCode, int resultCode, Intent data) {
        super.onActivityResult(requestCode, resultCode, data);
        if (requestCode == REQ_GAME_FILE && resultCode == RESULT_OK && data != null) {
            final Uri uri = data.getData();
            if (uri != null) importLocalGame(uri);
            return;
        }
        if (requestCode == REQ_DRIVE_TREE && resultCode == RESULT_OK && data != null) {
            final Uri tree = data.getData();
            if (tree == null) return;
            new Thread(() -> {
                String err;
                try {
                    String path = pathFromTreeUri(tree);
                    if (path == null) throw new IOException("That folder's real path is not reachable");
                    if (Build.VERSION.SDK_INT >= 30 && !Environment.isExternalStorageManager())
                        throw new IOException("Allow all-files access so vPod can use the folder you picked");
                    File loc = new File(path);
                    File drive = DriveSetup.claimStore(loc);
                    prefs.edit().putString(PREF_DRIVE_LOCATION, loc.getAbsolutePath()).commit();
                    if (DriveSetup.driveHasContent(drive)) {
                        runOnUiThread(() -> askKeepOrFresh(drive, false, this::restart));
                        return;
                    }
                    runOnUiThread(this::restart);
                    return;
                } catch (Exception e) {
                    err = e.getMessage();
                }
                final String out = err;
                runOnUiThread(() -> Toast.makeText(this, out, Toast.LENGTH_LONG).show());
            }, "vpod-drive-pick").start();
        }
        if (requestCode == REQ_SYNC_TREE && resultCode == RESULT_OK && data != null) {
            final Uri tree = data.getData();
            if (tree == null) return;
            Toast.makeText(this, "Importing music…", Toast.LENGTH_SHORT).show();
            new Thread(() -> {
                String msg;
                try {
                    int n = importTree(tree, DocumentsContract.getTreeDocumentId(tree),
                            new File(DriveSetup.pending(driveFolder), "Music"));
                    if (n > 0) {
                        runOnUiThread(() -> offerImportRestart(n));
                        return;
                    }
                    msg = "No new MP3, M4A, M4B, WAV, M4V or MP4 files in that folder";
                } catch (Exception e) {
                    msg = "Import failed: " + e.getMessage();
                }
                final String out = msg;
                runOnUiThread(() -> Toast.makeText(this, out, Toast.LENGTH_LONG).show());
            }, "vpod-import").start();
        }
    }

    /**
     * Copy the media files podium-library reads from a picked folder into the
     * staging folder. Files already in the drive's Music folder are skipped.
     * Returns the number of files copied.
     */
    private int importTree(Uri tree, String docId, File dest) throws IOException {
        Uri children = DocumentsContract.buildChildDocumentsUriUsingTree(tree, docId);
        String[] cols = { DocumentsContract.Document.COLUMN_DOCUMENT_ID,
                DocumentsContract.Document.COLUMN_DISPLAY_NAME, DocumentsContract.Document.COLUMN_MIME_TYPE };
        int count = 0;
        try (Cursor c = getContentResolver().query(children, cols, null, null, null)) {
            while (c != null && c.moveToNext()) {
                String id = c.getString(0);
                String name = c.getString(1);
                if (name == null || name.startsWith(".") || name.contains("/")) continue;
                File out = new File(dest, name);
                if (DocumentsContract.Document.MIME_TYPE_DIR.equals(c.getString(2))) {
                    count += importTree(tree, id, out);
                } else if (name.toLowerCase(java.util.Locale.ROOT).matches(".*\\.(mp3|m4a|m4b|wav|m4v|mp4)")) {
                    out = new File(dest, DriveSetup.mediaName(name));
                    String rel = out.getPath().substring(DriveSetup.pending(driveFolder).getPath().length());
                    if (new File(driveFolder, rel).exists()) continue;
                    java.io.InputStream in = getContentResolver().openInputStream(
                            DocumentsContract.buildDocumentUriUsingTree(tree, id));
                    if (in == null) throw new IOException("Cannot open " + name);
                    DriveSetup.copy(in, out);
                    count++;
                }
            }
        }
        return count;
    }

    private static void releaseTrack(AudioTrack track) {
        if (track == null) return;
        try { track.stop(); } catch (Throwable ignored) { }
        try { track.release(); } catch (Throwable ignored) { }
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
                        releaseTrack(track);
                        track = null;
                        activeRate = Math.max(8000, Math.min(96000, audioRateHz));
                        restartAudio = false;
                        try {
                            int minBuf = AudioTrack.getMinBufferSize(
                                    activeRate, AudioFormat.CHANNEL_OUT_STEREO, AudioFormat.ENCODING_PCM_16BIT);
                            AudioTrack next = new AudioTrack(
                                    AudioManager.STREAM_MUSIC, activeRate,
                                    AudioFormat.CHANNEL_OUT_STEREO, AudioFormat.ENCODING_PCM_16BIT,
                                    Math.max(minBuf, 16384), AudioTrack.MODE_STREAM);
                            if (next.getState() == AudioTrack.STATE_INITIALIZED) {
                                next.setStereoVolume(audioGain, audioGain);
                                next.play();
                                track = next;
                            } else {
                                releaseTrack(next);
                            }
                        } catch (Throwable ignored) { }
                    }
                    if (track == null) continue;
                    try {
                        track.setStereoVolume(audioGain, audioGain);
                        if (track.write(buf, 0, n) < 0) {
                            releaseTrack(track);
                            track = null;
                        }
                    } catch (Throwable ignored) {
                        releaseTrack(track);
                        track = null;
                    }
                }
            } catch (IOException ignored) {
            } finally {
                releaseTrack(track);
            }
        }, "vpod-audio");
        audioThread.start();
    }

    private Vibrator guestVibrator;
    private long lastGuestClickMs;

    /** Guest piezo clicker pulse: (hz << 16) | duration_ms. No host-invented ticks. */
    @Override
    public void onGuestClick(int value) {
        long now = SystemClock.uptimeMillis();
        if (now - lastGuestClickMs < 18) return;
        lastGuestClickMs = now;
        int hz = (value >>> 16) & 0xffff;
        int durMs = value & 0xffff;
        if (guestVibrator == null) {
            try { guestVibrator = (Vibrator) getSystemService(VIBRATOR_SERVICE); } catch (Exception ignored) { }
        }
        try {
            if (guestVibrator != null && guestVibrator.hasVibrator()) {
                if (Build.VERSION.SDK_INT >= 26) {
                    VibrationEffect fx;
                    if (durMs >= 20) {
                        fx = VibrationEffect.createOneShot(Math.max(20, Math.min(durMs, 150)), 200);
                    } else if (hz > 0 && hz < 400) {
                        fx = VibrationEffect.createPredefined(VibrationEffect.EFFECT_CLICK);
                    } else {
                        fx = VibrationEffect.createPredefined(VibrationEffect.EFFECT_TICK);
                    }
                    guestVibrator.vibrate(fx);
                } else {
                    guestVibrator.vibrate(durMs >= 20 ? 30 : 8);
                }
                return;
            }
        } catch (Exception ignored) { }
        if (view != null) {
            view.performHapticFeedback(durMs >= 20
                    ? HapticFeedbackConstants.VIRTUAL_KEY : HapticFeedbackConstants.CLOCK_TICK);
        }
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
        syncDeviceVolume(leftCb);
        // When the media stream follows the guest, AudioTrack stays at full
        // scale so the volume is not lowered twice.
        audioGain = deviceVolumeSynced ? 1.0f
                : (leftCb == 0xffff) ? 0f : (float) Math.pow(10.0, -(leftCb / 200.0));
    }

    /**
     * Map the guest's attenuation (hundredths of a decade: gain = 10^(-cb/200))
     * to the phone's media volume on a 60 dB taper, so changing volume in the
     * guest or with the phone's volume keys moves the Android device volume
     * as well. Falls back to AudioTrack gain if the stream cannot be set.
     */
    private void syncDeviceVolume(int leftCb) {
        if (audioManager == null) {
            deviceVolumeSynced = false;
            return;
        }
        try {
            int max = audioManager.getStreamMaxVolume(AudioManager.STREAM_MUSIC);
            int min = Build.VERSION.SDK_INT >= 28
                    ? audioManager.getStreamMinVolume(AudioManager.STREAM_MUSIC) : 0;
            float frac;
            if (leftCb == 0xffff) {
                frac = 0f;
            } else {
                float db = -(leftCb / 20.0f);
                frac = Math.max(0f, Math.min(1f, 1f + db / 60f));
            }
            int idx = min + Math.round(frac * (max - min));
            if (idx != lastMediaVolume) {
                audioManager.setStreamVolume(AudioManager.STREAM_MUSIC, idx, 0);
                lastMediaVolume = idx;
            }
            deviceVolumeSynced = true;
        } catch (Exception e) {
            deviceVolumeSynced = false;
        }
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

    /**
     * The guest (op 33) asked the host to finish its staged installs and
     * restart. Answered with the notify notice plus the restart only when
     * files actually wait in the pending folder; with nothing pending there
     * is nothing to finish and the guest keeps running.
     */
    @Override
    public void onGuestInstallRequest() {
        String names = pendingInstallNames();
        if (names.isEmpty()) return;
        Toast.makeText(this, VpodNotices.guestRequestBefore(names), Toast.LENGTH_LONG).show();
        restart();
    }

    private void startRunner() {
        migrateSystemChoice();
        final String chosen = prefs.getString(PREF_SYSTEM, VpodSystems.DEFAULT_FILE);
        final boolean repriseos = prefs.getBoolean(PREF_REPRISEOS, true);
        final String mode = prefs.getString(PREF_MODE, "performance");
        final String bodyName = VpodSystems.bodyFile(chosen, repriseos);
        File body = findData(bodyName);
        if (body == null) body = findData(VpodSystems.DEFAULT_FILE);
        if (driveFolder == null) driveFolder = resolveDriveFolder();
        systemLabel = VpodSystems.labelFor(chosen);
        view.setSystemLabel(systemLabel);
        final File legacyDisk = findData("disk.img");
        final boolean useFolder = folderHasContent(driveFolder) || legacyDisk == null;
        final File disk = useFolder ? driveFolder : legacyDisk;
        final File tmp = new File(getFilesDir(), "run");
        if (!tmp.exists()) tmp.mkdirs();
        powerFile = new File(tmp, "power.json");
        refreshBattery();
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
        final File bodyFile = body;
        final boolean first = !runnerStarted;
        runnerStarted = true;
        if (first) savesInBackground = "reprise.bin".equals(body.getName());
        Thread t = new Thread(() -> {
            if (first && useFolder) prepareDrive(bodyFile);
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
        if (batteryRegistered) {
            try { unregisterReceiver(batteryReceiver); } catch (Exception ignored) { }
            batteryRegistered = false;
        }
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
