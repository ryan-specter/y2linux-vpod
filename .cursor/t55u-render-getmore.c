#define main conduit_main
#include "podium-conduit.c"
#undef main

static void dump(struct panel *p, const char *path)
{
    FILE *f = fopen(path, "wb");
    if (!f) { perror(path); exit(1); }
    fprintf(f, "P6 480 360 255\n");
    const uint32_t *px = (const uint32_t *)p->mem;
    for (int i = 0; i < 480 * 360; i++) {
        uint32_t v = px[i];
        fputc((int)(v >> 16 & 0xff), f);
        fputc((int)(v >> 8 & 0xff), f);
        fputc((int)(v & 0xff), f);
    }
    fclose(f);
}

int main(int argc, char **argv)
{
    const char *out = argc > 1 ? argv[1] : "/tmp/t55u-getmore.ppm";
    experience_load();
    struct panel p;
    memset(&p, 0, sizeof p);
    p.fd = -1;
    p.width = 480; p.height = 360; p.bpp = 32; p.stride = 480 * 4;
    p.size = (size_t)p.stride * 360;
    p.mem = calloc(1, p.size);
    if (!p.mem || ui_open(&p) < 0)
        return 1;
    struct menu m;
    memset(&m, 0, sizeof m);
    menu_build(&m, SCREEN_TOOLS);
    menu_render(&p, &m, 2, -1, 0);  /* Click-wheel Games is typically row 2 */
    dump(&p, out);
    fprintf(stderr, "rows=%d sel_label=%s\n", m.n, m.n > 2 ? m.rows[2].label : "");
    return 0;
}
