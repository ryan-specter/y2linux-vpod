/* Android JNI entry for the shared vPod Classic runner.
 *
 * The runner is compiled into libvpodrunner.so (arm64-v8a and armeabi-v7a) with
 * its main() renamed to vpod_runner_main. Keys flow through a pipe on fd 0,
 * frames leave through FRAMES_FIFO (IPF1/IPE1), and raw stereo 16-bit LE PCM
 * leaves through AUDIO_OUT (audio.fifo) for Android AudioTrack playback.
 */
#include <jni.h>
#include <android/log.h>
#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#define TAG "vPod"
#define LOGI(...) __android_log_print(ANDROID_LOG_INFO, TAG, __VA_ARGS__)
#define LOGE(...) __android_log_print(ANDROID_LOG_ERROR, TAG, __VA_ARGS__)

/* Hardware capability bits matching docs/PLATFORMS.md */
#define VPOD_CAP_DISPLAY     (1 << 0)
#define VPOD_CAP_TOUCH_WHEEL (1 << 1)
#define VPOD_CAP_KEYBOARD    (1 << 2)
#define VPOD_CAP_AUDIO_OUT   (1 << 3)
#define VPOD_CAP_MIC         (1 << 4)
#define VPOD_CAP_STORAGE     (1 << 5)

extern int vpod_runner_main(int argc, char **argv);
extern const char *s5l8702_guid(void);

static int g_key_fd = -1;
static int g_started;
static char *g_body;
static char *g_disk;

static void write_all(const void *buf, size_t len) {
    if (g_key_fd < 0) return;
    const unsigned char *p = (const unsigned char *)buf;
    while (len > 0) {
        ssize_t n = write(g_key_fd, p, len);
        if (n > 0) { p += n; len -= (size_t)n; }
        else if (n < 0 && errno == EINTR) continue;
        else { if (n < 0 && errno != EAGAIN) LOGE("key write: %s", strerror(errno)); return; }
    }
}

static void *runner_thread(void *arg) {
    (void)arg;
    char *argv[3];
    argv[0] = (char *)"vpod-runner";
    argv[1] = g_body;
    argv[2] = g_disk;
    int rc = vpod_runner_main(3, argv);
    LOGI("runner exited with %d", rc);
    g_started = 0;
    return NULL;
}

static void redirect_output(const char *log_path) {
    int lf = open(log_path, O_WRONLY | O_CREAT | O_TRUNC, 0644);
    if (lf >= 0) {
        dup2(lf, STDOUT_FILENO);
        dup2(lf, STDERR_FILENO);
        if (lf > STDERR_FILENO) close(lf);
    }
}

static int make_key_pipe(void) {
    int fds[2];
    if (pipe(fds) != 0) {
        LOGE("pipe: %s", strerror(errno));
        return -1;
    }
    if (dup2(fds[0], STDIN_FILENO) < 0) {
        LOGE("dup2 stdin: %s", strerror(errno));
        close(fds[0]);
        close(fds[1]);
        return -1;
    }
    close(fds[0]);
    return fds[1];
}

JNIEXPORT jboolean JNICALL
Java_org_vpod_classic_MainActivity_nativeStart(JNIEnv *env, jobject thiz,
        jstring jbody, jstring jdisk, jstring jfw, jstring jtmp, jstring jlog, jstring jmode) {
    (void)thiz;
    if (g_started) return JNI_TRUE;
    const char *body = (*env)->GetStringUTFChars(env, jbody, NULL);
    const char *disk = (*env)->GetStringUTFChars(env, jdisk, NULL);
    const char *fw   = jfw ? (*env)->GetStringUTFChars(env, jfw, NULL) : NULL;
    const char *tmp  = (*env)->GetStringUTFChars(env, jtmp, NULL);
    const char *log  = (*env)->GetStringUTFChars(env, jlog, NULL);
    const char *mode = jmode ? (*env)->GetStringUTFChars(env, jmode, NULL) : NULL;
    if (!body || !disk || !tmp || !log) {
        LOGE("missing runner paths");
        if (body) (*env)->ReleaseStringUTFChars(env, jbody, body);
        if (disk) (*env)->ReleaseStringUTFChars(env, jdisk, disk);
        if (fw)   (*env)->ReleaseStringUTFChars(env, jfw, fw);
        if (tmp)  (*env)->ReleaseStringUTFChars(env, jtmp, tmp);
        if (log)  (*env)->ReleaseStringUTFChars(env, jlog, log);
        if (mode) (*env)->ReleaseStringUTFChars(env, jmode, mode);
        return JNI_FALSE;
    }
    g_body = strdup(body);
    g_disk = strdup(disk);
    int accurate = (mode && strcmp(mode, "accurate") == 0);

    char tmp_copy[1024], log_copy[1024], fw_copy[1024];
    snprintf(tmp_copy, sizeof tmp_copy, "%s", tmp);
    snprintf(log_copy, sizeof log_copy, "%s", log);
    fw_copy[0] = '\0';
    if (fw && *fw) snprintf(fw_copy, sizeof fw_copy, "%s", fw);
    int folder_drive = 0;
    struct stat dst;
    if (stat(disk, &dst) == 0 && S_ISDIR(dst.st_mode)) folder_drive = 1;

    char fifo[1200], afifo[1200], overlay[1200], overlay_tmp[1200];
    const char *sep = (tmp_copy[0] && tmp_copy[strlen(tmp_copy) - 1] == '/') ? "" : "/";
    snprintf(fifo, sizeof fifo, "%s%sframes.fifo", tmp_copy, sep);
    snprintf(afifo, sizeof afifo, "%s%saudio.fifo", tmp_copy, sep);
    snprintf(overlay, sizeof overlay, "%s%sdisk.overlay", tmp_copy, sep);
    snprintf(overlay_tmp, sizeof overlay_tmp, "%s%sdisk.overlay.tmp", tmp_copy, sep);

    setenv("RUNNER_TMP", tmp_copy, 1);
    setenv("FRAMES_FIFO", fifo, 1);
    setenv("AUDIO_OUT", afifo, 1);
    /* Film sound clock: AudioTrack 16 KiB buffer (~90 ms) + mixer/device. */
    setenv("VPOD_AV_LAG_MS", "120", 0);
    setenv("TMPDIR", tmp_copy, 1);
    setenv("VPOD_MACHINE", "classic", 1);
    setenv("VPOD_MODE", accurate ? "accurate" : "performance", 1);
    setenv("VPOD_EMU_MODE", accurate ? "accurate" : "performance", 1);
    setenv("VPOD_CLASSIC_RAM_MB", accurate ? "64" : "96", 1);
    setenv("VPOD_USB_VBUS", "1", 1);
    /* Before exiting, and on 'S', the runner lets the guest write its settings. */
    setenv("VPOD_SAVE_ON_STOP", "1", 1);
    /* Keep the guest thread at normal priority: the app's UI thread shares
     * this process, and nice -10 was never in effect here before. */
    setenv("RUNNER_NICE", "0", 1);
    setenv("VPOD_VPU", accurate ? "0" : "1", 1);
    if (!accurate) setenv("VPOD_ACCURATE", "0", 1);
    if (folder_drive) {
        setenv("VDISK", disk, 1);
        setenv("VDISK_OVERLAY", overlay, 1);
        /* Let runner_open_vdisk() read the host drive's real capacity and
         * available space via statfs(disk) instead of a hardcoded 512/400 MB cap. */
        unsetenv("VDISK_SIZE_MB");
        unsetenv("VDISK_FREE_MB");
        if (fw_copy[0]) {
            setenv("VDISK_FIRMWARE", fw_copy, 1);
            setenv("VDISK_SECTOR_SIZE", "4096", 1);
        } else {
            unsetenv("VDISK_FIRMWARE");
        }
        unlink(overlay_tmp);
    } else {
        unsetenv("VDISK");
        unsetenv("VDISK_OVERLAY");
        unsetenv("VDISK_FIRMWARE");
    }

    unlink(fifo);
    unlink(afifo);
    mkfifo(afifo, 0600);

    (*env)->ReleaseStringUTFChars(env, jbody, body);
    (*env)->ReleaseStringUTFChars(env, jdisk, disk);
    if (fw) (*env)->ReleaseStringUTFChars(env, jfw, fw);
    (*env)->ReleaseStringUTFChars(env, jtmp, tmp);
    (*env)->ReleaseStringUTFChars(env, jlog, log);
    if (mode) (*env)->ReleaseStringUTFChars(env, jmode, mode);

    g_key_fd = make_key_pipe();
    if (g_key_fd < 0) {
        LOGE("cannot create key pipe");
        return JNI_FALSE;
    }
    redirect_output(log_copy);
    LOGI("starting classic runner: body=%s drive=%s (%s) tmp=%s mode=%s",
         g_body, g_disk, folder_drive ? "folder FAT32" : "image", tmp_copy,
         accurate ? "accurate" : "performance");

    pthread_attr_t attr;
    pthread_attr_init(&attr);
    pthread_attr_setstacksize(&attr, 16u * 1024u * 1024u);
    pthread_t tid;
    int rc = pthread_create(&tid, &attr, runner_thread, NULL);
    pthread_attr_destroy(&attr);
    if (rc != 0) {
        LOGE("pthread_create: %s", strerror(rc));
        return JNI_FALSE;
    }
    pthread_detach(tid);
    g_started = 1;
    return JNI_TRUE;
}

JNIEXPORT void JNICALL
Java_org_vpod_classic_MainActivity_nativeSendKey(JNIEnv *env, jobject thiz, jint key) {
    (void)env;
    (void)thiz;
    unsigned char c = (unsigned char)key;
    write_all(&c, 1);
}

JNIEXPORT void JNICALL
Java_org_vpod_classic_MainActivity_nativeSendKeys(JNIEnv *env, jobject thiz, jstring jkeys) {
    (void)thiz;
    if (!jkeys || g_key_fd < 0) return;
    const char *s = (*env)->GetStringUTFChars(env, jkeys, NULL);
    if (s) {
        write_all(s, strlen(s));
        (*env)->ReleaseStringUTFChars(env, jkeys, s);
    }
}

JNIEXPORT void JNICALL
Java_org_vpod_classic_MainActivity_nativeSendWheelPos(JNIEnv *env, jobject thiz, jint pos) {
    (void)env;
    (void)thiz;
    static const char hex[] = "0123456789abcdef";
    int p = pos % 120;
    if (p < 0) p += 120;
    char frame[3] = { '@', hex[(p >> 4) & 15], hex[p & 15] };
    write_all(frame, 3);
}

JNIEXPORT void JNICALL
Java_org_vpod_classic_MainActivity_nativeWheelLift(JNIEnv *env, jobject thiz) {
    (void)env;
    (void)thiz;
    unsigned char c = '&';
    write_all(&c, 1);
}

JNIEXPORT void JNICALL
Java_org_vpod_classic_MainActivity_nativeStop(JNIEnv *env, jobject thiz) {
    (void)env;
    (void)thiz;
    if (g_key_fd >= 0) {
        unsigned char z = 'Z';
        ssize_t n = write(g_key_fd, &z, 1);
        (void)n;
    }
}

static volatile int g_runner_done;

/* Runs when the runner calls exit(): keeps the process alive until the app
 * has asked for its new activity and ends the process itself. */
static void hold_exit(void) {
    g_runner_done = 1;
    sleep(3);
}

/* Ask the runner to save and stop, and block until its disk is flushed or
 * 10 s have passed (its own save gives up after 8 s). The caller then ends
 * the process. */
JNIEXPORT void JNICALL
Java_org_vpod_classic_MainActivity_nativeSaveForRestart(JNIEnv *env, jobject thiz) {
    if (!g_started) return;
    atexit(hold_exit);
    Java_org_vpod_classic_MainActivity_nativeStop(env, thiz);
    for (int i = 0; i < 200 && g_started && !g_runner_done; i++) usleep(50000);
}

/* The FireWire GUID the guest will report; the iTunesDB must be signed with
 * it. Valid before the runner starts, because Android has no stored identity. */
JNIEXPORT jstring JNICALL
Java_org_vpod_classic_MainActivity_nativeGuid(JNIEnv *env, jobject thiz) {
    (void)thiz;
    return (*env)->NewStringUTF(env, s5l8702_guid());
}

JNIEXPORT jint JNICALL
Java_org_vpod_classic_MainActivity_nativeGetCapabilities(JNIEnv *env, jobject thiz) {
    (void)env;
    (void)thiz;
    /* Absent FM radio and raw USB gadget stay inactive on Android hosts */
    return VPOD_CAP_DISPLAY | VPOD_CAP_TOUCH_WHEEL | VPOD_CAP_KEYBOARD
         | VPOD_CAP_AUDIO_OUT | VPOD_CAP_STORAGE;
}

/* Host battery passthrough: the Java host writes power.json (the battery
 * object in docs/BATTERY-PASSTHROUGH.md) and points the runner at it through
 * PODIUM_POWER_JSON. Called before nativeStart and on every change; the
 * runner polls the file while the guest runs. */
JNIEXPORT void JNICALL
Java_org_vpod_classic_MainActivity_nativeSetHostPower(JNIEnv *env, jobject thiz,
        jstring jpath) {
    (void)thiz;
    if (!jpath) return;
    const char *path = (*env)->GetStringUTFChars(env, jpath, NULL);
    if (!path) return;
    if (*path) setenv("PODIUM_POWER_JSON", path, 1);
    else unsetenv("PODIUM_POWER_JSON");
    (*env)->ReleaseStringUTFChars(env, jpath, path);
}

JNIEXPORT void JNICALL
Java_org_vpod_classic_MainActivity_nativeSetGamingExtras(JNIEnv *env, jobject thiz,
        jboolean enabled, jstring jdir, jstring jgame) {
    (void)thiz;
    const char *dir = jdir ? (*env)->GetStringUTFChars(env, jdir, NULL) : NULL;
    const char *game = jgame ? (*env)->GetStringUTFChars(env, jgame, NULL) : NULL;
    if (enabled && dir && *dir) {
        setenv("VPOD_GAMING_EXTRAS", "1", 1);
        setenv("VPOD_GAMING_DIR", dir, 1);
        setenv("VPOD_GAMING_GAME", (game && *game) ? game : "classic", 1);
        setenv("VPOD_REWIND_INTERVAL_MS", "1000", 0);
        setenv("VPOD_REWIND_MB", "48", 0);
    } else {
        unsetenv("VPOD_GAMING_EXTRAS");
        unsetenv("VPOD_GAMING_DIR");
        unsetenv("VPOD_GAMING_GAME");
        unsetenv("VPOD_REWIND_INTERVAL_MS");
        unsetenv("VPOD_REWIND_MB");
    }
    if (dir) (*env)->ReleaseStringUTFChars(env, jdir, dir);
    if (game) (*env)->ReleaseStringUTFChars(env, jgame, game);
}

JNIEXPORT jstring JNICALL
Java_org_vpod_classic_MainActivity_nativeExtensionCmd(JNIEnv *env, jobject thiz,
        jstring jtool, jstring jverb, jstring jarg) {
    (void)thiz;
    const char *tool = jtool ? (*env)->GetStringUTFChars(env, jtool, NULL) : NULL;
    const char *verb = jverb ? (*env)->GetStringUTFChars(env, jverb, NULL) : NULL;
    const char *arg  = jarg  ? (*env)->GetStringUTFChars(env, jarg, NULL)  : NULL;
    char out[2048];
    out[0] = '\0';
    if (tool && verb) {
        char cmd[512];
        if (arg && *arg) snprintf(cmd, sizeof cmd, "%s %s '%s' 2>&1", tool, verb, arg);
        else             snprintf(cmd, sizeof cmd, "%s %s 2>&1", tool, verb);
        FILE *fp = popen(cmd, "r");
        if (fp) {
            size_t n = fread(out, 1, sizeof(out) - 1, fp);
            out[n] = '\0';
            pclose(fp);
        } else {
            snprintf(out, sizeof out, "unavailable: %s", tool);
        }
    }
    if (tool) (*env)->ReleaseStringUTFChars(env, jtool, tool);
    if (verb) (*env)->ReleaseStringUTFChars(env, jverb, verb);
    if (arg)  (*env)->ReleaseStringUTFChars(env, jarg, arg);
    return (*env)->NewStringUTF(env, out);
}
