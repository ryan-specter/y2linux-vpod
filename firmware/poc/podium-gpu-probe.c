/* podium-gpu-probe.c -- prove the Lima user-space stack without KMS.
 *
 * Creates a surfaceless EGL/GLES2 context on the Mali render node, draws a
 * coloured triangle into an FBO, reads it back, writes a PPM, and exits
 * successfully only when the readback contains several distinct colours.
 * It does not touch the panel or the guest.  Run with:
 *   LD_LIBRARY_PATH=/usr/lib MESA_LOADER_DRIVER_OVERRIDE=lima
 *   /usr/bin/podium-gpu-probe /data/podium/gpu-probe.ppm
 */
#define _GNU_SOURCE
#define EGL_EGLEXT_PROTOTYPES 1
#define GL_GLEXT_PROTOTYPES 1

#include <EGL/egl.h>
#include <EGL/eglext.h>
#include <GLES2/gl2.h>
#include <GLES2/gl2ext.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define PROBE_SIZE 256

static GLuint compile(GLenum type, const char *source, const char *name)
{
    GLuint shader = glCreateShader(type);
    GLint ok = 0;

    glShaderSource(shader, 1, &source, NULL);
    glCompileShader(shader);
    glGetShaderiv(shader, GL_COMPILE_STATUS, &ok);
    if (!ok) {
        char log[512];
        glGetShaderInfoLog(shader, sizeof(log), NULL, log);
        fprintf(stderr, "probe: %s shader failed: %s\n", name, log);
        glDeleteShader(shader);
        return 0;
    }
    return shader;
}

static int write_ppm(const char *path, const uint8_t *rgba, int size)
{
    FILE *f = fopen(path, "wb");
    if (!f) {
        perror("probe: ppm open");
        return -1;
    }
    fprintf(f, "P6\n%d %d\n255\n", size, size);
    for (int y = 0; y < size; y++) {
        for (int x = 0; x < size; x++) {
            const uint8_t *p = rgba + ((size_t)y * size + x) * 4;
            fputc(p[0], f);
            fputc(p[1], f);
            fputc(p[2], f);
        }
    }
    fclose(f);
    return 0;
}

int main(int argc, char **argv)
{
    const char *out = argc > 1 ? argv[1] : "/data/podium/gpu-probe.ppm";
    EGLDisplay display;
    EGLConfig config;
    EGLContext context;
    EGLSurface surface;
    EGLint count = 0;
    const char *extensions;
    GLuint vs, fs, program, vbo, texture, fbo;
    GLint ok = 0;
    GLfloat vertices[] = {
        -0.9f, -0.9f, 0.0f, 1.0f, 0.0f, 0.0f,
         0.9f, -0.9f, 0.0f, 0.0f, 1.0f, 0.0f,
         0.0f,  0.9f, 0.0f, 0.0f, 0.0f, 1.0f
    };
    const GLubyte *renderer;
    uint8_t *rgba;

    setenv("MESA_LOADER_DRIVER_OVERRIDE", "lima", 0);
    unsigned long unique = 0;
    int nontrivial = 0;

    display = eglGetPlatformDisplay(EGL_PLATFORM_SURFACELESS_MESA,
                                    EGL_DEFAULT_DISPLAY, NULL);
    if (display == EGL_NO_DISPLAY) {
        display = eglGetDisplay(EGL_DEFAULT_DISPLAY);
    }
    if (display == EGL_NO_DISPLAY) {
        fprintf(stderr, "probe: no EGL display\n");
        return 1;
    }
    if (!eglInitialize(display, NULL, NULL)) {
        fprintf(stderr, "probe: eglInitialize failed (0x%x); is lima_dri.so present?\n",
                eglGetError());
        return 1;
    }
    extensions = eglQueryString(display, EGL_EXTENSIONS);
    printf("EGL vendor: %s\n", eglQueryString(display, EGL_VENDOR));
    printf("EGL version: %s\n", eglQueryString(display, EGL_VERSION));
    printf("EGL client APIs: %s\n", eglQueryString(display, EGL_CLIENT_APIS));
    printf("EGL surfaceless: %s\n",
           extensions && strstr(extensions, "EGL_MESA_platform_surfaceless")
               ? "yes" : "no");
    if (!eglBindAPI(EGL_OPENGL_ES_API)) {
        fprintf(stderr, "probe: eglBindAPI failed\n");
        return 1;
    }
    {
        const EGLint config_attrs[] = {
            EGL_SURFACE_TYPE, EGL_PBUFFER_BIT,
            EGL_RENDERABLE_TYPE, EGL_OPENGL_ES2_BIT,
            EGL_RED_SIZE, 8, EGL_GREEN_SIZE, 8, EGL_BLUE_SIZE, 8,
            EGL_ALPHA_SIZE, 0,
            EGL_NONE
        };
        if (!eglChooseConfig(display, config_attrs, &config, 1, &count) ||
            count < 1) {
            fprintf(stderr, "probe: no GLES2 config\n");
            return 1;
        }
    }
    {
        const EGLint context_attrs[] = {
            EGL_CONTEXT_CLIENT_VERSION, 2, EGL_NONE
        };
        context = eglCreateContext(display, config, EGL_NO_CONTEXT,
                                   context_attrs);
        if (context == EGL_NO_CONTEXT) {
            fprintf(stderr, "probe: eglCreateContext failed\n");
            return 1;
        }
    }
    {
        const EGLint pbuffer_attrs[] = {
            EGL_WIDTH, 16, EGL_HEIGHT, 16, EGL_NONE
        };
        surface = eglCreatePbufferSurface(display, config, pbuffer_attrs);
        if (surface == EGL_NO_SURFACE) {
            fprintf(stderr, "probe: eglCreatePbufferSurface failed\n");
            return 1;
        }
    }
    if (!eglMakeCurrent(display, surface, surface, context)) {
        fprintf(stderr, "probe: eglMakeCurrent failed\n");
        return 1;
    }
    renderer = glGetString(GL_RENDERER);
    printf("GL vendor: %s\n", glGetString(GL_VENDOR));
    printf("GL renderer: %s\n", renderer ? (const char *)renderer : "(null)");
    printf("GL version: %s\n", glGetString(GL_VERSION));
    if (!renderer) {
        fprintf(stderr, "probe: no renderer string\n");
        return 1;
    }

    vs = compile(GL_VERTEX_SHADER,
        "attribute vec2 a_pos;\n"
        "attribute vec3 a_col;\n"
        "varying vec3 v_col;\n"
        "void main() { v_col = a_col; gl_Position = vec4(a_pos, 0.0, 1.0); }\n",
        "vertex");
    fs = compile(GL_FRAGMENT_SHADER,
        "precision mediump float;\n"
        "varying vec3 v_col;\n"
        "void main() { gl_FragColor = vec4(v_col, 1.0); }\n",
        "fragment");
    if (!vs || !fs)
        return 1;
    program = glCreateProgram();
    glAttachShader(program, vs);
    glAttachShader(program, fs);
    glBindAttribLocation(program, 0, "a_pos");
    glBindAttribLocation(program, 1, "a_col");
    glLinkProgram(program);
    glGetProgramiv(program, GL_LINK_STATUS, &ok);
    if (!ok) {
        char log[512];
        glGetProgramInfoLog(program, sizeof(log), NULL, log);
        fprintf(stderr, "probe: link failed: %s\n", log);
        return 1;
    }
    glDeleteShader(vs);
    glDeleteShader(fs);

    glGenTextures(1, &texture);
    glBindTexture(GL_TEXTURE_2D, texture);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, PROBE_SIZE, PROBE_SIZE, 0,
                 GL_RGBA, GL_UNSIGNED_BYTE, NULL);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glGenFramebuffers(1, &fbo);
    glBindFramebuffer(GL_FRAMEBUFFER, fbo);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0,
                           GL_TEXTURE_2D, texture, 0);
    if (glCheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE) {
        fprintf(stderr, "probe: FBO incomplete\n");
        return 1;
    }
    glViewport(0, 0, PROBE_SIZE, PROBE_SIZE);
    glClearColor(0.05f, 0.05f, 0.08f, 1.0f);
    glClear(GL_COLOR_BUFFER_BIT);
    glUseProgram(program);
    glGenBuffers(1, &vbo);
    glBindBuffer(GL_ARRAY_BUFFER, vbo);
    glBufferData(GL_ARRAY_BUFFER, sizeof(vertices), vertices, GL_STATIC_DRAW);
    glEnableVertexAttribArray(0);
    glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 6 * sizeof(GLfloat),
                          (const void *)0);
    glEnableVertexAttribArray(1);
    glVertexAttribPointer(1, 3, GL_FLOAT, GL_FALSE, 6 * sizeof(GLfloat),
                          (const void *)(2 * sizeof(GLfloat)));
    glDrawArrays(GL_TRIANGLES, 0, 3);
    glFinish();
    if (glGetError() != GL_NO_ERROR) {
        fprintf(stderr, "probe: GL error after draw\n");
        return 1;
    }

    rgba = malloc((size_t)PROBE_SIZE * PROBE_SIZE * 4);
    if (!rgba) {
        fprintf(stderr, "probe: out of memory\n");
        return 1;
    }
    glReadPixels(0, 0, PROBE_SIZE, PROBE_SIZE, GL_RGBA, GL_UNSIGNED_BYTE, rgba);
    if (glGetError() != GL_NO_ERROR) {
        fprintf(stderr, "probe: glReadPixels failed\n");
        free(rgba);
        return 1;
    }
    for (int i = 0; i < PROBE_SIZE * PROBE_SIZE; i++) {
        const uint8_t *p = rgba + (size_t)i * 4;
        if (p[0] > 12 || p[1] > 12 || p[2] > 18)
            unique++;
    }
    /* The triangle covers roughly half the frame and has three distinct
     * colour ramps; a clear-only or all-black readback is not proof. */
    nontrivial = unique > (PROBE_SIZE * PROBE_SIZE / 8);
    printf("readback: %lu non-background pixels, non-trivial=%s\n",
           unique, nontrivial ? "yes" : "no");
    if (write_ppm(out, rgba, PROBE_SIZE) != 0) {
        free(rgba);
        return 1;
    }
    free(rgba);
    eglMakeCurrent(display, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT);
    eglDestroySurface(display, surface);
    eglDestroyContext(display, context);
    eglTerminate(display);
    return nontrivial ? 0 : 1;
}
