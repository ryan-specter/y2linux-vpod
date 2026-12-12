/* podium-dmabuf-probe -- can Lima render into a display-owned scanout buffer?
 *
 * The normal GPU presenter renders to a Lima buffer and copies the result back
 * to a MediaTek dumb buffer, because card1 rejects the Lima DMA-BUF for PRIME
 * import. That copy makes the GPU slower than the CPU scaler. This probe tries
 * the other direction: allocate the buffer on card1, export it as a DMA-BUF,
 * import it into Lima through EGL, and render into it. It does not set a mode
 * or flip, so the running screen is not changed.
 *
 * Exit 0 when Lima rendered into a card1 buffer; 1 otherwise. Every step and
 * the card1 PRIME capability are printed.
 */
#define _GNU_SOURCE
#define EGL_EGLEXT_PROTOTYPES 1
#define GL_GLEXT_PROTOTYPES 1

#include <drm_fourcc.h>
#include <errno.h>
#include <fcntl.h>
#include <linux/dma-buf.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <unistd.h>
#include <xf86drm.h>
#include <xf86drmMode.h>

#include <EGL/egl.h>
#include <EGL/eglext.h>
#include <GLES2/gl2.h>
#include <GLES2/gl2ext.h>

#define WIDTH 480
#define HEIGHT 360
#define BPP 32

struct egl_state {
    EGLDisplay display;
    EGLConfig config;
    EGLContext context;
    EGLSurface surface;
    PFNEGLCREATEIMAGEKHRPROC create_image;
    PFNEGLDESTROYIMAGEKHRPROC destroy_image;
    PFNGLEGLIMAGETARGETTEXTURE2DOESPROC image_texture;
};

static int egl_init(struct egl_state *e)
{
    const EGLint config_attrs[] = {
        EGL_SURFACE_TYPE, EGL_PBUFFER_BIT,
        EGL_RENDERABLE_TYPE, EGL_OPENGL_ES2_BIT,
        EGL_RED_SIZE, 8, EGL_GREEN_SIZE, 8, EGL_BLUE_SIZE, 8,
        EGL_ALPHA_SIZE, 0, EGL_NONE
    };
    const EGLint context_attrs[] = {
        EGL_CONTEXT_CLIENT_VERSION, 2, EGL_NONE
    };
    const EGLint surface_attrs[] = {
        EGL_WIDTH, 16, EGL_HEIGHT, 16, EGL_NONE
    };
    EGLint count = 0;

    memset(e, 0, sizeof(*e));
    e->display = eglGetPlatformDisplay(EGL_PLATFORM_SURFACELESS_MESA,
                                      EGL_DEFAULT_DISPLAY, NULL);
    if (e->display == EGL_NO_DISPLAY || !eglInitialize(e->display, NULL, NULL)) {
        fprintf(stderr, "egl: initialize failed 0x%x\n", eglGetError());
        return -1;
    }
    if (!eglBindAPI(EGL_OPENGL_ES_API) ||
        !eglChooseConfig(e->display, config_attrs, &e->config, 1, &count) || count < 1) {
        fprintf(stderr, "egl: no GLES2 pbuffer config\n");
        return -1;
    }
    e->context = eglCreateContext(e->display, e->config, EGL_NO_CONTEXT, context_attrs);
    e->surface = eglCreatePbufferSurface(e->display, e->config, surface_attrs);
    if (e->context == EGL_NO_CONTEXT || e->surface == EGL_NO_SURFACE ||
        !eglMakeCurrent(e->display, e->surface, e->surface, e->context)) {
        fprintf(stderr, "egl: context failed 0x%x\n", eglGetError());
        return -1;
    }
    e->create_image = (PFNEGLCREATEIMAGEKHRPROC)eglGetProcAddress("eglCreateImageKHR");
    e->destroy_image = (PFNEGLDESTROYIMAGEKHRPROC)eglGetProcAddress("eglDestroyImageKHR");
    e->image_texture =
        (PFNGLEGLIMAGETARGETTEXTURE2DOESPROC)eglGetProcAddress("glEGLImageTargetTexture2DOES");
    if (!e->create_image || !e->destroy_image || !e->image_texture) {
        fprintf(stderr, "egl: DMA-BUF entry points are missing\n");
        return -1;
    }
    printf("renderer: %s / %s\n", glGetString(GL_RENDERER), glGetString(GL_VERSION));
    return 0;
}

static EGLImageKHR image_from_fd(struct egl_state *e, int fd, int width, int height,
                                 int stride)
{
    const EGLint attrs[] = {
        EGL_WIDTH, width,
        EGL_HEIGHT, height,
        EGL_LINUX_DRM_FOURCC_EXT, DRM_FORMAT_XRGB8888,
        EGL_DMA_BUF_PLANE0_FD_EXT, fd,
        EGL_DMA_BUF_PLANE0_OFFSET_EXT, 0,
        EGL_DMA_BUF_PLANE0_PITCH_EXT, stride,
        EGL_NONE
    };

    return e->create_image(e->display, EGL_NO_CONTEXT, EGL_LINUX_DMA_BUF_EXT, NULL, attrs);
}

static uint32_t read_word(int fd, void *map, size_t offset)
{
    struct dma_buf_sync sync = { 0 };

    sync.flags = DMA_BUF_SYNC_START | DMA_BUF_SYNC_READ;
    ioctl(fd, DMA_BUF_IOCTL_SYNC, &sync);
    uint32_t value = *(volatile uint32_t *)((uint8_t *)map + offset);
    sync.flags = DMA_BUF_SYNC_END | DMA_BUF_SYNC_READ;
    ioctl(fd, DMA_BUF_IOCTL_SYNC, &sync);
    return value;
}

static int test_render_buffer(int card1, struct egl_state *e)
{
    struct drm_mode_create_dumb create = { 0 };
    struct drm_mode_map_dumb map = { 0 };
    uint32_t handle = 0, fb = 0;
    int dma_fd = -1;
    void *mapped = MAP_FAILED;
    EGLImageKHR image = EGL_NO_IMAGE_KHR;
    GLuint tex = 0, fbo = 0;
    uint32_t before, after;

    create.width = WIDTH;
    create.height = HEIGHT;
    create.bpp = BPP;
    if (ioctl(card1, DRM_IOCTL_MODE_CREATE_DUMB, &create) < 0) {
        fprintf(stderr, "card1 dumb create failed: %s\n", strerror(errno));
        return -1;
    }
    handle = create.handle;
    if (drmModeAddFB(card1, WIDTH, HEIGHT, 24, 32, create.pitch, handle, &fb) != 0) {
        fprintf(stderr, "card1 AddFB failed: %s\n", strerror(errno));
        return -1;
    }
    map.handle = handle;
    if (ioctl(card1, DRM_IOCTL_MODE_MAP_DUMB, &map) < 0) {
        fprintf(stderr, "card1 map dumb failed: %s\n", strerror(errno));
        return -1;
    }
    mapped = mmap(NULL, create.size, PROT_READ | PROT_WRITE, MAP_SHARED, card1, map.offset);
    if (mapped == MAP_FAILED) {
        fprintf(stderr, "card1 mmap failed: %s\n", strerror(errno));
        return -1;
    }
    memset(mapped, 0xaa, create.size);
    if (drmPrimeHandleToFD(card1, handle, DRM_CLOEXEC, &dma_fd) != 0) {
        fprintf(stderr, "card1 dumb export failed: %s\n", strerror(errno));
        return -1;
    }
    printf("card1 dumb: %ux%u pitch=%u handle=%u dma_fd=%d\n",
           WIDTH, HEIGHT, create.pitch, handle, dma_fd);

    image = image_from_fd(e, dma_fd, WIDTH, HEIGHT, (int)create.pitch);
    if (image == EGL_NO_IMAGE_KHR) {
        fprintf(stderr, "Lima import of card1 dumb failed: EGL 0x%x\n", eglGetError());
        return -1;
    }
    glGenTextures(1, &tex);
    glBindTexture(GL_TEXTURE_2D, tex);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    e->image_texture(GL_TEXTURE_2D, (GLeglImageOES)image);
    if (glGetError() != GL_NO_ERROR) {
        fprintf(stderr, "Lima EGLImage texture failed: GL 0x%x\n", glGetError());
        return -1;
    }
    glGenFramebuffers(1, &fbo);
    glBindFramebuffer(GL_FRAMEBUFFER, fbo);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, tex, 0);
    if (glCheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE) {
        fprintf(stderr, "Lima FBO on card1 buffer is incomplete\n");
        return -1;
    }
    before = read_word(dma_fd, mapped, (HEIGHT / 2 * create.pitch) + (WIDTH / 2) * 4);
    glViewport(0, 0, WIDTH, HEIGHT);
    glClearColor(0.0f, 1.0f, 0.0f, 1.0f);
    glClear(GL_COLOR_BUFFER_BIT);
    glFinish();
    if (glGetError() != GL_NO_ERROR) {
        fprintf(stderr, "Lima clear failed: GL 0x%x\n", glGetError());
        return -1;
    }
    after = read_word(dma_fd, mapped, (HEIGHT / 2 * create.pitch) + (WIDTH / 2) * 4);
    printf("card1 render: before=0x%08x after=0x%08x %s\n", before, after,
           after == 0x0000ff00u ? "GREEN(rendered)" : "not-rendered");
    glDeleteFramebuffers(1, &fbo);
    glDeleteTextures(1, &tex);
    e->destroy_image(e->display, image);
    close(dma_fd);
    munmap(mapped, create.size);
    drmModeRmFB(card1, fb);
    drmModeDestroyDumbBuffer(card1, handle);
    return after == 0x0000ff00u ? 0 : -1;
}

static int test_scanout_import(int card1, struct egl_state *e, const char *dump)
{
    drmModeRes *res = drmModeGetResources(card1);
    drmModeCrtc *crtc;
    drmModeFBPtr current;
    int fd = -1, ok = -1;
    EGLImageKHR image;

    if (!res || res->count_crtcs < 1) {
        fprintf(stderr, "card1: no CRTC\n");
        return -1;
    }
    crtc = drmModeGetCrtc(card1, res->crtcs[0]);
    if (!crtc || !crtc->buffer_id) {
        fprintf(stderr, "card1: no scanout buffer\n");
        return -1;
    }
    current = drmModeGetFB(card1, crtc->buffer_id);
    if (!current) {
        fprintf(stderr, "card1: cannot read scanout FB %u\n", crtc->buffer_id);
        return -1;
    }
    printf("card1 scanout: fb=%u %ux%u pitch=%u bpp=%u handle=%u\n",
           crtc->buffer_id, current->width, current->height, current->pitch,
           current->bpp, current->handle);
    if (drmPrimeHandleToFD(card1, current->handle, DRM_CLOEXEC, &fd) != 0) {
        fprintf(stderr, "card1 scanout export failed: %s\n", strerror(errno));
        return -1;
    }
    if (dump) {
        size_t bytes = (size_t)current->pitch * current->height;
        void *map = mmap(NULL, bytes, PROT_READ, MAP_SHARED, fd, 0);

        if (map == MAP_FAILED) {
            fprintf(stderr, "card1 scanout mmap failed: %s\n", strerror(errno));
        } else {
            struct dma_buf_sync sync = { 0 };
            FILE *out;

            sync.flags = DMA_BUF_SYNC_START | DMA_BUF_SYNC_READ;
            ioctl(fd, DMA_BUF_IOCTL_SYNC, &sync);
            out = fopen(dump, "wb");
            if (!out || fwrite(map, 1, bytes, out) != bytes) {
                fprintf(stderr, "cannot write %s: %s\n", dump, strerror(errno));
            } else {
                printf("scanout dumped to %s (%zu bytes)\n", dump, bytes);
            }
            if (out)
                fclose(out);
            sync.flags = DMA_BUF_SYNC_END | DMA_BUF_SYNC_READ;
            ioctl(fd, DMA_BUF_IOCTL_SYNC, &sync);
            munmap(map, bytes);
        }
    }
    image = image_from_fd(e, fd, (int)current->width, (int)current->height,
                          (int)current->pitch);
    if (image == EGL_NO_IMAGE_KHR) {
        fprintf(stderr, "Lima import of current scanout failed: EGL 0x%x\n", eglGetError());
    } else {
        printf("Lima imported the current scanout buffer\n");
        e->destroy_image(e->display, image);
        ok = 0;
    }
    close(fd);
    drmModeFreeFB(current);
    drmModeFreeCrtc(crtc);
    drmModeFreeResources(res);
    return ok;
}

int main(int argc, char **argv)
{
    int card1;
    const char *dump = argc > 1 ? argv[1] : NULL;
    uint64_t prime = 0;
    struct egl_state egl;

    setenv("MESA_LOADER_DRIVER_OVERRIDE", "lima", 0);
    card1 = open("/dev/dri/card1", O_RDWR | O_CLOEXEC);
    if (card1 < 0) {
        fprintf(stderr, "open card1: %s\n", strerror(errno));
        return 1;
    }
    if (drmGetCap(card1, DRM_CAP_PRIME, &prime) != 0) {
        fprintf(stderr, "card1 PRIME capability read failed: %s\n", strerror(errno));
        return 1;
    }
    printf("card1 DRM_CAP_PRIME=0x%llx\n", (unsigned long long)prime);
    if (!(prime & DRM_PRIME_CAP_EXPORT)) {
        fprintf(stderr, "card1 cannot export DMA-BUF\n");
        return 1;
    }
    if (egl_init(&egl) != 0)
        return 1;
    test_scanout_import(card1, &egl, dump);
    int ret = test_render_buffer(card1, &egl);
    eglMakeCurrent(egl.display, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT);
    eglDestroySurface(egl.display, egl.surface);
    eglDestroyContext(egl.display, egl.context);
    eglTerminate(egl.display);
    close(card1);
    return ret == 0 ? 0 : 1;
}
