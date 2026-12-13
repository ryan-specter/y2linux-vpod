/* fbready - exit 0 when the Iridium boot splash is gone.
 * The splash title is large white text across the middle of the panel.
 * The Classic menu and the language list leave that right-middle band empty,
 * so a small white-pixel count there means the guest is ready for keys.
 * usage: fbready [/dev/fb0]
 */
#include <fcntl.h>
#include <stdint.h>
#include <unistd.h>

#define W 480
#define H 360

int main(int argc, char **argv) {
    const char *dev = argc > 1 ? argv[1] : "/dev/fb0";
    static uint8_t fb[W * H * 4];
    int fd = open(dev, O_RDONLY);
    if (fd < 0)
        return 2;
    ssize_t n = read(fd, fb, sizeof fb);
    close(fd);
    if (n != (ssize_t)sizeof fb)
        return 2;
    int white = 0;
    for (int y = 200; y < 230; y++)
        for (int x = 250; x < 350; x++) {
            const uint8_t *p = fb + (y * W + x) * 4;
            if (p[2] > 200 && p[1] > 200 && p[0] > 200)
                white++;
        }
    return white > 200 ? 1 : 0;
}
