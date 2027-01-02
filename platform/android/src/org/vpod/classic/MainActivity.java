package org.vpod.classic;

import android.Manifest;
import android.app.Activity;
import android.app.AlertDialog;
import android.app.ProgressDialog;
import android.content.BroadcastReceiver;
import android.content.Context;
import android.content.Intent;
import android.content.IntentFilter;
import android.content.SharedPreferences;
import android.content.pm.PackageManager;
import android.content.res.Configuration;
import android.database.Cursor;
import android.graphics.Bitmap;
import android.graphics.BitmapFactory;
import android.graphics.Color;
import android.graphics.drawable.GradientDrawable;
import android.media.AudioFormat;
import android.media.AudioManager;
import android.media.AudioTrack;
import android.media.MediaMetadata;
import android.media.MediaMetadataRetriever;
import android.media.session.MediaSession;
import android.view.InputDevice;
import android.view.MotionEvent;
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
import android.provider.OpenableColumns;
import android.provider.Settings;
import android.util.Log;
import android.util.TypedValue;
import android.view.Gravity;
import android.view.HapticFeedbackConstants;
import android.view.KeyEvent;
import android.view.View;
import android.view.ViewGroup;
import android.view.WindowManager;
import android.widget.FrameLayout;
import android.widget.ImageView;
import android.widget.LinearLayout;
import android.widget.ScrollView;
import android.widget.TextView;
import android.widget.Toast;

import java.io.File;
import java.io.FileInputStream;
import java.io.FileOutputStream;
import java.io.InputStream;
import java.nio.charset.StandardCharsets;
import java.io.IOException;
import java.security.MessageDigest;
import java.security.NoSuchAlgorithmException;
import java.util.ArrayList;
import java.util.List;
import java.util.Locale;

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
    private static native void nativeSetGamingExtras(boolean enabled, String dir, String game);

    private static final int REQ_SYNC_TREE = 1001;
    private static final int REQ_DRIVE_TREE = 1002;
    private static final int REQ_GAME_FILE = 1003;
    private static final int REQ_CALENDAR_FILE = 1004;
    private static final int REQ_CALENDAR_PERM = 1005;
    private static final int REQ_MUSIC_FILES = 1006;
    private static final int REQ_FIRMWARE_FILE = 1007;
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
    private static final String PREF_EXPOSE_FULL_FW = "play_expose_full_fw";
    private static final String PREF_LAST_PLAY_GAME = "play_last_game";
    private int gamingSeq;
    private boolean rewindOn;
    private boolean playGameRunning;
    /** True when this APK carries the store-flavour marker (no RepriseOS toggle). */
    private boolean storeFlavour;
    private boolean playFlavour;
    /** The runner and its drive belong to the process, so they are set up once. */
    private static boolean runnerStarted;
    /** Only RepriseOS writes its settings on sleep and wakes again afterwards. */
    private static boolean savesInBackground;
    private boolean restarting;

    private VpodView view;
    private TextView menuControl;
    private FrameLayout rootLayout;
    private View playOverlay;
    private boolean playAfterLocalInstall;
    private MediaSession mediaSession;
    private final VpodGamepad gamepad = new VpodGamepad();
    private String currentTrackTitle = "vPod";
    private String currentTrackArtist = "";
    private String currentTrackAlbum = "";
    private long currentTrackDurationMs = 0L;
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
    private boolean pendingDriveRepick; /* saved drive place gone: offer re-onboarding */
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

        rootLayout = new FrameLayout(this);
        FrameLayout root = rootLayout;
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
        if (pendingDriveRepick) {
            pendingDriveRepick = false;
            showDriveRepickDialog(); /* the guest still boots on the fallback */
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
                if (DriveSetup.claimOutcome(new File(saved)) == DriveSetup.ClaimFail.MISSING) {
                    pendingDriveRepick = true;
                    Toast.makeText(this, "vPod's folder there is gone; using the app folder until you pick again", Toast.LENGTH_LONG).show();
                } else {
                    Toast.makeText(this, "vPod's folder there is not usable ("
                            + e.getMessage() + "); using the app folder", Toast.LENGTH_LONG).show();
                }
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

    /** The re-pick dialog for a drive place that vanished (card out, folder
     * deleted). The guest booted on the app folder; this offers the picker
     * or the app folder again. Nothing is erased and the firmware choice
     * stays. */
    private void showDriveRepickDialog() {
        new AlertDialog.Builder(this)
                .setTitle("vPod's drive is gone")
                .setMessage("The folder or card that held vPod's library is no longer there - it was ejected, unplugged, moved, or deleted. vPod stopped cleanly and nothing outside vPod's store was touched.")
                .setPositiveButton("Set Up Drive Again…", (d, w) -> openDrivePicker())
                .setNeutralButton("Use vPod's Folder", (d, w) -> {
                    prefs.edit().putString(PREF_DRIVE_LOCATION, "").commit();
                    Toast.makeText(this, "vPod uses its own folder again", Toast.LENGTH_SHORT).show();
                    restart();
                })
                .setNegativeButton("Not Now", null)
                .show();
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
            playFlavour = VpodSystems.playFlavour(bundled);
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
            DriveSetup.applyCalendars(driveFolder);
            // Preinstalled RepriseOS homebrew games: every build, store builds
            // without Doom (Freedoom) and without Apple-owned titles.
            DriveSetup.preinstallGames(getAssets()::open, getAssets().list("games-reprise"),
                    driveFolder, storeFlavour);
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
        File user = new File(new File(internal, "user-firmware"), name);
        if (user.isFile()) return user;
        File f = new File(internal, name);
        if (f.isFile()) return f;
        return null;
    }

    /** True when this guest body is available to boot (bundled data or the
     * user's own imported firmware). */
    private boolean findDataAvailable(String name) {
        return findData(name) != null;
    }

    /** Store builds: import the user's own RepriseOS firmware (reprise.bin).
     * It is stored in the app's folder so the RepriseOS guest appears. */
    private void pickRepriseFirmware() {
        Intent i = new Intent(Intent.ACTION_OPEN_DOCUMENT);
        i.addCategory(Intent.CATEGORY_OPENABLE);
        i.setType("*/*");
        try {
            startActivityForResult(i, REQ_FIRMWARE_FILE);
        } catch (Exception e) {
            Toast.makeText(this, "No file picker is available on this device.", Toast.LENGTH_LONG).show();
        }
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
            // vPod Play offers RepriseOS only: no Rockbox or forks.
            if (playFlavour && !VpodSystems.REPRISE_FILE.equals(file)) continue;
            final String label = VpodSystems.labelFor(file, storeFlavour);
            boolean present = (findData(file) != null)
                    || (storeFlavour ? "rockbox.bin".equals(file) : i < 2);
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
        if (!storeFlavour && !playFlavour && VpodSystems.DEFAULT_FILE.equals(curSys) && findData(VpodSystems.STOCK_FILE) != null) {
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

        items.add("Import Music Files…");
        actions.add(this::launchMusicFiles);

        items.add("Install Game Zip…");
        actions.add(this::pickLocalGameFile);

        if (VpodSystems.storeImportRequired(storeFlavour, playFlavour)) {
            items.add(findData("reprise.bin") != null
                    ? "Replace RepriseOS Firmware (reprise.bin)…"
                    : "Import RepriseOS Firmware (reprise.bin)…");
            actions.add(this::pickRepriseFirmware);
        }

        // vPod Play is its own APK (the play flavour): the regular vPod app
        // has no vPod Play menu item or mode; its games live under Get More.
        if (VpodSystems.playShelfOffered(playFlavour)) {
            items.add("vPod Play — Games");
            actions.add(this::showPlayHome);
            final boolean expose = prefs.getBoolean(PREF_EXPOSE_FULL_FW, false);
            items.add("Expose Full Firmware: " + (expose ? "ON -> OFF" : "OFF -> ON"));
            actions.add(() -> {
                boolean next = !expose;
                prefs.edit().putBoolean(PREF_EXPOSE_FULL_FW, next).apply();
                if (view != null) view.setGameVeiled(!next && !playGameRunning);
            });
        }

        items.add("Gaming Extras…");
        actions.add(this::showGamingExtrasMenu);

        items.add("Sync Phone Calendar");
        actions.add(this::syncPhoneCalendar);

        items.add("Import Calendar (.ics)…");
        actions.add(this::pickCalendarFile);

        if (playFlavour) {
            items.add("Change game");
            actions.add(this::showPlayHome);
        } else {
            items.add("Restart vPod");
            actions.add(this::restart);
        }

        // The shared Get More contract: the RepriseOS guest is selected. Plain
        // store builds never offer the catalog; vPod Play store offers the
        // RepriseOS homebrew games (store-play) and Install from File for
        // click-wheel games; full builds offer everything.
        if ((!storeFlavour || playFlavour) && VpodSystems.DEFAULT_FILE.equals(curSys) && repriseos
                && findData(VpodSystems.DEFAULT_FILE) != null) {
            items.add("Get More…");
            actions.add(this::showGetMoreCatalog);
            if (!storeFlavour) {
                items.add("Update RepriseOS & Extensions…");
                actions.add(this::updateRepriseAndExtensions);
            }
        }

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

    /** Get More: ONE combined games list (RepriseOS homebrew + click-wheel
     * archive), then apps and extensions. Store Play lists RepriseOS homebrew
     * games only; Install from File… is always reachable, and is the offered
     * path when the catalog cannot be reached. */
    private void showGetMoreCatalog() {
        Toast.makeText(this, "Loading the Get More catalog…", Toast.LENGTH_SHORT).show();
        final boolean homebrewOnly = storeFlavour && playFlavour;
        new Thread(() -> {
            try {
                final List<VpodAndroidBridge.CatalogItem> items =
                        VpodAndroidBridge.fetchCatalog(driveFolder, homebrewOnly);
                runOnUiThread(() -> showGetMoreKinds(items));
            } catch (Exception e) {
                runOnUiThread(() -> new AlertDialog.Builder(this)
                        .setTitle("Get More")
                        .setMessage("The catalog could not be reached (" + e.getMessage()
                                + "). You can still install a game from a file.")
                        .setPositiveButton("Install from File…", (d, w) -> pickLocalGameFile())
                        .setNegativeButton("Close", null)
                        .show());
            }
        }, "vpod-catalog").start();
    }

    /** The items of one Get More group: Games is the combined list of
     * RepriseOS homebrew games and click-wheel archive games. */
    private static List<VpodAndroidBridge.CatalogItem> groupItems(
            List<VpodAndroidBridge.CatalogItem> all, String kind) {
        List<VpodAndroidBridge.CatalogItem> out = new ArrayList<>();
        for (VpodAndroidBridge.CatalogItem it : all) {
            if (VpodAndroidBridge.KIND_GAME.equals(kind)) {
                if (VpodAndroidBridge.KIND_GAME.equals(it.kind)
                        || VpodAndroidBridge.KIND_CLICKWHEEL.equals(it.kind)) out.add(it);
            } else if (it.kind.equals(kind)) {
                out.add(it);
            }
        }
        if (VpodAndroidBridge.KIND_GAME.equals(kind)) {
            java.util.Collections.sort(out, (a, b) -> {
                String an = a.name == null ? "" : a.name;
                String bn = b.name == null ? "" : b.name;
                return an.compareToIgnoreCase(bn);
            });
        }
        return out;
    }

    /** First Get More page: Games (combined), Apps, Extensions. */
    private void showGetMoreKinds(final List<VpodAndroidBridge.CatalogItem> all) {
        final String[] kinds = {
                VpodAndroidBridge.KIND_GAME, VpodAndroidBridge.KIND_APP,
                VpodAndroidBridge.KIND_EXTENSION};
        final String[] titles = {"Games", "Apps", "Extensions"};
        final List<String> labels = new ArrayList<>();
        final List<String> shownKinds = new ArrayList<>();
        final List<String> shownTitles = new ArrayList<>();
        for (int k = 0; k < kinds.length; k++) {
            int n = groupItems(all, kinds[k]).size();
            // The Games group always opens: it carries Install from File…,
            // which must stay reachable when a catalog source did not load.
            if (n == 0 && !VpodAndroidBridge.KIND_GAME.equals(kinds[k])) continue;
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
     * The Games group is the combined list and also offers Install from File…
     * (unencrypted zip/.ipg). */
    private void showGetMoreKind(final List<VpodAndroidBridge.CatalogItem> all,
                                 final String kind, final String title) {
        final List<VpodAndroidBridge.CatalogItem> items = groupItems(all, kind);
        final boolean games = VpodAndroidBridge.KIND_GAME.equals(kind);
        final String[] labels = new String[items.size() + (games ? 1 : 0)];
        for (int i = 0; i < items.size(); i++) {
            VpodAndroidBridge.CatalogItem it = items.get(i);
            boolean pending = VpodAndroidBridge.pendingChange(driveFolder, it);
            String state = pending ? " [Restart needed]"
                    : "update".equals(it.state) ? " [Update available]"
                    : (it.installed ? " [Installed]" : "");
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
        playAfterLocalInstall = false;
        pickLocalGameFileInternal();
    }

    /** vPod Play's local install: launch the game after it installs. */
    private void pickPlayLocalGameFile() {
        playAfterLocalInstall = true;
        pickLocalGameFileInternal();
    }

    private void pickLocalGameFileInternal() {
        Intent i = new Intent(Build.VERSION.SDK_INT >= 19
                ? Intent.ACTION_OPEN_DOCUMENT : Intent.ACTION_GET_CONTENT);
        i.addCategory(Intent.CATEGORY_OPENABLE);
        i.setType("*/*");
        try {
            startActivityForResult(i, REQ_GAME_FILE);
        } catch (Exception e) {
            playAfterLocalInstall = false;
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
                    playAfterLocalInstall = false;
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
                                    if (playAfterLocalInstall) VpodPlay.stageRequest(driveFolder, found.id);
                                    playAfterLocalInstall = false;
                                    runOnUiThread(() -> offerInstallRestart(found.name));
                                } catch (Exception e) {
                                    playAfterLocalInstall = false;
                                    VpodPlay.clearRequest(driveFolder);
                                    runOnUiThread(() -> Toast.makeText(this,
                                            "Install failed: " + e.getMessage(), Toast.LENGTH_LONG).show());
                                } finally {
                                    tmp.delete();
                                }
                            }, "vpod-game-local").start();
                        })
                        .setNegativeButton("Not Now", (d, w) -> {
                            playAfterLocalInstall = false;
                            tmp.delete();
                        })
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
        // An installed item with an older version than the catalog updates
        // instead of removing; only a current install is offered for removal.
        if (item.installed && !"update".equals(item.state)) {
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
                    showInstallProgress(item.name);
                    new Thread(() -> {
                        try {
                            VpodAndroidBridge.install(item, all, driveFolder,
                                    installProgressListener());
                            runOnUiThread(() -> {
                                dismissInstallProgress();
                                offerInstallRestart(item.name);
                            });
                        } catch (Exception e) {
                            runOnUiThread(() -> {
                                dismissInstallProgress();
                                Toast.makeText(this,
                                        "Install failed: " + e.getMessage(), Toast.LENGTH_LONG).show();
                            });
                        }
                    }, "vpod-getmore-dl").start();
                })
                .setNegativeButton("Not Now", null)
                .show();
    }

    /** Live install progress (docs/INSTALL-PROGRESS.md): one determinate
     * dialog row per download, with the real percent, byte counts and ETA.
     * ProgressDialog is deprecated on new Androids but is the one control
     * that renders the same on legacy rooted Android 4.x, which this host
     * still supports. */
    private ProgressDialog installProgress;

    @SuppressWarnings("deprecation")
    private void showInstallProgress(String name) {
        dismissInstallProgress();
        installProgress = new ProgressDialog(this);
        installProgress.setTitle("Installing " + name);
        installProgress.setProgressStyle(ProgressDialog.STYLE_HORIZONTAL);
        installProgress.setMax(100);
        installProgress.setProgress(0);
        installProgress.setCancelable(false);
        installProgress.show();
    }

    @SuppressWarnings("deprecation")
    private void dismissInstallProgress() {
        if (installProgress != null) {
            installProgress.dismiss();
            installProgress = null;
        }
    }

    /** The listener that paints the shared record into the dialog row. */
    private VpodAndroidBridge.ProgressListener installProgressListener() {
        return (phase, percent, bytesDone, bytesTotal, etaSeconds) -> runOnUiThread(() -> {
            @SuppressWarnings("deprecation")
            ProgressDialog dialog = installProgress;
            if (dialog == null) return;
            dialog.setProgress(Math.max(0, Math.min(100, percent)));
            StringBuilder line = new StringBuilder(phase);
            String bytes = VpodInstallProgress.bytesText(bytesDone, bytesTotal);
            String eta = VpodInstallProgress.etaText(etaSeconds);
            if (!bytes.isEmpty()) line.append(" \u00b7 ").append(bytes);
            if (!eta.isEmpty()) line.append(" \u00b7 ").append(eta);
            dialog.setMessage(line.toString());
        });
    }

    /**
     * Ask whether to restart now so the downloaded item reaches the guest
     * (docs/GUEST-RESTART-NOTICES.md: the install ask).
     */
    private void offerInstallRestart(String name) {
        offerRestart(VpodNotices.finishInstallTitle(name), VpodNotices.installAskBody());
    }

    /**
     * Update RepriseOS itself (the release OS body built on the phone from the
     * release recipe) and every installed extension from the RepriseOS catalog
     * and vPod's own package folder. Store builds never call this.
     */
    private void updateRepriseAndExtensions() {
        if (storeFlavour) return;
        Toast.makeText(this, "Checking RepriseOS and extensions…", Toast.LENGTH_SHORT).show();
        new Thread(() -> {
            VpodRepriseUpdater.Result res = null;
            String relErr = null;
            try {
                File ext = getExternalFilesDir(null);
                File bodyDir = ext != null ? ext : new File(getFilesDir(), "user-firmware");
                File current = findData("reprise.bin");
                File osos = findData("osos.bin");
                if (osos == null) {
                    File local = new File(getFilesDir(), "osos.bin");
                    if (local.isFile()) osos = local;
                }
                File assemble = new File(getApplicationInfo().nativeLibraryDir, "libvpodassemble.so");
                try { DriveSetup.backupRockboxForks(driveFolder); } catch (Exception ignored) { }
                runOnUiThread(() -> showInstallProgress("RepriseOS"));
                res = VpodRepriseUpdater.update(driveFolder, bodyDir, current, osos, assemble,
                        getCacheDir(), new VpodInstallProgress.Tracker((phase, pct, done, total, eta) ->
                        installProgressListener().onProgress(phase, pct, done, total, eta)));
            } catch (Exception e) {
                relErr = e.getMessage() == null ? e.toString() : e.getMessage();
            }
            int staged = 0;
            String catErr = null;
            try {
                List<VpodAndroidBridge.CatalogItem> all = VpodAndroidBridge.fetchCatalog(driveFolder);
                for (VpodAndroidBridge.CatalogItem it : all) {
                    if (!VpodAndroidBridge.KIND_EXTENSION.equals(it.kind)
                            || !"update".equals(it.state)) continue;
                    runOnUiThread(() -> showInstallProgress(it.name));
                    VpodAndroidBridge.install(it, all, driveFolder,
                            installProgressListener());
                    staged++;
                }
                runOnUiThread(this::dismissInstallProgress);
            } catch (Exception e) {
                catErr = e.getMessage() == null ? e.toString() : e.getMessage();
                runOnUiThread(this::dismissInstallProgress);
            }
            final VpodRepriseUpdater.Result found = res;
            final String relError = relErr, catError = catErr;
            final int extCount = staged;
            final boolean changed = (found != null
                    && (found.bodyUpdated || found.markerUpdated || found.extensions > 0))
                    || extCount > 0;
            StringBuilder msg = new StringBuilder();
            if (found != null) {
                msg.append("RepriseOS ").append(found.tag);
                msg.append(found.bodyUpdated ? ": new OS body installed." : ": OS body current.");
                if (found.message != null && !found.message.isEmpty()) msg.append(' ').append(found.message);
                msg.append(' ').append(found.extensions + extCount).append(" extension update(s) staged.");
            } else {
                msg.append("RepriseOS update check failed: ").append(relError);
            }
            if (catError != null) msg.append(" Extension catalog check failed: ").append(catError);
            final String text = msg.toString();
            runOnUiThread(() -> {
                dismissInstallProgress();
                if (changed) {
                    offerRestart("Restart vPod to finish the update", text);
                } else if (found != null) {
                    Toast.makeText(this, "RepriseOS " + found.tag + " and extensions are up to date.",
                            Toast.LENGTH_LONG).show();
                } else {
                    new AlertDialog.Builder(this)
                            .setTitle("Update failed")
                            .setMessage(text)
                            .setPositiveButton("OK", null)
                            .show();
                }
            });
        }, "vpod-reprise-update").start();
    }

    /** vPod Play: the games-only shelf over the same guest and drive. */
    private void showPlayHome() {
        if (!VpodSystems.playShelfOffered(playFlavour)) return;
        if (driveFolder == null) {
            Toast.makeText(this, "The vPod drive folder is not ready yet.", Toast.LENGTH_LONG).show();
            return;
        }
        closePlayHome();
        final List<VpodPlay.Game> games = VpodPlay.scan(driveFolder);
        FrameLayout overlay = new FrameLayout(this);
        overlay.setBackgroundColor(Color.argb(244, 12, 14, 20));
        overlay.setClickable(true);
        final LinearLayout column = new LinearLayout(this);
        column.setOrientation(LinearLayout.VERTICAL);
        column.setPadding(dp(20), dp(18), dp(20), dp(12));
        overlay.addView(column, new FrameLayout.LayoutParams(
                FrameLayout.LayoutParams.MATCH_PARENT, FrameLayout.LayoutParams.MATCH_PARENT));

        LinearLayout header = new LinearLayout(this);
        header.setOrientation(LinearLayout.HORIZONTAL);
        header.setGravity(Gravity.CENTER_VERTICAL);
        TextView title = new TextView(this);
        title.setText("vPod Play");
        title.setTextSize(24f);
        title.setTypeface(android.graphics.Typeface.DEFAULT_BOLD);
        title.setTextColor(Color.WHITE);
        header.addView(title, new LinearLayout.LayoutParams(0, LinearLayout.LayoutParams.WRAP_CONTENT, 1f));
        TextView add = playPill("Add More", true);
        add.setOnClickListener(v -> showPlayAddMore());
        header.addView(add);
        column.addView(header);

        TextView sub = new TextView(this);
        sub.setText(games.isEmpty() ? "No games installed yet. Add a game to begin."
                : games.size() + (games.size() == 1 ? " game · tap a game to start it"
                : " games · tap a game to start it"));
        sub.setTextSize(12f);
        sub.setTextColor(Color.rgb(166, 174, 187));
        LinearLayout.LayoutParams subLp = new LinearLayout.LayoutParams(
                LinearLayout.LayoutParams.MATCH_PARENT, LinearLayout.LayoutParams.WRAP_CONTENT);
        subLp.topMargin = dp(6);
        subLp.bottomMargin = dp(12);
        column.addView(sub, subLp);

        ScrollView scroll = new ScrollView(this);
        LinearLayout list = new LinearLayout(this);
        list.setOrientation(LinearLayout.VERTICAL);
        if (games.isEmpty()) {
            TextView empty = new TextView(this);
            empty.setText("Use Add More to browse RepriseOS and click-wheel games, "
                    + "or install a game zip from this phone.");
            empty.setTextSize(13f);
            empty.setTextColor(Color.rgb(200, 206, 216));
            empty.setPadding(dp(16), dp(20), dp(16), dp(20));
            list.addView(empty);
        } else {
            for (int i = 0; i < games.size(); i++) list.addView(playGameCard(games.get(i)));
        }
        scroll.addView(list);
        column.addView(scroll, new LinearLayout.LayoutParams(
                LinearLayout.LayoutParams.MATCH_PARENT, 0, 1f));

        TextView local = playPill("Install from File…", false);
        LinearLayout.LayoutParams localLp = new LinearLayout.LayoutParams(
                LinearLayout.LayoutParams.WRAP_CONTENT, LinearLayout.LayoutParams.WRAP_CONTENT);
        localLp.gravity = Gravity.CENTER_HORIZONTAL;
        localLp.topMargin = dp(8);
        local.setOnClickListener(v -> pickPlayLocalGameFile());
        column.addView(local, localLp);

        playOverlay = overlay;
        if (rootLayout != null) rootLayout.addView(overlay, new FrameLayout.LayoutParams(
                FrameLayout.LayoutParams.MATCH_PARENT, FrameLayout.LayoutParams.MATCH_PARENT));
        if (menuControl != null) menuControl.setVisibility(View.GONE);
    }

    private TextView playPill(String label, boolean accent) {
        TextView pill = new TextView(this);
        pill.setText(label);
        pill.setTextSize(12f);
        pill.setTypeface(android.graphics.Typeface.DEFAULT_BOLD);
        pill.setTextColor(accent ? Color.rgb(10, 20, 38) : Color.WHITE);
        pill.setGravity(Gravity.CENTER);
        pill.setPadding(dp(14), dp(8), dp(14), dp(8));
        GradientDrawable bg = new GradientDrawable();
        bg.setShape(GradientDrawable.RECTANGLE);
        bg.setCornerRadius(dp(18));
        bg.setColor(accent ? Color.rgb(122, 190, 255) : Color.argb(42, 255, 255, 255));
        bg.setStroke(dp(1), accent ? Color.argb(0, 0, 0, 0) : Color.argb(55, 255, 255, 255));
        pill.setBackground(bg);
        pill.setClickable(true);
        pill.setFocusable(true);
        return pill;
    }

    private View playGameCard(final VpodPlay.Game game) {
        LinearLayout card = new LinearLayout(this);
        card.setOrientation(LinearLayout.HORIZONTAL);
        card.setGravity(Gravity.CENTER_VERTICAL);
        card.setPadding(dp(12), dp(12), dp(12), dp(12));
        GradientDrawable bg = new GradientDrawable();
        bg.setShape(GradientDrawable.RECTANGLE);
        bg.setCornerRadius(dp(14));
        bg.setColor(Color.rgb(25, 28, 37));
        bg.setStroke(dp(1), Color.argb(34, 255, 255, 255));
        card.setBackground(bg);
        LinearLayout.LayoutParams cardLp = new LinearLayout.LayoutParams(
                LinearLayout.LayoutParams.MATCH_PARENT, LinearLayout.LayoutParams.WRAP_CONTENT);
        cardLp.bottomMargin = dp(10);
        card.setLayoutParams(cardLp);
        card.setClickable(true);
        card.setOnClickListener(v -> launchPlayGame(game));
        card.setOnLongClickListener(v -> {
            new AlertDialog.Builder(this)
                    .setTitle("Delete saves for " + game.name + "?")
                    .setMessage("The game stays installed. Only its saved data is removed.")
                    .setPositiveButton("Delete Saves", (d, w) -> {
                        int n = VpodPlay.deleteSaves(driveFolder, game.id);
                        Toast.makeText(this, n > 0 ? "Deleted " + n + " saved item(s)."
                                : "No saved data found.", Toast.LENGTH_SHORT).show();
                    })
                    .setNegativeButton("Cancel", null)
                    .show();
            return true;
        });

        Bitmap art = null;
        if (game.iconPath != null && !game.iconPath.isEmpty()) {
            try { art = BitmapFactory.decodeFile(game.iconPath); } catch (Throwable ignored) { }
        }
        int artSize = dp(68);
        if (art != null) {
            ImageView iv = new ImageView(this);
            iv.setImageBitmap(art);
            iv.setScaleType(ImageView.ScaleType.CENTER_CROP);
            GradientDrawable artBg = new GradientDrawable();
            artBg.setCornerRadius(dp(10));
            artBg.setColor(Color.rgb(16, 18, 24));
            iv.setBackground(artBg);
            iv.setClipToOutline(true);
            card.addView(iv, new LinearLayout.LayoutParams(artSize, artSize));
        } else {
            TextView ph = new TextView(this);
            String initial = game.name == null || game.name.isEmpty() ? "?"
                    : game.name.substring(0, 1).toUpperCase(Locale.ROOT);
            ph.setText(initial);
            ph.setTextSize(24f);
            ph.setTypeface(android.graphics.Typeface.DEFAULT_BOLD);
            ph.setTextColor(Color.rgb(122, 190, 255));
            ph.setGravity(Gravity.CENTER);
            GradientDrawable artBg = new GradientDrawable();
            artBg.setCornerRadius(dp(10));
            artBg.setColor(Color.rgb(18, 22, 31));
            ph.setBackground(artBg);
            card.addView(ph, new LinearLayout.LayoutParams(artSize, artSize));
        }

        LinearLayout text = new LinearLayout(this);
        text.setOrientation(LinearLayout.VERTICAL);
        LinearLayout.LayoutParams textLp = new LinearLayout.LayoutParams(
                0, LinearLayout.LayoutParams.WRAP_CONTENT, 1f);
        textLp.leftMargin = dp(12);
        TextView name = new TextView(this);
        name.setText(game.name);
        name.setTextSize(16f);
        name.setTypeface(android.graphics.Typeface.DEFAULT_BOLD);
        name.setTextColor(Color.WHITE);
        text.addView(name);
        StringBuilder metaText = new StringBuilder();
        if (game.publisher != null && !game.publisher.isEmpty()) metaText.append(game.publisher);
        if (game.version != null && !game.version.isEmpty()) {
            if (metaText.length() > 0) metaText.append(" · ");
            metaText.append("v").append(game.version);
        }
        if (game.released != null && !game.released.isEmpty()) {
            if (metaText.length() > 0) metaText.append(" · ");
            metaText.append(game.released);
        }
        if (metaText.length() > 0) {
            TextView meta = new TextView(this);
            meta.setText(metaText.toString());
            meta.setTextSize(11f);
            meta.setTextColor(Color.rgb(156, 166, 181));
            text.addView(meta);
        }
        TextView desc = new TextView(this);
        desc.setText(game.description);
        desc.setTextSize(12f);
        desc.setTextColor(Color.rgb(202, 209, 220));
        desc.setMaxLines(3);
        desc.setEllipsize(android.text.TextUtils.TruncateAt.END);
        LinearLayout.LayoutParams descLp = new LinearLayout.LayoutParams(
                LinearLayout.LayoutParams.MATCH_PARENT, LinearLayout.LayoutParams.WRAP_CONTENT);
        descLp.topMargin = dp(4);
        text.addView(desc, descLp);
        card.addView(text, textLp);
        return card;
    }

    private void launchPlayGame(final VpodPlay.Game game) {
        launchPlayId(game.id, game.name);
    }

    private void launchPlayId(final String id, final String name) {
        if (driveFolder == null) {
            Toast.makeText(this, "The vPod drive folder is not ready yet.", Toast.LENGTH_LONG).show();
            return;
        }
        try {
            VpodPlay.stageRequest(driveFolder, id);
            prefs.edit().putString(PREF_LAST_PLAY_GAME, id).commit();
            closePlayHome();
            Toast.makeText(this, "Starting " + name + "…", Toast.LENGTH_SHORT).show();
            restart();
        } catch (Exception e) {
            Toast.makeText(this,
                    e.getMessage() == null ? "Could not stage the game." : e.getMessage(),
                    Toast.LENGTH_LONG).show();
        }
    }

    private void closePlayHome() {
        if (playOverlay != null && rootLayout != null) rootLayout.removeView(playOverlay);
        playOverlay = null;
        if (menuControl != null) menuControl.setVisibility(View.VISIBLE);
    }

    /** vPod Play's Add More: ONE combined RepriseOS homebrew + click-wheel
     * games list. Store-play lists RepriseOS homebrew games only. */
    private void showPlayAddMore() {
        if (driveFolder == null) return;
        Toast.makeText(this, "Loading the games catalog…", Toast.LENGTH_SHORT).show();
        final boolean homebrewOnly = storeFlavour && playFlavour;
        new Thread(() -> {
            try {
                final List<VpodAndroidBridge.CatalogItem> all =
                        VpodAndroidBridge.fetchCatalog(driveFolder, homebrewOnly);
                final List<VpodAndroidBridge.CatalogItem> games = groupItems(all, VpodAndroidBridge.KIND_GAME);
                runOnUiThread(() -> showPlayAddMoreList(all, games));
            } catch (Exception e) {
                runOnUiThread(() -> new AlertDialog.Builder(this)
                        .setTitle("Add More Games")
                        .setMessage("The catalog could not be reached (" + e.getMessage()
                                + "). You can still install a game from a file.")
                        .setPositiveButton("Install from File…", (d, w) -> pickPlayLocalGameFile())
                        .setNegativeButton("Close", null)
                        .show());
            }
        }, "vpod-play-catalog").start();
    }

    private void showPlayAddMoreList(final List<VpodAndroidBridge.CatalogItem> all,
                                     final List<VpodAndroidBridge.CatalogItem> games) {
        String[] labels = new String[games.size() + 1];
        for (int i = 0; i < games.size(); i++) {
            VpodAndroidBridge.CatalogItem it = games.get(i);
            String state = VpodAndroidBridge.pendingChange(driveFolder, it) ? " [Restart needed]"
                    : "update".equals(it.state) ? " [Update available]"
                    : it.installed ? " [Installed]" : "";
            String meta = it.author != null && !it.author.isEmpty() ? " · " + it.author : "";
            labels[i] = it.name + (it.version.isEmpty() ? "" : " " + it.version) + meta + state;
        }
        labels[games.size()] = "Install from File…";
        new AlertDialog.Builder(this)
                .setTitle("Add More Games")
                .setItems(labels, (d, which) -> {
                    if (which == games.size()) {
                        pickPlayLocalGameFile();
                        return;
                    }
                    VpodAndroidBridge.CatalogItem it = games.get(which);
                    if (VpodAndroidBridge.pendingChange(driveFolder, it)) {
                        offerRestart("Restart vPod to finish",
                                "The change to " + it.name + " waits for a restart.");
                    } else if (it.installed && !"update".equals(it.state)) {
                        launchPlayId(it.id, it.name);
                    } else {
                        confirmPlayInstall(all, it);
                    }
                })
                .setNegativeButton("Close", null)
                .show();
    }

    private void confirmPlayInstall(final List<VpodAndroidBridge.CatalogItem> all,
                                    final VpodAndroidBridge.CatalogItem item) {
        new AlertDialog.Builder(this)
                .setTitle(VpodNotices.installAskTitle(item.name))
                .setMessage(VpodNotices.installBeforeBody()
                        + "\n\nWhen it finishes, vPod restarts into the game.")
                .setPositiveButton(VpodNotices.installConfirmButton(), (d, w) -> {
                    showInstallProgress(item.name);
                    new Thread(() -> {
                        try {
                            VpodAndroidBridge.install(item, all, driveFolder,
                                    installProgressListener());
                            VpodPlay.stageRequest(driveFolder, item.id);
                            runOnUiThread(() -> {
                                dismissInstallProgress();
                                offerInstallRestart(item.name);
                            });
                        } catch (Exception e) {
                            VpodPlay.clearRequest(driveFolder);
                            runOnUiThread(() -> {
                                dismissInstallProgress();
                                Toast.makeText(this,
                                        "Install failed: " + e.getMessage(), Toast.LENGTH_LONG).show();
                            });
                        }
                    }, "vpod-play-install").start();
                })
                .setNegativeButton("Not Now", null)
                .show();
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

    /** Sync the phone's Calendar into Calendars on the drive (needs permission). */
    private void syncPhoneCalendar() {
        if (Build.VERSION.SDK_INT >= 23
                && checkSelfPermission(Manifest.permission.READ_CALENDAR) != PackageManager.PERMISSION_GRANTED) {
            requestPermissions(new String[] { Manifest.permission.READ_CALENDAR }, REQ_CALENDAR_PERM);
            return;
        }
        doSyncPhoneCalendar();
    }

    private void doSyncPhoneCalendar() {
        final File drive = driveFolder;
        if (drive == null) {
            Toast.makeText(this, "The vPod drive folder is not ready yet.", Toast.LENGTH_LONG).show();
            return;
        }
        Toast.makeText(this, "Reading Calendar…", Toast.LENGTH_SHORT).show();
        new Thread(() -> {
            try {
                String ics = VpodCalendar.build(getContentResolver());
                byte[] data = ics.getBytes(StandardCharsets.UTF_8);
                int n = VpodIcs.validate(data);
                DriveSetup.queueCalendar(drive, VpodIcs.SYNCED_NAME, data);
                runOnUiThread(() -> offerRestart("Calendars synced",
                        n + " event(s) are ready. Restart vPod to see them in Calendars."));
            } catch (Exception e) {
                final String why = e.getMessage() == null ? "Could not read Calendar." : e.getMessage();
                runOnUiThread(() -> Toast.makeText(this, why, Toast.LENGTH_LONG).show());
            }
        }, "vpod-calendar-sync").start();
    }

    @Override
    public void onRequestPermissionsResult(int requestCode, String[] permissions, int[] grantResults) {
        super.onRequestPermissionsResult(requestCode, permissions, grantResults);
        if (requestCode != REQ_CALENDAR_PERM) return;
        if (grantResults.length > 0 && grantResults[0] == PackageManager.PERMISSION_GRANTED) {
            doSyncPhoneCalendar();
        } else {
            Toast.makeText(this, "Allow Calendar access to sync your events.", Toast.LENGTH_LONG).show();
        }
    }

    /** Import Calendar (.ics)…: pick a local .ics file and stage it on the drive. */
    private void pickCalendarFile() {
        Intent i = new Intent(Build.VERSION.SDK_INT >= 19
                ? Intent.ACTION_OPEN_DOCUMENT : Intent.ACTION_GET_CONTENT);
        i.addCategory(Intent.CATEGORY_OPENABLE);
        i.setType("*/*");
        try {
            startActivityForResult(i, REQ_CALENDAR_FILE);
        } catch (Exception e) {
            Toast.makeText(this, "No file picker is available on this device.", Toast.LENGTH_LONG).show();
        }
    }

    private void importCalendar(final Uri uri) {
        final File drive = driveFolder;
        if (drive == null) {
            Toast.makeText(this, "The vPod drive folder is not ready yet.", Toast.LENGTH_LONG).show();
            return;
        }
        Toast.makeText(this, "Checking the calendar file…", Toast.LENGTH_SHORT).show();
        new Thread(() -> {
            try {
                byte[] data;
                try (InputStream in = getContentResolver().openInputStream(uri)) {
                    if (in == null) throw new IOException("Could not read that file.");
                    data = VpodIcs.readLimited(in);
                }
                int n = VpodIcs.validate(data);
                String shown = displayName(uri);
                String name = shown == null || shown.trim().isEmpty() ? "Calendar.ics" : shown;
                if (!name.toLowerCase(java.util.Locale.ROOT).endsWith(".ics")) name = name + ".ics";
                String safe = VpodIcs.safeName(name);
                DriveSetup.queueCalendar(drive, safe, data);
                runOnUiThread(() -> offerRestart("Calendar imported",
                        safe + " (" + n + " event(s)) is ready. Restart vPod to see it in Calendars."));
            } catch (Exception e) {
                final String why = e.getMessage() == null ? "That file is not a valid .ics calendar." : e.getMessage();
                runOnUiThread(() -> Toast.makeText(this, why, Toast.LENGTH_LONG).show());
            }
        }, "vpod-calendar-import").start();
    }

    private String displayName(Uri uri) {
        try (Cursor c = getContentResolver().query(uri,
                new String[] { OpenableColumns.DISPLAY_NAME }, null, null, null)) {
            if (c != null && c.moveToFirst()) return c.getString(0);
        } catch (Exception ignored) { }
        String p = uri.getLastPathSegment();
        if (p == null) return null;
        int slash = p.lastIndexOf('/');
        return slash >= 0 ? p.substring(slash + 1) : p;
    }

    @Override
    protected void onActivityResult(int requestCode, int resultCode, Intent data) {
        super.onActivityResult(requestCode, resultCode, data);
        if (requestCode == REQ_FIRMWARE_FILE) {
            if (resultCode != RESULT_OK || data == null || data.getData() == null) return;
            final Uri doc = data.getData();
            new Thread(() -> {
                String msg;
                try {
                    File dir = new File(getFilesDir(), "user-firmware");
                    if (!dir.exists()) dir.mkdirs();
                    File out = new File(dir, "reprise.bin");
                    java.io.InputStream in = getContentResolver().openInputStream(doc);
                    if (in == null) throw new IOException("Cannot open the file");
                    DriveSetup.copy(in, out);
                    if (out.length() < 1000000) {
                        out.delete();
                        throw new IOException("That file is too small to be a RepriseOS firmware (reprise.bin)");
                    }
                    msg = "RepriseOS firmware installed. Choose System: RepriseOS in the menu to boot it.";
                } catch (Exception e) {
                    msg = "Import failed: " + e.getMessage();
                }
                final String outMsg = msg;
                runOnUiThread(() -> Toast.makeText(this, outMsg, Toast.LENGTH_LONG).show());
            }, "vpod-firmware-import").start();
            return;
        }
        if (requestCode == REQ_GAME_FILE) {
            if (resultCode == RESULT_OK && data != null) {
                final Uri uri = data.getData();
                if (uri != null) importLocalGame(uri);
            } else {
                playAfterLocalInstall = false;
            }
            return;
        }
        if (requestCode == REQ_CALENDAR_FILE && resultCode == RESULT_OK && data != null) {
            final Uri uri = data.getData();
            if (uri != null) importCalendar(uri);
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
        if (requestCode == REQ_MUSIC_FILES && resultCode == RESULT_OK && data != null) {
            Toast.makeText(this, "Importing music…", Toast.LENGTH_SHORT).show();
            new Thread(() -> {
                String msg;
                try {
                    int n = importDocuments(data, new File(DriveSetup.pending(driveFolder), "Music"));
                    if (n > 0) {
                        runOnUiThread(() -> offerImportRestart(n));
                        return;
                    }
                    msg = "No new MP3, M4A, M4B, WAV, M4V or MP4 files in that selection";
                } catch (Exception e) {
                    msg = "Import failed: " + e.getMessage();
                }
                final String out = msg;
                runOnUiThread(() -> Toast.makeText(this, out, Toast.LENGTH_LONG).show());
            }, "vpod-import-files").start();
        }
    }

    /** Import Music Files: picked songs and videos staged the same way the
     * folder import stages them (the file-level library import row). */
    private void launchMusicFiles() {
        Intent i = new Intent(Intent.ACTION_OPEN_DOCUMENT);
        i.addCategory(Intent.CATEGORY_OPENABLE);
        i.setType("*/*");
        i.putExtra(Intent.EXTRA_ALLOW_MULTIPLE, true);
        i.putExtra(Intent.EXTRA_MIME_TYPES, new String[]{"audio/*", "video/*"});
        try {
            startActivityForResult(i, REQ_MUSIC_FILES);
        } catch (Exception e) {
            Toast.makeText(this, "No file picker is available on this device.", Toast.LENGTH_LONG).show();
        }
    }

    /**
     * Copy the picked documents that podium-library reads into the staging
     * folder, the way the folder import does; files already on the drive are
     * skipped. Returns the number of files copied.
     */
    private int importDocuments(Intent data, File dest) throws IOException {
        List<Uri> docs = new ArrayList<>();
        if (data.getClipData() != null) {
            for (int k = 0; k < data.getClipData().getItemCount(); k++) {
                Uri u = data.getClipData().getItemAt(k).getUri();
                if (u != null) docs.add(u);
            }
        } else if (data.getData() != null) {
            docs.add(data.getData());
        }
        int count = 0;
        for (Uri doc : docs) {
            String name = displayName(doc);
            if (name == null || name.startsWith(".") || name.contains("/")) continue;
            if (!name.toLowerCase(java.util.Locale.ROOT).matches(".*\\.(mp3|m4a|m4b|wav|m4v|mp4)")) continue;
            File out = new File(dest, DriveSetup.mediaName(name));
            String rel = out.getPath().substring(DriveSetup.pending(driveFolder).getPath().length());
            if (new File(driveFolder, rel).exists()) continue;
            java.io.InputStream in = getContentResolver().openInputStream(doc);
            if (in == null) throw new IOException("Cannot open " + name);
            DriveSetup.copy(in, out);
            count++;
        }
        return count;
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
    private boolean gamingExtrasEnabled() {
        return VpodGamingExtras.isEnabled(
                prefs.contains(VpodGamingExtras.PREF_KEY),
                prefs.getBoolean(VpodGamingExtras.PREF_KEY, false),
                playFlavour);
    }

    private void sendGaming(String verb, String arg) {
        try {
            File tmp = new File(getFilesDir(), "run");
            gamingSeq = VpodGamingExtras.send(tmp, gamingSeq, verb, arg);
        } catch (Exception e) {
            Toast.makeText(this, "Gaming Extras command failed: " + e.getMessage(),
                    Toast.LENGTH_SHORT).show();
        }
    }

    private void showGamingExtrasMenu() {
        final boolean enabled = gamingExtrasEnabled();
        final List<String> items = new ArrayList<>();
        final List<Runnable> actions = new ArrayList<>();
        items.add("Gaming Extras: " + (enabled ? "ON -> OFF" : "OFF -> ON"));
        actions.add(() -> {
            prefs.edit().putBoolean(VpodGamingExtras.PREF_KEY, !enabled).commit();
            restart();
        });
        if (enabled) {
            VpodGamingExtras.State st = VpodGamingExtras.readState(new File(getFilesDir(), "run"));
            final boolean paused = st != null && st.paused;
            items.add(paused ? "Resume" : "Pause");
            actions.add(() -> sendGaming(paused ? "resume" : "pause", ""));
            items.add("Rewind: " + (rewindOn ? "ON -> OFF" : "OFF -> ON"));
            actions.add(() -> {
                rewindOn = !rewindOn;
                sendGaming("rewind", rewindOn ? "on" : "off");
            });
            items.add("Step Back");
            actions.add(() -> sendGaming("rewind", "back"));
            items.add("Step Forward");
            actions.add(() -> sendGaming("rewind", "fwd"));
            items.add("Quick Save");
            actions.add(() -> sendGaming("save", "quick"));
            items.add("Quick Load");
            actions.add(() -> sendGaming("load", "quick"));
            for (int i = 1; i <= 3; i++) {
                final String slot = "slot" + i;
                items.add("Save Slot " + i);
                actions.add(() -> sendGaming("save", slot));
                items.add("Load Slot " + i);
                actions.add(() -> sendGaming("load", slot));
            }
        }
        new AlertDialog.Builder(this)
                .setTitle("Gaming Extras")
                .setItems(items.toArray(new String[0]), (d, which) -> actions.get(which).run())
                .setNegativeButton("Close", null)
                .show();
    }

    @Override
    public void onGameLife(boolean running) {
        if (!playFlavour) return;
        boolean wasRunning = playGameRunning;
        playGameRunning = running;
        boolean expose = prefs.getBoolean(PREF_EXPOSE_FULL_FW, false);
        if (view != null) view.setGameVeiled(!running && !expose);
        if (wasRunning && !running && !expose) showPlayHome();
    }

    @Override
    public void onClickerState(boolean on) {
        if (view != null) view.setClickerOn(on);
    }

    @Override
    public void onTrack(int serial) {
        if (mediaSession == null || Build.VERSION.SDK_INT < 21) return;
        File np = new File(new File(getFilesDir(), "run"), "nowplaying");
        if (!np.isFile()) return;
        try (java.io.BufferedReader br = new java.io.BufferedReader(
                new java.io.InputStreamReader(new java.io.FileInputStream(np), java.nio.charset.StandardCharsets.UTF_8))) {
            String line = br.readLine();
            if (line == null || line.trim().isEmpty()) return;
            String rel = line.trim();
            if (rel.startsWith("/")) rel = rel.substring(1);
            String name = new File(rel).getName();
            int dot = name.lastIndexOf('.');
            String title = dot > 0 ? name.substring(0, dot) : name;
            String artist = "", album = "";
            long durMs = 0L;
            File drive = driveFolder;
            if (drive != null) {
                File audio = new File(drive, rel);
                if (audio.isFile()) {
                    MediaMetadataRetriever mmr = new MediaMetadataRetriever();
                    try {
                        mmr.setDataSource(audio.getAbsolutePath());
                        String t = mmr.extractMetadata(MediaMetadataRetriever.METADATA_KEY_TITLE);
                        String a = mmr.extractMetadata(MediaMetadataRetriever.METADATA_KEY_ARTIST);
                        String al = mmr.extractMetadata(MediaMetadataRetriever.METADATA_KEY_ALBUM);
                        String d = mmr.extractMetadata(MediaMetadataRetriever.METADATA_KEY_DURATION);
                        if (t != null && !t.isEmpty()) title = t;
                        if (a != null) artist = a;
                        if (al != null) album = al;
                        if (d != null) durMs = Long.parseLong(d);
                    } catch (Throwable ignored) {
                    } finally {
                        try { mmr.release(); } catch (Throwable ignored) { }
                    }
                }
            }
            currentTrackTitle = title.isEmpty() ? "vPod" : title;
            currentTrackArtist = artist;
            currentTrackAlbum = album;
            currentTrackDurationMs = durMs;
            MediaMetadata.Builder mb = new MediaMetadata.Builder()
                    .putString(MediaMetadata.METADATA_KEY_TITLE, currentTrackTitle)
                    .putString(MediaMetadata.METADATA_KEY_ARTIST, currentTrackArtist)
                    .putString(MediaMetadata.METADATA_KEY_ALBUM, currentTrackAlbum);
            if (currentTrackDurationMs > 0L)
                mb.putLong(MediaMetadata.METADATA_KEY_DURATION, currentTrackDurationMs);
            mediaSession.setMetadata(mb.build());
        } catch (Throwable ignored) { }
    }

    @Override
    public void onPlayState(boolean playing) {
        if (mediaSession == null || Build.VERSION.SDK_INT < 21) return;
        try {
            PlaybackState state = new PlaybackState.Builder()
                    .setActions(PlaybackState.ACTION_PLAY
                            | PlaybackState.ACTION_PAUSE
                            | PlaybackState.ACTION_PLAY_PAUSE
                            | PlaybackState.ACTION_SKIP_TO_NEXT
                            | PlaybackState.ACTION_SKIP_TO_PREVIOUS)
                    .setState(playing ? PlaybackState.STATE_PLAYING : PlaybackState.STATE_PAUSED,
                            0L, playing ? 1.0f : 0.0f)
                    .build();
            mediaSession.setPlaybackState(state);
        } catch (Throwable ignored) { }
    }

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
        // Guest backlight off (0) keeps a dim readable floor so the guest's own
        // idle status/time frame stays visible; the phone has no transflective LCD.
        float brightness = VpodBacklight.screenBrightness(level);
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
        String chosen = prefs.getString(PREF_SYSTEM, VpodSystems.defaultFile(storeFlavour, playFlavour));
        // Plain store builds boot Rockbox; the RepriseOS row exists only after
        // the user imported their own reprise.bin. vPod Play (store included)
        // boots the bundled RepriseOS payload and offers nothing else.
        if (VpodSystems.storeImportRequired(storeFlavour, playFlavour)
                && (chosen == null || !findDataAvailable(chosen))) {
            chosen = VpodSystems.STORE_DEFAULT_FILE;
        }
        if (playFlavour) chosen = VpodSystems.REPRISE_FILE;
        final boolean repriseos = prefs.getBoolean(PREF_REPRISEOS, true);
        final String mode = prefs.getString(PREF_MODE, "performance");
        final String bodyName = VpodSystems.bodyFile(chosen, repriseos);
        File body = findData(bodyName);
        if (body == null) body = findData(VpodSystems.defaultFile(storeFlavour, playFlavour));
        if (driveFolder == null) driveFolder = resolveDriveFolder();
        systemLabel = VpodSystems.labelFor(chosen, storeFlavour);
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
            rewindOn = false;
            playGameRunning = false;
            if (playFlavour && view != null) {
                final boolean expose = prefs.getBoolean(PREF_EXPOSE_FULL_FW, false);
                runOnUiThread(() -> view.setGameVeiled(!expose));
            }
            boolean gxOn = gamingExtrasEnabled();
            String gxGame = playFlavour
                    ? prefs.getString(PREF_LAST_PLAY_GAME, "classic")
                    : bodyName;
            File gxDir = new File(getFilesDir(), "GamingStates");
            nativeSetGamingExtras(gxOn, gxDir.getAbsolutePath(), gxGame);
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
            if (playFlavour) runOnUiThread(() -> showPlayHome());
        }, "vpod-start");
        t.start();
    }

    @Override
    public boolean dispatchKeyEvent(KeyEvent event) {
        int src = event.getSource();
        boolean isPad = (src & InputDevice.SOURCE_GAMEPAD) == InputDevice.SOURCE_GAMEPAD
                || (src & InputDevice.SOURCE_JOYSTICK) == InputDevice.SOURCE_JOYSTICK;
        if (isPad) {
            int code = event.getKeyCode();
            int action = event.getAction();
            if (action == KeyEvent.ACTION_DOWN || action == KeyEvent.ACTION_UP) {
                boolean down = action == KeyEvent.ACTION_DOWN;
                if (down && gamepad.isMenuButton(code) && event.getRepeatCount() == 0) {
                    showControlsMenu();
                    return true;
                }
                if (down && gamepad.isRewindButton(code) && event.getRepeatCount() == 0) {
                    if (gamingExtrasEnabled()) sendGaming("rewind", "back");
                    return true;
                }
                String bytes = gamepad.keyBytes(code, down);
                if (!bytes.isEmpty()) {
                    if (event.getRepeatCount() == 0 || code == KeyEvent.KEYCODE_BUTTON_L1
                            || code == KeyEvent.KEYCODE_BUTTON_R1) {
                        nativeSendKeys(bytes);
                    }
                    return true;
                }
            }
        }
        if (view != null && view.handleKeyEvent(event)) return true;
        return super.dispatchKeyEvent(event);
    }

    @Override
    public boolean onGenericMotionEvent(MotionEvent event) {
        if ((event.getSource() & InputDevice.SOURCE_JOYSTICK) == InputDevice.SOURCE_JOYSTICK
                && event.getAction() == MotionEvent.ACTION_MOVE) {
            float rx = event.getAxisValue(MotionEvent.AXIS_Z);
            String bytes = gamepad.stickWheelBytes(rx, 1f / 30f);
            if (!bytes.isEmpty()) {
                nativeSendKeys(bytes);
                return true;
            }
        }
        return super.onGenericMotionEvent(event);
    }

    @Override
    public void onBackPressed() {
        if (playOverlay != null) {
            closePlayHome();
            return;
        }
        if (view != null) view.sendMenu();
    }

    @Override
    protected void onDestroy() {
        closePlayHome();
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
