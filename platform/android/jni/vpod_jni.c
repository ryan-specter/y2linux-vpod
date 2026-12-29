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

static int g_key_fd = -1;
static int g_started;
static char *g_body;
static char *g_disk;

static void *runner_thread(void *arg) {
    (void)arg;
    char *argv[3];
    argv[0] = (char *)"vpod-runner";
    argv[1] = g_body;
    argv[2] = g_disk;
    int rc = vpod_runner_main(3, argv);
    LOGI("runner exited with %d", rc);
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
        jstring jbody, jstring jdisk, jstring jtmp, jstring jlog, jstring jmode) {
    (void)thiz;
    if (g_started) return JNI_TRUE;
    const char *body = (*env)->GetStringUTFChars(env, jbody, NULL);
    const char *disk = (*env)->GetStringUTFChars(env, jdisk, NULL);
    const char *tmp  = (*env)->GetStringUTFChars(env, jtmp, NULL);
    const char *log  = (*env)->GetStringUTFChars(env, jlog, NULL);
    const char *mode = jmode ? (*env)->GetStringUTFChars(env, jmode, NULL) : NULL;
    if (!body || !disk || !tmp || !log) {
        LOGE("missing runner paths");
        if (body) (*env)->ReleaseStringUTFChars(env, jbody, body);
        if (disk) (*env)->ReleaseStringUTFChars(env, jdisk, disk);
        if (tmp)  (*env)->ReleaseStringUTFChars(env, jtmp, tmp);
        if (log)  (*env)->ReleaseStringUTFChars(env, jlog, log);
        if (mode) (*env)->ReleaseStringUTFChars(env, jmode, mode);
        return JNI_FALSE;
    }
    g_body = strdup(body);
    g_disk = strdup(disk);
    int accurate = (mode && strcmp(mode, "accurate") == 0);

    char fifo[1024], afifo[1024];
    const char *sep = (tmp[0] && tmp[strlen(tmp) - 1] == '/') ? "" : "/";
    snprintf(fifo, sizeof fifo, "%s%sframes.fifo", tmp, sep);
    snprintf(afifo, sizeof afifo, "%s%saudio.fifo", tmp, sep);

    setenv("RUNNER_TMP", tmp, 1);
    setenv("FRAMES_FIFO", fifo, 1);
    setenv("AUDIO_OUT", afifo, 1);
    setenv("TMPDIR", tmp, 1);
    setenv("VPOD_MACHINE", "classic", 1);
    setenv("VPOD_MODE", accurate ? "accurate" : "performance", 1);
    setenv("VPOD_CLASSIC_RAM_MB", accurate ? "64" : "96", 1);
    setenv("VPOD_USB_VBUS", "1", 1);

    unlink(fifo);
    unlink(afifo);
    mkfifo(afifo, 0600);

    (*env)->ReleaseStringUTFChars(env, jbody, body);
    (*env)->ReleaseStringUTFChars(env, jdisk, disk);
    (*env)->ReleaseStringUTFChars(env, jtmp, tmp);
    (*env)->ReleaseStringUTFChars(env, jlog, log);
    if (mode) (*env)->ReleaseStringUTFChars(env, jmode, mode);

    g_key_fd = make_key_pipe();
    if (g_key_fd < 0) {
        LOGE("cannot create key pipe");
        return JNI_FALSE;
    }
    redirect_output(log);
    LOGI("starting classic runner: body=%s disk=%s tmp=%s mode=%s",
         g_body, g_disk, tmp, accurate ? "accurate" : "performance");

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
    if (g_key_fd < 0) return;
    unsigned char c = (unsigned char)key;
    ssize_t n = write(g_key_fd, &c, 1);
    if (n < 0 && errno != EAGAIN) LOGE("key write: %s", strerror(errno));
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

JNIEXPORT jint JNICALL
Java_org_vpod_classic_MainActivity_nativeGetCapabilities(JNIEnv *env, jobject thiz) {
    (void)env;
    (void)thiz;
    /* Absent FM radio and raw USB gadget stay inactive on Android hosts */
    return VPOD_CAP_DISPLAY | VPOD_CAP_TOUCH_WHEEL | VPOD_CAP_KEYBOARD
         | VPOD_CAP_AUDIO_OUT | VPOD_CAP_STORAGE;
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
