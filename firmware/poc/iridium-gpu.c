/* iridium-gpu.c -- Mali-400 (Lima) presenter for the Y2 panel.
 *
 * The guest still draws its 320x240 RGB565 frames; this file only changes how
 * they reach the 480x360 panel.  It:
 *   1. opens the Lima render node (/dev/dri/card0) through GBM,
 *   2. creates an EGL/GLES2 context on the Lima DRI driver,
 *   3. renders the guest texture into a 480x360 linear GBM buffer with a
 *      full-screen textured quad,
 *   4. imports that same buffer into the MediaTek display node
 *      (/dev/dri/card1) and page-flips it through KMS.
 *
 * The path is optional.  Any failure returns NULL and leaves the existing
 * /dev/fb0 CPU scaler untouched.  On close the original CRTC/framebuffer is
 * restored so the conduit sees the panel it left.
 */
#define _GNU_SOURCE
#define _FILE_OFFSET_BITS 64
#define EGL_EGLEXT_PROTOTYPES 1
#define GL_GLEXT_PROTOTYPES 1

#include "iridium-gpu.h"
#include "../devices/device.h"

#if !IR_DEV_HAS_GPU_DRM
#include <stdio.h>

struct iridium_gpu *iridium_gpu_open(int width, int height,
                                     char *why, size_t why_size)
{
    (void)width;
    (void)height;
    if (why && why_size > 0)
        snprintf(why, why_size, "DRM/GPU presenter disabled on %s (fbdev path)", IR_DEV_ID);
    return NULL;
}

int iridium_gpu_present_565(struct iridium_gpu *gpu, const uint16_t *pixels,
                            int width, int height)
{
    (void)gpu; (void)pixels; (void)width; (void)height;
    return -1;
}

int iridium_gpu_present_565_native(struct iridium_gpu *gpu,
                                   const uint16_t *pixels,
                                   int width, int height)
{
    (void)gpu; (void)pixels; (void)width; (void)height;
    return -1;
}

int iridium_gpu_present_xrgb(struct iridium_gpu *gpu, const uint32_t *pixels,
                             int width, int height)
{
    (void)gpu; (void)pixels; (void)width; (void)height;
    return -1;
}

int iridium_gpu_present_xrgb_native(struct iridium_gpu *gpu,
                                    const uint32_t *pixels,
                                    int width, int height)
{
    (void)gpu; (void)pixels; (void)width; (void)height;
    return -1;
}

void iridium_gpu_close(struct iridium_gpu *gpu)
{
    (void)gpu;
}
#else

#include <drm_fourcc.h>
#include <drm_mode.h>
#include <errno.h>
#include <fcntl.h>
#include <gbm.h>
#include <poll.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>
#include <xf86drm.h>
#include <xf86drmMode.h>

#include <EGL/egl.h>
#include <EGL/eglext.h>
#include <GLES2/gl2.h>
#include <GLES2/gl2ext.h>

struct iridium_gpu {
    int width;
    int height;

    /* Lima render node and GBM/EGL state. */
    int card_fd;
    struct gbm_device *gbm;
    EGLDisplay egl_display;
    EGLConfig egl_config;
    EGLContext egl_context;
    EGLSurface egl_surface;
    struct gbm_surface *egl_gbm_surface;
    PFNEGLCREATEIMAGEKHRPROC create_image;
    PFNEGLDESTROYIMAGEKHRPROC destroy_image;
    PFNGLEGLIMAGETARGETTEXTURE2DOESPROC image_target_texture;

    /* One linear XRGB8888 scanout buffer, rendered as an FBO. */
    struct gbm_bo *bo;
    int bo_fd;
    uint32_t bo_stride;
    uint32_t bo_offset;
    uint64_t bo_modifier;
    EGLImageKHR image;
    GLuint target_tex;
    GLuint fbo;
    GLuint readback_tex;
    GLuint readback_fbo;
    int can_map;

    /* Guest texture and the full-screen quad. */
    GLuint guest_tex;
    GLuint program;
    GLuint vbo;
    GLint pos_attr;
    GLint tex_attr;
    GLint tex_uniform;
    int guest_w, guest_h;
    GLint guest_internal;
    GLenum guest_format, guest_type;
    int has_bgra_read;
    uint8_t *rgba_buf;
    size_t rgba_buf_size;

    /* Two display-owned XRGB8888 buffers imported into Lima. The GPU renders
     * into the back buffer and KMS flips it; there is no readback or copy.
     * This path needs only the export direction, which the MediaTek driver
     * supports, and avoids the card1 PRIME import that failed. */
    int direct;
    struct scanout {
        uint32_t handle, fb;
        int dma_fd;
        EGLImageKHR image;
        GLuint tex, fbo;
    } scan[2];
    int scan_back;

    /* MediaTek display node and KMS state. */
    int drm_fd;
    int master;
    drmModeRes *res;
    drmModeConnector *connector;
    uint32_t connector_id;
    uint32_t crtc_id;
    drmModeCrtc *orig_crtc;
    drmModeModeInfo mode;
    uint32_t handle;
    uint32_t fb_id;
    uint32_t dumb_handle;
    uint32_t dumb_pitch;
    size_t dumb_size;
    void *dumb_map;
    int using_dumb;
    int flip_pending;
    int flip_done;
};

static int init_direct(struct iridium_gpu *g, char *why, size_t why_size);
static void free_scanouts(struct iridium_gpu *g);

static void set_why(char *why, size_t why_size, const char *text)
{
    if (why && why_size)
        snprintf(why, why_size, "%s", text);
}

static GLuint compile_shader(GLenum type, const char *source)
{
    GLuint shader = glCreateShader(type);
    GLint ok = 0;

    if (!shader)
        return 0;
    glShaderSource(shader, 1, &source, NULL);
    glCompileShader(shader);
    glGetShaderiv(shader, GL_COMPILE_STATUS, &ok);
    if (!ok) {
        char log[512];
        glGetShaderInfoLog(shader, sizeof(log), NULL, log);
        fprintf(stderr, "gpu: shader compile failed: %s\n", log);
        glDeleteShader(shader);
        return 0;
    }
    return shader;
}

static const char *const vertex_source =
    "attribute vec2 a_pos;\n"
    "attribute vec2 a_tex;\n"
    "varying vec2 v_tex;\n"
    "void main() {\n"
    "    v_tex = a_tex;\n"
    "    gl_Position = vec4(a_pos, 0.0, 1.0);\n"
    "}\n";

static const char *const fragment_source =
    "precision mediump float;\n"
    "varying vec2 v_tex;\n"
    "uniform sampler2D u_tex;\n"
    "void main() {\n"
    "    gl_FragColor = texture2D(u_tex, v_tex);\n"
    "}\n";

static int init_egl(struct iridium_gpu *g, char *why, size_t why_size)
{
    static const EGLint config_attrs[] = {
        EGL_SURFACE_TYPE, EGL_WINDOW_BIT,
        EGL_RENDERABLE_TYPE, EGL_OPENGL_ES2_BIT,
        EGL_RED_SIZE, 8,
        EGL_GREEN_SIZE, 8,
        EGL_BLUE_SIZE, 8,
        EGL_ALPHA_SIZE, 0,
        EGL_NONE
    };
    static const EGLint context_attrs[] = {
        EGL_CONTEXT_CLIENT_VERSION, 2,
        EGL_NONE
    };
    EGLint count = 0;

    g->card_fd = open("/dev/dri/card0", O_RDWR | O_CLOEXEC);
    if (g->card_fd < 0) {
        set_why(why, why_size, "cannot open /dev/dri/card0 (Lima render node)");
        return -1;
    }
    g->gbm = gbm_create_device(g->card_fd);
    if (!g->gbm) {
        set_why(why, why_size, "gbm_create_device(card0) failed");
        return -1;
    }
    g->egl_display = eglGetPlatformDisplay(EGL_PLATFORM_GBM_KHR, g->gbm, NULL);
    if (g->egl_display == EGL_NO_DISPLAY) {
        set_why(why, why_size, "eglGetPlatformDisplay(GBM) failed");
        return -1;
    }
    if (!eglInitialize(g->egl_display, NULL, NULL)) {
        set_why(why, why_size, "eglInitialize failed (is lima_dri.so installed?)");
        return -1;
    }
    if (!eglBindAPI(EGL_OPENGL_ES_API)) {
        set_why(why, why_size, "eglBindAPI(GLES) failed");
        return -1;
    }
    if (!eglChooseConfig(g->egl_display, config_attrs, &g->egl_config, 1, &count) ||
        count < 1) {
        set_why(why, why_size, "no EGL GLES2 window config");
        return -1;
    }
    g->egl_context = eglCreateContext(g->egl_display, g->egl_config,
                                      EGL_NO_CONTEXT, context_attrs);
    if (g->egl_context == EGL_NO_CONTEXT) {
        set_why(why, why_size, "eglCreateContext(GLES2) failed");
        return -1;
    }
    /* GBM's EGL platform advertises window configs, not pbuffer configs.
     * The window surface only makes the GL context current; the guest frame
     * is always rendered into the separate 480x360 DMA-BUF FBO below. */
    g->egl_gbm_surface = gbm_surface_create(g->gbm, 16, 16,
                                             GBM_FORMAT_XRGB8888,
                                             GBM_BO_USE_RENDERING);
    if (!g->egl_gbm_surface) {
        set_why(why, why_size, "gbm_surface_create(16x16) failed");
        return -1;
    }
    g->egl_surface = eglCreateWindowSurface(g->egl_display, g->egl_config,
                                            g->egl_gbm_surface, NULL);
    if (g->egl_surface == EGL_NO_SURFACE) {
        set_why(why, why_size, "eglCreateWindowSurface(GBM) failed");
        return -1;
    }
    if (!eglMakeCurrent(g->egl_display, g->egl_surface, g->egl_surface,
                        g->egl_context)) {
        set_why(why, why_size, "eglMakeCurrent failed");
        return -1;
    }
    /* The image's libEGL exports the core entry points directly, but the
     * DMA-BUF image extensions are dispatch entries: fetch them explicitly. */
    g->create_image = (PFNEGLCREATEIMAGEKHRPROC)
        eglGetProcAddress("eglCreateImageKHR");
    g->destroy_image = (PFNEGLDESTROYIMAGEKHRPROC)
        eglGetProcAddress("eglDestroyImageKHR");
    g->image_target_texture = (PFNGLEGLIMAGETARGETTEXTURE2DOESPROC)
        eglGetProcAddress("glEGLImageTargetTexture2DOES");
    if (!g->create_image || !g->destroy_image || !g->image_target_texture) {
        set_why(why, why_size, "EGL/GLES DMA-BUF extension entry points are missing");
        return -1;
    }
    fprintf(stderr, "gpu: EGL %s / GLES %s\n",
            eglQueryString(g->egl_display, EGL_VENDOR),
            (const char *)glGetString(GL_VERSION));
    fprintf(stderr, "gpu: renderer %s\n", (const char *)glGetString(GL_RENDERER));
    return 0;
}

static int init_bo(struct iridium_gpu *g, char *why, size_t why_size)
{
    static const GLenum image_attribs = 0;
    EGLint attrs[32];
    int n = 0;
    EGLBoolean has_modifiers;

    (void)image_attribs;
    g->bo = gbm_bo_create(g->gbm, (uint32_t)g->width, (uint32_t)g->height,
                          GBM_FORMAT_XRGB8888,
                          GBM_BO_USE_RENDERING | GBM_BO_USE_LINEAR);
    if (!g->bo) {
        /* Some Lima/GBM versions reject LINEAR; try the ordinary rendering
         * allocation.  The display import below is the authority on whether
         * the buffer can be scanned out. */
        g->bo = gbm_bo_create(g->gbm, (uint32_t)g->width, (uint32_t)g->height,
                              GBM_FORMAT_XRGB8888, GBM_BO_USE_RENDERING);
    }
    if (!g->bo) {
        set_why(why, why_size, "gbm_bo_create(480x360 XRGB8888) failed");
        return -1;
    }
    g->bo_fd = gbm_bo_get_fd(g->bo);
    if (g->bo_fd < 0) {
        set_why(why, why_size, "gbm_bo_get_fd failed");
        return -1;
    }
    g->bo_stride = gbm_bo_get_stride(g->bo);
    g->bo_offset = gbm_bo_get_offset(g->bo, 0);
    g->bo_modifier = gbm_bo_get_modifier(g->bo);
    has_modifiers = eglQueryString(g->egl_display, EGL_EXTENSIONS) &&
                    strstr(eglQueryString(g->egl_display, EGL_EXTENSIONS),
                           "EGL_EXT_image_dma_buf_import_modifiers");

    attrs[n++] = EGL_WIDTH;
    attrs[n++] = g->width;
    attrs[n++] = EGL_HEIGHT;
    attrs[n++] = g->height;
    attrs[n++] = EGL_LINUX_DRM_FOURCC_EXT;
    attrs[n++] = GBM_FORMAT_XRGB8888;
    attrs[n++] = EGL_DMA_BUF_PLANE0_FD_EXT;
    attrs[n++] = g->bo_fd;
    attrs[n++] = EGL_DMA_BUF_PLANE0_OFFSET_EXT;
    attrs[n++] = (EGLint)g->bo_offset;
    attrs[n++] = EGL_DMA_BUF_PLANE0_PITCH_EXT;
    attrs[n++] = (EGLint)g->bo_stride;
    if (has_modifiers && g->bo_modifier != DRM_FORMAT_MOD_INVALID) {
        attrs[n++] = EGL_DMA_BUF_PLANE0_MODIFIER_LO_EXT;
        attrs[n++] = (EGLint)(uint32_t)g->bo_modifier;
        attrs[n++] = EGL_DMA_BUF_PLANE0_MODIFIER_HI_EXT;
        attrs[n++] = (EGLint)(uint32_t)(g->bo_modifier >> 32);
    }
    attrs[n++] = EGL_NONE;

    g->image = g->create_image(g->egl_display, EGL_NO_CONTEXT,
                               EGL_LINUX_DMA_BUF_EXT, NULL, attrs);
    if (g->image == EGL_NO_IMAGE_KHR) {
        set_why(why, why_size, "eglCreateImageKHR(dmabuf) failed");
        return -1;
    }

    glGenTextures(1, &g->target_tex);
    glBindTexture(GL_TEXTURE_2D, g->target_tex);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    g->image_target_texture(GL_TEXTURE_2D, (GLeglImageOES)g->image);
    if (glGetError() != GL_NO_ERROR) {
        set_why(why, why_size, "glEGLImageTargetTexture2DOES failed");
        return -1;
    }

    glGenFramebuffers(1, &g->fbo);
    glBindFramebuffer(GL_FRAMEBUFFER, g->fbo);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0,
                           GL_TEXTURE_2D, g->target_tex, 0);
    if (glCheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE) {
        set_why(why, why_size, "GL framebuffer for the GBM buffer is incomplete");
        return -1;
    }

    /* The EGLImage-backed FBO is complete but Lima rejects glReadPixels from
     * it.  This ordinary RGBA FBO is the readback target used when the
     * MediaTek dumb-buffer fallback is active. */
    glGenTextures(1, &g->readback_tex);
    glBindTexture(GL_TEXTURE_2D, g->readback_tex);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, g->width, g->height, 0,
                 GL_RGBA, GL_UNSIGNED_BYTE, NULL);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glGenFramebuffers(1, &g->readback_fbo);
    glBindFramebuffer(GL_FRAMEBUFFER, g->readback_fbo);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0,
                           GL_TEXTURE_2D, g->readback_tex, 0);
    if (glCheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE) {
        set_why(why, why_size, "GL readback framebuffer is incomplete");
        return -1;
    }
    /* Rendering into the EGLImage-backed FBO and then reading it back is not
     * usable on this Lima/MediaTek pair (glReadPixels returns
     * GL_INVALID_OPERATION, and the mapped path times out).  The normal
     * readback FBO above is the only reliable CPU-visible target. */
    g->can_map = 0;
    return 0;
}

static int init_gl(struct iridium_gpu *g, char *why, size_t why_size)
{
    static const GLfloat vertices[] = {
        /* x, y, u, v.  The guest's first data row is its top row; the KMS
         * scanout reads memory bottom-up, so put v=0 at the bottom of the
         * GL framebuffer.  The display then shows the guest upright. */
        -1.0f, -1.0f, 0.0f, 0.0f,
         1.0f, -1.0f, 1.0f, 0.0f,
        -1.0f,  1.0f, 0.0f, 1.0f,
         1.0f,  1.0f, 1.0f, 1.0f
    };
    GLuint vs, fs;
    GLint ok = 0;

    vs = compile_shader(GL_VERTEX_SHADER, vertex_source);
    fs = compile_shader(GL_FRAGMENT_SHADER, fragment_source);
    if (!vs || !fs) {
        if (vs) glDeleteShader(vs);
        if (fs) glDeleteShader(fs);
        set_why(why, why_size, "GLES shader compilation failed");
        return -1;
    }
    g->program = glCreateProgram();
    glAttachShader(g->program, vs);
    glAttachShader(g->program, fs);
    glBindAttribLocation(g->program, 0, "a_pos");
    glBindAttribLocation(g->program, 1, "a_tex");
    glLinkProgram(g->program);
    glDeleteShader(vs);
    glDeleteShader(fs);
    glGetProgramiv(g->program, GL_LINK_STATUS, &ok);
    if (!ok) {
        char log[512];
        glGetProgramInfoLog(g->program, sizeof(log), NULL, log);
        fprintf(stderr, "gpu: program link failed: %s\n", log);
        set_why(why, why_size, "GLES program link failed");
        return -1;
    }
    g->pos_attr = glGetAttribLocation(g->program, "a_pos");
    g->tex_attr = glGetAttribLocation(g->program, "a_tex");
    g->tex_uniform = glGetUniformLocation(g->program, "u_tex");
    if (g->pos_attr < 0 || g->tex_attr < 0 || g->tex_uniform < 0) {
        set_why(why, why_size, "GLES shader attributes are missing");
        return -1;
    }

    glGenTextures(1, &g->guest_tex);
    glBindTexture(GL_TEXTURE_2D, g->guest_tex);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);

    glGenBuffers(1, &g->vbo);
    glBindBuffer(GL_ARRAY_BUFFER, g->vbo);
    glBufferData(GL_ARRAY_BUFFER, sizeof(vertices), vertices, GL_STATIC_DRAW);
    glUseProgram(g->program);
    glUniform1i(g->tex_uniform, 0);
    glDisable(GL_DEPTH_TEST);
    glDisable(GL_BLEND);
    {
        const char *extensions = (const char *)glGetString(GL_EXTENSIONS);
        g->has_bgra_read = extensions &&
            strstr(extensions, "GL_EXT_read_format_bgra") != NULL;
    }
    if (glGetError() != GL_NO_ERROR) {
        set_why(why, why_size, "GLES setup failed");
        return -1;
    }
    return 0;
}

static drmModeModeInfo *find_mode(drmModeConnector *connector,
                                  int width, int height)
{
    for (int i = 0; i < connector->count_modes; i++) {
        if ((int)connector->modes[i].hdisplay == width &&
            (int)connector->modes[i].vdisplay == height)
            return &connector->modes[i];
    }
    return connector->count_modes ? &connector->modes[0] : NULL;
}

/* The MediaTek DRM node advertises PRIME import but rejects the Lima dma-buf
 * with EINVAL on this kernel.  A dumb buffer is allocated by card1 itself, so
 * KMS can scan it out without PRIME.  The GPU still renders the scaled frame;
 * present() copies the 480x360 result here before the page flip. */
static int init_dumb(struct iridium_gpu *g, char *why, size_t why_size)
{
    struct drm_mode_create_dumb create = {0};
    struct drm_mode_map_dumb map = {0};

    create.width = (uint32_t)g->width;
    create.height = (uint32_t)g->height;
    create.bpp = 32;
    if (ioctl(g->drm_fd, DRM_IOCTL_MODE_CREATE_DUMB, &create) < 0) {
        set_why(why, why_size, "DRM_IOCTL_MODE_CREATE_DUMB(card1) failed");
        return -1;
    }
    g->dumb_handle = create.handle;
    g->dumb_pitch = create.pitch;
    g->dumb_size = create.size;
    {
        uint32_t handles[4] = {create.handle, 0, 0, 0};
        uint32_t pitches[4] = {create.pitch, 0, 0, 0};
        uint32_t offsets[4] = {0, 0, 0, 0};

        if (drmModeAddFB2(g->drm_fd, (uint32_t)g->width,
                          (uint32_t)g->height, DRM_FORMAT_XRGB8888,
                          handles, pitches, offsets, &g->fb_id, 0) != 0) {
            fprintf(stderr,
                    "gpu: dumb create %ux%u pitch=%u size=%llu handle=%u; drmModeAddFB2 failed: %s\n",
                    create.width, create.height, create.pitch,
                    (unsigned long long)create.size,
                    create.handle, strerror(errno));
            set_why(why, why_size, "drmModeAddFB2(MediaTek dumb buffer) failed");
            return -1;
        }
    }
    map.handle = create.handle;
    if (ioctl(g->drm_fd, DRM_IOCTL_MODE_MAP_DUMB, &map) < 0) {
        set_why(why, why_size, "DRM_IOCTL_MODE_MAP_DUMB(card1) failed");
        return -1;
    }
    g->dumb_map = mmap(NULL, create.size, PROT_READ | PROT_WRITE, MAP_SHARED,
                       g->drm_fd, map.offset);
    if (g->dumb_map == MAP_FAILED) {
        g->dumb_map = NULL;
        set_why(why, why_size, "mmap(MediaTek dumb buffer) failed");
        return -1;
    }
    g->using_dumb = 1;
    fprintf(stderr,
            "gpu: PRIME import rejected; using MediaTek dumb scanout %ux%u pitch=%u + GPU-to-KMS copy\n",
            g->width, g->height, create.pitch);
    return 0;
}

static int init_drm(struct iridium_gpu *g, char *why, size_t why_size)
{
    drmModeEncoder *encoder = NULL;
    drmModeModeInfo *mode = NULL;
    uint32_t handles[4] = {0};
    uint32_t pitches[4] = {0};
    uint32_t offsets[4] = {0};
    uint64_t modifiers[4] = {DRM_FORMAT_MOD_INVALID};

    g->drm_fd = open("/dev/dri/card1", O_RDWR | O_CLOEXEC);
    if (g->drm_fd < 0) {
        set_why(why, why_size, "cannot open /dev/dri/card1 (MediaTek display)");
        return -1;
    }
    if (drmSetMaster(g->drm_fd) < 0) {
        set_why(why, why_size, "drmSetMaster(card1) failed");
        return -1;
    }
    g->master = 1;
    g->res = drmModeGetResources(g->drm_fd);
    if (!g->res) {
        set_why(why, why_size, "drmModeGetResources failed");
        return -1;
    }
    for (int i = 0; i < g->res->count_connectors; i++) {
        drmModeConnector *candidate =
            drmModeGetConnector(g->drm_fd, g->res->connectors[i]);
        if (candidate && candidate->connection == DRM_MODE_CONNECTED &&
            candidate->count_modes > 0) {
            g->connector = candidate;
            g->connector_id = candidate->connector_id;
            break;
        }
        if (candidate)
            drmModeFreeConnector(candidate);
    }
    if (!g->connector) {
        set_why(why, why_size, "no connected MediaTek connector");
        return -1;
    }
    mode = find_mode(g->connector, g->width, g->height);
    if (!mode) {
        set_why(why, why_size, "connector has no display mode");
        return -1;
    }
    g->mode = *mode;
    if (g->connector->encoder_id) {
        encoder = drmModeGetEncoder(g->drm_fd, g->connector->encoder_id);
        if (encoder)
            g->crtc_id = encoder->crtc_id;
    }
    if (!g->crtc_id && g->res->count_crtcs)
        g->crtc_id = g->res->crtcs[0];
    if (encoder)
        drmModeFreeEncoder(encoder);
    if (!g->crtc_id) {
        set_why(why, why_size, "no MediaTek CRTC");
        return -1;
    }
    g->orig_crtc = drmModeGetCrtc(g->drm_fd, g->crtc_id);

    /* The fastest path first: render into the display controller's own
     * buffers. If any step is unavailable, keep trying the old GBM path. */
    if (init_direct(g, why, why_size) == 0) {
        if (drmModeSetCrtc(g->drm_fd, g->crtc_id, g->scan[0].fb, 0, 0,
                           &g->connector_id, 1, &g->mode) != 0) {
            set_why(why, why_size, "drmModeSetCrtc(direct scanout) failed");
            free_scanouts(g);
            return -1;
        }
        fprintf(stderr, "gpu: direct scanout active (Lima renders into card1 buffers, no readback)\n");
        return 0;
    }
    fprintf(stderr, "gpu: direct scanout unavailable (%s); trying the old copy path\n",
            why && why[0] ? why : "unknown");

    {
        uint32_t own_handle = 0;
        struct stat st;
        char fdpath[64] = "?";
        char link[128] = "?";
        int own_rc;
        int own_err;

        fstat(g->bo_fd, &st);
        snprintf(fdpath, sizeof(fdpath), "/proc/self/fd/%d", g->bo_fd);
        if (readlink(fdpath, link, sizeof(link) - 1) < 0)
            snprintf(link, sizeof(link), "readlink failed: %s", strerror(errno));
        else
            link[sizeof(link) - 1] = 0;
        own_rc = drmPrimeFDToHandle(g->card_fd, g->bo_fd, &own_handle);
        own_err = errno;
        if (own_rc == 0)
            drmCloseBufferHandle(g->card_fd, own_handle);
        fprintf(stderr,
                "gpu: bo fd=%d size=%lld mode=0%o target=%s stride=%u offset=%u modifier=0x%llx card0import=%d/%s\n",
                g->bo_fd, (long long)st.st_size, (unsigned int)st.st_mode,
                link, g->bo_stride, g->bo_offset,
                (unsigned long long)g->bo_modifier, own_rc,
                own_rc == 0 ? "ok" : strerror(own_err));
    }
    if (drmPrimeFDToHandle(g->drm_fd, g->bo_fd, &g->handle) == 0) {
        handles[0] = g->handle;
        pitches[0] = g->bo_stride;
        offsets[0] = g->bo_offset;
        modifiers[0] = g->bo_modifier;
        if (g->bo_modifier != DRM_FORMAT_MOD_INVALID &&
            drmModeAddFB2WithModifiers(g->drm_fd, (uint32_t)g->width,
                                       (uint32_t)g->height, DRM_FORMAT_XRGB8888,
                                       handles, pitches, offsets, modifiers,
                                       &g->fb_id, DRM_MODE_FB_MODIFIERS) != 0) {
            g->fb_id = 0;
        }
        if (!g->fb_id &&
            drmModeAddFB2(g->drm_fd, (uint32_t)g->width, (uint32_t)g->height,
                          DRM_FORMAT_XRGB8888, handles, pitches, offsets,
                          &g->fb_id, 0) != 0) {
            if (drmModeAddFB(g->drm_fd, (uint32_t)g->width, (uint32_t)g->height,
                             32, 24, g->bo_stride, g->handle, &g->fb_id) != 0)
                g->fb_id = 0;
        }
    }
    if (!g->fb_id) {
        int err = errno;
        uint64_t cap1 = 0, cap0 = 0;

        drmGetCap(g->drm_fd, DRM_CAP_PRIME, &cap1);
        drmGetCap(g->card_fd, DRM_CAP_PRIME, &cap0);
        fprintf(stderr,
                "gpu: card1 PRIME import/FB failed (%s; caps card1=0x%llx card0=0x%llx); falling back to dumb scanout\n",
                strerror(err), (unsigned long long)cap1,
                (unsigned long long)cap0);
        if (init_dumb(g, why, why_size) != 0)
            return -1;
    }
    if (drmModeSetCrtc(g->drm_fd, g->crtc_id, g->fb_id, 0, 0,
                       &g->connector_id, 1, &g->mode) != 0) {
        set_why(why, why_size, "drmModeSetCrtc(card1) failed");
        return -1;
    }
    return 0;
}

static void page_flip_handler(int fd, unsigned int sequence, unsigned int sec,
                              unsigned int usec, void *data)
{
    struct iridium_gpu *g = data;
    (void)fd;
    (void)sequence;
    (void)sec;
    (void)usec;
    g->flip_done = 1;
}

static int wait_flip(struct iridium_gpu *g)
{
    drmEventContext event = {0};

    event.version = 2;
    event.page_flip_handler = page_flip_handler;
    while (!g->flip_done) {
        struct pollfd p = { g->drm_fd, POLLIN, 0 };
        int ready = poll(&p, 1, 200);

        if (ready < 0 && errno == EINTR)
            continue;
        if (ready <= 0)
            return -1;
        if (drmHandleEvent(g->drm_fd, &event) != 0)
            return -1;
    }
    g->flip_pending = 0;
    return 0;
}

static void free_scanouts(struct iridium_gpu *g)
{
    for (int i = 0; i < 2; i++) {
        struct scanout *s = &g->scan[i];

        if (s->fbo && g->egl_context != EGL_NO_CONTEXT)
            glDeleteFramebuffers(1, &s->fbo);
        if (s->tex && g->egl_context != EGL_NO_CONTEXT)
            glDeleteTextures(1, &s->tex);
        if (s->image != EGL_NO_IMAGE_KHR && g->destroy_image)
            g->destroy_image(g->egl_display, s->image);
        if (g->drm_fd >= 0) {
            if (s->fb)
                drmModeRmFB(g->drm_fd, s->fb);
            if (s->handle)
                drmModeDestroyDumbBuffer(g->drm_fd, s->handle);
        }
        if (s->dma_fd >= 0)
            close(s->dma_fd);
        memset(s, 0, sizeof(*s));
        s->dma_fd = -1;
    }
    g->direct = 0;
}

/* Allocate both scanout buffers on card1 and import them into Lima. The
 * MediaTek dumb buffer is linear and exportable; Lima imported it in the
 * 2026-12-12 probe and rendered into the exported FBO. */
static int init_direct(struct iridium_gpu *g, char *why, size_t why_size)
{
    for (int i = 0; i < 2; i++) {
        struct scanout *s = &g->scan[i];
        struct drm_mode_create_dumb create = {0};
        EGLint attrs[] = {
            EGL_WIDTH, g->width,
            EGL_HEIGHT, g->height,
            EGL_LINUX_DRM_FOURCC_EXT, DRM_FORMAT_XRGB8888,
            EGL_DMA_BUF_PLANE0_FD_EXT, -1,
            EGL_DMA_BUF_PLANE0_OFFSET_EXT, 0,
            EGL_DMA_BUF_PLANE0_PITCH_EXT, 0,
            EGL_NONE
        };

        s->dma_fd = -1;
        create.width = (uint32_t)g->width;
        create.height = (uint32_t)g->height;
        create.bpp = 32;
        if (ioctl(g->drm_fd, DRM_IOCTL_MODE_CREATE_DUMB, &create) < 0) {
            set_why(why, why_size, "card1 cannot create the direct scanout buffer");
            goto fail;
        }
        s->handle = create.handle;
        if (drmModeAddFB(g->drm_fd, (uint32_t)g->width, (uint32_t)g->height,
                         24, 32, create.pitch, s->handle, &s->fb) != 0) {
            set_why(why, why_size, "card1 cannot make the direct scanout FB");
            goto fail;
        }
        if (drmPrimeHandleToFD(g->drm_fd, s->handle, DRM_CLOEXEC, &s->dma_fd) != 0) {
            set_why(why, why_size, "card1 cannot export the direct scanout buffer");
            goto fail;
        }
        attrs[7] = s->dma_fd;
        attrs[11] = (EGLint)create.pitch;
        s->image = g->create_image(g->egl_display, EGL_NO_CONTEXT,
                                   EGL_LINUX_DMA_BUF_EXT, NULL, attrs);
        if (s->image == EGL_NO_IMAGE_KHR) {
            set_why(why, why_size, "Lima cannot import the card1 scanout buffer");
            goto fail;
        }
        glGenTextures(1, &s->tex);
        glBindTexture(GL_TEXTURE_2D, s->tex);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
        g->image_target_texture(GL_TEXTURE_2D, (GLeglImageOES)s->image);
        if (glGetError() != GL_NO_ERROR) {
            set_why(why, why_size, "Lima cannot bind the card1 scanout texture");
            goto fail;
        }
        glGenFramebuffers(1, &s->fbo);
        glBindFramebuffer(GL_FRAMEBUFFER, s->fbo);
        glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0,
                               GL_TEXTURE_2D, s->tex, 0);
        if (glCheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE) {
            set_why(why, why_size, "Lima FBO on the card1 scanout buffer is incomplete");
            goto fail;
        }
    }
    g->scan_back = 1;
    g->direct = 1;
    return 0;

fail:
    free_scanouts(g);
    return -1;
}

/* Render one guest or UI frame into the next display buffer and flip it. The
 * previous flip is completed first, so the buffer about to be written is not
 * on screen. The flip itself is not waited for here: the next present does it,
 * which lets a frame at the guest's rate go out at the next vblank. */
static int present_direct(struct iridium_gpu *g, const void *pixels,
                          int width, int height, GLenum format, GLenum type,
                          int native)
{
    int b;
    GLint internal = format == GL_RGBA ? GL_RGBA : GL_RGB;

    if (g->flip_pending && wait_flip(g) != 0) {
        fprintf(stderr, "gpu: direct page flip wait failed\n");
        return -1;
    }
    b = g->scan_back;
    glBindFramebuffer(GL_FRAMEBUFFER, g->scan[b].fbo);
    if (native) {
        int ox = (g->width - width) / 2, oy = (g->height - height) / 2;
        if (ox < 0) ox = 0;
        if (oy < 0) oy = 0;
        glViewport(0, 0, g->width, g->height);
        glClearColor(0.0f, 0.0f, 0.0f, 1.0f);
        glClear(GL_COLOR_BUFFER_BIT);
        glViewport(ox, oy, width, height);
    } else {
        glViewport(0, 0, g->width, g->height);
    }
    glUseProgram(g->program);
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, g->guest_tex);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER,
                    native ? GL_NEAREST : GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER,
                    native ? GL_NEAREST : GL_LINEAR);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
    if (g->guest_w != width || g->guest_h != height ||
        g->guest_internal != internal || g->guest_format != format ||
        g->guest_type != type) {
        glTexImage2D(GL_TEXTURE_2D, 0, internal, width, height, 0,
                     format, type, pixels);
        g->guest_w = width;
        g->guest_h = height;
        g->guest_internal = internal;
        g->guest_format = format;
        g->guest_type = type;
    } else {
        glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, width, height,
                        format, type, pixels);
    }
    glUniform1i(g->tex_uniform, 0);
    glBindBuffer(GL_ARRAY_BUFFER, g->vbo);
    glEnableVertexAttribArray((GLuint)g->pos_attr);
    glVertexAttribPointer((GLuint)g->pos_attr, 2, GL_FLOAT, GL_FALSE,
                          4 * sizeof(GLfloat), (const void *)0);
    glEnableVertexAttribArray((GLuint)g->tex_attr);
    glVertexAttribPointer((GLuint)g->tex_attr, 2, GL_FLOAT, GL_FALSE,
                          4 * sizeof(GLfloat),
                          (const void *)(2 * sizeof(GLfloat)));
    glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
    glFinish();
    {
        GLenum err = glGetError();

        if (err != GL_NO_ERROR) {
            fprintf(stderr, "gpu: direct draw GL error 0x%x\n", (unsigned int)err);
            return -1;
        }
    }
    if (drmModePageFlip(g->drm_fd, g->crtc_id, g->scan[b].fb,
                        DRM_MODE_PAGE_FLIP_EVENT, g) != 0) {
        fprintf(stderr, "gpu: direct page flip failed: %s\n", strerror(errno));
        return -1;
    }
    g->flip_pending = 1;
    g->flip_done = 0;
    g->scan_back ^= 1;
    return 0;
}

static int present(struct iridium_gpu *g, const void *pixels,
                   int width, int height, GLenum format, GLenum type,
                   int native)
{
    if (!g || !pixels)
        return -1;
    if (g->direct)
        return present_direct(g, pixels, width, height, format, type, native);
    if (width != 320 || height != 240)
        return -1;
    if (g->flip_pending && wait_flip(g) != 0)
        return -1;

    glBindFramebuffer(GL_FRAMEBUFFER,
                      g->using_dumb && !g->can_map ? g->readback_fbo : g->fbo);
    glViewport(0, 0, g->width, g->height);
    glClearColor(0.0f, 0.0f, 0.0f, 1.0f);
    glClear(GL_COLOR_BUFFER_BIT);
    if (native) {
        int ox = (g->width - width) / 2, oy = (g->height - height) / 2;
        if (ox < 0) ox = 0;
        if (oy < 0) oy = 0;
        glViewport(ox, oy, width, height);
    }
    glUseProgram(g->program);
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, g->guest_tex);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER,
                    native ? GL_NEAREST : GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER,
                    native ? GL_NEAREST : GL_LINEAR);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
    {
        GLint internal = format == GL_RGBA ? GL_RGBA : GL_RGB;
        if (g->guest_w != width || g->guest_h != height ||
            g->guest_internal != internal || g->guest_format != format ||
            g->guest_type != type) {
            glTexImage2D(GL_TEXTURE_2D, 0, internal, width, height, 0,
                         format, type, pixels);
            g->guest_w = width;
            g->guest_h = height;
            g->guest_internal = internal;
            g->guest_format = format;
            g->guest_type = type;
        } else {
            glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, width, height,
                            format, type, pixels);
        }
    }
    glUniform1i(g->tex_uniform, 0);
    glBindBuffer(GL_ARRAY_BUFFER, g->vbo);
    glEnableVertexAttribArray((GLuint)g->pos_attr);
    glVertexAttribPointer((GLuint)g->pos_attr, 2, GL_FLOAT, GL_FALSE,
                          4 * sizeof(GLfloat), (const void *)0);
    glEnableVertexAttribArray((GLuint)g->tex_attr);
    glVertexAttribPointer((GLuint)g->tex_attr, 2, GL_FLOAT, GL_FALSE,
                          4 * sizeof(GLfloat),
                          (const void *)(2 * sizeof(GLfloat)));
    glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
    glFinish();
    {
        GLenum err = glGetError();

        if (err != GL_NO_ERROR) {
            fprintf(stderr, "gpu: draw GL error 0x%x\n", (unsigned int)err);
            return -1;
        }
    }

    if (g->using_dumb) {
        int direct_bgra = g->dumb_pitch == (uint32_t)g->width * 4 &&
                          g->has_bgra_read;

        if (!g->dumb_map)
            return -1;
        if (g->can_map) {
            uint32_t stride = 0;
            void *map_data = NULL;
            void *src = gbm_bo_map(g->bo, 0, 0, (uint32_t)g->width,
                                   (uint32_t)g->height, GBM_BO_TRANSFER_READ,
                                   &stride, &map_data);

            if (!src)
                return -1;
            for (int y = 0; y < g->height; y++)
                memcpy((uint8_t *)g->dumb_map + (size_t)y * g->dumb_pitch,
                       (const uint8_t *)src + (size_t)y * stride,
                       (size_t)g->width * 4);
            gbm_bo_unmap(g->bo, map_data);
            goto copied_frame;
        }
        glPixelStorei(GL_PACK_ALIGNMENT, 4);
        if (direct_bgra) {
            /* The KMS dumb buffer is XRGB8888, whose bytes are B,G,R,X.
             * BGRA readback writes B,G,R,A directly with no swizzle; the
             * unused alpha is the X byte. */
            glReadPixels(0, 0, g->width, g->height, GL_BGRA_EXT, GL_UNSIGNED_BYTE,
                         g->dumb_map);
            if (glGetError() == GL_NO_ERROR)
                direct_bgra = 1;
            else
                direct_bgra = g->has_bgra_read = 0;
        }
        if (!direct_bgra) {
            size_t need = (size_t)g->width * g->height * 4;
            if (g->rgba_buf_size < need) {
                uint8_t *nb = realloc(g->rgba_buf, need);
                if (!nb)
                    return -1;
                g->rgba_buf = nb;
                g->rgba_buf_size = need;
            }
            uint8_t *rgba = g->rgba_buf;
            glReadPixels(0, 0, g->width, g->height, GL_RGBA, GL_UNSIGNED_BYTE,
                         rgba);
            if (glGetError() != GL_NO_ERROR) {
                fprintf(stderr, "gpu: glReadPixels failed\n");
                return -1;
            }
            for (int y = 0; y < g->height; y++) {
                uint32_t *dst = (uint32_t *)((uint8_t *)g->dumb_map +
                                             (size_t)y * g->dumb_pitch);
                const uint8_t *src = rgba + (size_t)y * g->width * 4;

                for (int x = 0; x < g->width; x++) {
                    dst[x] = ((uint32_t)src[x * 4] << 16) |
                             ((uint32_t)src[x * 4 + 1] << 8) |
                             (uint32_t)src[x * 4 + 2];
                }
            }
        }
    }
copied_frame:

    if (drmModePageFlip(g->drm_fd, g->crtc_id, g->fb_id,
                        DRM_MODE_PAGE_FLIP_EVENT, g) != 0) {
        fprintf(stderr, "gpu: drmModePageFlip failed: %s\n", strerror(errno));
        return -1;
    }
    g->flip_pending = 1;
    g->flip_done = 0;
    if (wait_flip(g) != 0) {
        fprintf(stderr, "gpu: page flip wait failed\n");
        return -1;
    }
    return 0;
}

struct iridium_gpu *iridium_gpu_open(int width, int height,
                                     char *why, size_t why_size)
{
    struct iridium_gpu *g;

    if (why && why_size)
        why[0] = 0;
    /* The image carries several DRI modules in /usr/lib/dri once this driver
     * is installed; select Lima explicitly for the KBus/render node. */
    setenv("MESA_LOADER_DRIVER_OVERRIDE", "lima", 0);
    g = calloc(1, sizeof(*g));
    if (!g) {
        set_why(why, why_size, "out of memory");
        return NULL;
    }
    g->width = width;
    g->height = height;
    g->card_fd = -1;
    g->drm_fd = -1;
    g->bo_fd = -1;
    g->egl_display = EGL_NO_DISPLAY;
    g->egl_context = EGL_NO_CONTEXT;
    g->egl_surface = EGL_NO_SURFACE;

    if (init_egl(g, why, why_size) != 0 ||
        init_bo(g, why, why_size) != 0 ||
        init_gl(g, why, why_size) != 0 ||
        init_drm(g, why, why_size) != 0) {
        iridium_gpu_close(g);
        return NULL;
    }
    fprintf(stderr, "gpu: presenter ready (%dx%d, card0/render + card1/KMS)\n",
            width, height);
    return g;
}

int iridium_gpu_present_565(struct iridium_gpu *gpu, const uint16_t *pixels,
                            int width, int height)
{
    return present(gpu, pixels, width, height, GL_RGB,
                   GL_UNSIGNED_SHORT_5_6_5, 0);
}

int iridium_gpu_present_565_native(struct iridium_gpu *gpu,
                                   const uint16_t *pixels,
                                   int width, int height)
{
    return present(gpu, pixels, width, height, GL_RGB,
                   GL_UNSIGNED_SHORT_5_6_5, 1);
}

int iridium_gpu_present_xrgb(struct iridium_gpu *gpu, const uint32_t *pixels,
                             int width, int height)
{
    return present(gpu, pixels, width, height, GL_RGBA, GL_UNSIGNED_BYTE, 0);
}

int iridium_gpu_present_xrgb_native(struct iridium_gpu *gpu,
                                    const uint32_t *pixels,
                                    int width, int height)
{
    return present(gpu, pixels, width, height, GL_RGBA, GL_UNSIGNED_BYTE, 1);
}

void iridium_gpu_close(struct iridium_gpu *gpu)
{
    if (!gpu)
        return;

    if (gpu->egl_display != EGL_NO_DISPLAY &&
        gpu->egl_context != EGL_NO_CONTEXT) {
        eglMakeCurrent(gpu->egl_display, gpu->egl_surface, gpu->egl_surface,
                       gpu->egl_context);
    }

    if (gpu->drm_fd >= 0) {
        if (gpu->orig_crtc && gpu->orig_crtc->buffer_id)
            drmModeSetCrtc(gpu->drm_fd, gpu->crtc_id, gpu->orig_crtc->buffer_id,
                           gpu->orig_crtc->x, gpu->orig_crtc->y,
                           &gpu->connector_id, 1, &gpu->orig_crtc->mode);
        if (gpu->direct)
            free_scanouts(gpu);
        if (gpu->fb_id)
            drmModeRmFB(gpu->drm_fd, gpu->fb_id);
        if (gpu->dumb_map)
            munmap(gpu->dumb_map, gpu->dumb_size);
        if (gpu->dumb_handle)
            drmModeDestroyDumbBuffer(gpu->drm_fd, gpu->dumb_handle);
        if (gpu->handle)
            drmCloseBufferHandle(gpu->drm_fd, gpu->handle);
        if (gpu->master)
            drmDropMaster(gpu->drm_fd);
        if (gpu->orig_crtc)
            drmModeFreeCrtc(gpu->orig_crtc);
        if (gpu->connector)
            drmModeFreeConnector(gpu->connector);
        if (gpu->res)
            drmModeFreeResources(gpu->res);
        close(gpu->drm_fd);
    }

    if (gpu->egl_display != EGL_NO_DISPLAY) {
        if (gpu->egl_context != EGL_NO_CONTEXT) {
            if (gpu->guest_tex) glDeleteTextures(1, &gpu->guest_tex);
            if (gpu->target_tex) glDeleteTextures(1, &gpu->target_tex);
            if (gpu->readback_tex) glDeleteTextures(1, &gpu->readback_tex);
            if (gpu->fbo) glDeleteFramebuffers(1, &gpu->fbo);
            if (gpu->readback_fbo) glDeleteFramebuffers(1, &gpu->readback_fbo);
            if (gpu->vbo) glDeleteBuffers(1, &gpu->vbo);
            if (gpu->program) glDeleteProgram(gpu->program);
        }
        if (gpu->image != EGL_NO_IMAGE_KHR && gpu->destroy_image)
            gpu->destroy_image(gpu->egl_display, gpu->image);
        if (gpu->egl_surface != EGL_NO_SURFACE)
            eglDestroySurface(gpu->egl_display, gpu->egl_surface);
        if (gpu->egl_context != EGL_NO_CONTEXT)
            eglDestroyContext(gpu->egl_display, gpu->egl_context);
        eglTerminate(gpu->egl_display);
        if (gpu->egl_gbm_surface)
            gbm_surface_destroy(gpu->egl_gbm_surface);
    }
    if (gpu->bo)
        gbm_bo_destroy(gpu->bo);
    if (gpu->gbm)
        gbm_device_destroy(gpu->gbm);
    if (gpu->card_fd >= 0)
        close(gpu->card_fd);
    free(gpu->rgba_buf);
    free(gpu);
}
#endif /* !IR_DEV_HAS_GPU_DRM */
