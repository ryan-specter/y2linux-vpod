/*
 * Host test for the compatibility layer's patch sets (image_patch.c).
 *
 * What it proves: a patch set is applied only when every one of its ORIGINAL
 * words is in the image, and otherwise the image is left byte-identical. That
 * is the promise a modified firmware relies on - a retail revision, a
 * re-signed distribution or a different model boots unpatched instead of
 * half-patched.
 */
#define _GNU_SOURCE
#include "image_patch.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

static int failures;

static void check(int cond, const char *what)
{
    if (!cond) {
        fprintf(stderr, "FAIL: %s\n", what);
        failures++;
    }
}

/* Write a patch file beside the test and return its path. */
static const char *write_file(const char *name, const char *text)
{
    static char path[256];
    FILE *f;

    snprintf(path, sizeof path, "%s", name);
    f = fopen(path, "w");
    if (!f) {
        perror(path);
        exit(2);
    }
    fputs(text, f);
    fclose(f);
    return path;
}

/* Write a patch file inside a directory the test made. */
static void write_in(const char *dir, const char *name, const char *text)
{
    char path[512];
    FILE *f;

    snprintf(path, sizeof path, "%s/%s", dir, name);
    f = fopen(path, "w");
    if (!f) {
        perror(path);
        exit(2);
    }
    fputs(text, f);
    fclose(f);
}

/* An image of 16 words with a recognisable pattern, and the same content in a
 * second copy so a refused patch can be compared byte for byte. */
static void make_image(uint32_t *img)
{
    for (int i = 0; i < 16; i++)
        img[i] = 0x11110000u + (uint32_t)i;
}

int main(void)
{
    uint32_t img[16], before[16];
    char why[IMAGE_PATCH_WHY];
    const char *p;
    int n;

    make_image(img);
    memcpy(before, img, sizeof img);

    /* One patch that matches: the word changes, the others do not. */
    p = write_file("test-patches-ok.txt", "# a comment\n\n0004 11110001 600dbeef\n");
    n = image_patch_apply(img, sizeof img, p, why, sizeof why);
    check(n == 1, "one matching patch is applied");
    check(img[1] == 0x600dbeefu, "the patched word holds the replacement");
    check(img[0] == before[0] && img[2] == before[2], "other words are untouched");

    /* A set whose second patch does not match: nothing may be written. */
    make_image(img);
    p = write_file("test-patches-mismatch.txt",
                   "0004 11110001 600dbeef\n0008 00000000 600dbeef\n");
    n = image_patch_apply(img, sizeof img, p, why, sizeof why);
    check(n == -1, "a set with one wrong ORIGINAL is refused");
    check(memcmp(img, before, sizeof img) == 0, "a refused set changes no byte");
    check(strstr(why, "expected") != NULL, "the reason names the expected word");

    /* Another build's firmware: the first word is already different. */
    make_image(img);
    p = write_file("test-patches-other.txt", "0004 22220001 600dbeef\n");
    n = image_patch_apply(img, sizeof img, p, why, sizeof why);
    check(n == -1 && memcmp(img, before, sizeof img) == 0,
          "a patch for another build is refused without writing");

    /* A word past the end of the image, and an unaligned address. */
    make_image(img);
    p = write_file("test-patches-past.txt", "0040 11110010 600dbeef\n");
    check(image_patch_apply(img, sizeof img, p, why, sizeof why) == -1 &&
          memcmp(img, before, sizeof img) == 0, "a patch past the image is refused");
    p = write_file("test-patches-misaligned.txt", "0006 11110001 600dbeef\n");
    check(image_patch_apply(img, sizeof img, p, why, sizeof why) == -1 &&
          memcmp(img, before, sizeof img) == 0, "an unaligned address is refused");

    /* A malformed line, and a file with no patches at all. */
    p = write_file("test-patches-bad.txt", "0004 11110001\n");
    check(image_patch_apply(img, sizeof img, p, why, sizeof why) == -1 &&
          memcmp(img, before, sizeof img) == 0, "a short line is refused");
    p = write_file("test-patches-comments.txt", "# only comments\n\n");
    check(image_patch_apply(img, sizeof img, p, why, sizeof why) == 0 &&
          memcmp(img, before, sizeof img) == 0, "a file with no patches applies nothing");

    /* A file that does not exist is an error, not an empty set. */
    check(image_patch_apply(img, sizeof img, "test-patches-does-not-exist", why, sizeof why) == -1,
          "a missing patch file is refused");

    /* A trailing comment after the three values is allowed, as the format says. */
    make_image(img);
    p = write_file("test-patches-tail.txt", "000c 11110003 600dbeef  # why it is here\n");
    check(image_patch_apply(img, sizeof img, p, why, sizeof why) == 1 &&
          img[3] == 0x600dbeefu, "a trailing comment is ignored");

    /* Two patches that both match are both written. */
    make_image(img);
    p = write_file("test-patches-two.txt", "0000 11110000 aaaaaaaa\n0004 11110001 bbbbbbbb\n");
    check(image_patch_apply(img, sizeof img, p, why, sizeof why) == 2 &&
          img[0] == 0xaaaaaaaau && img[1] == 0xbbbbbbbbu, "two matching patches are both written");

    /* The limit is reported, not silently truncated. */
    {
        FILE *f = fopen("test-patches-many.txt", "w");
        if (!f) { perror("test-patches-many.txt"); return 2; }
        for (int i = 0; i < IMAGE_PATCH_MAX + 1; i++)
            fprintf(f, "%08x %08x 00000000\n", 0, 0);
        fclose(f);
        check(image_patch_apply(img, sizeof img, "test-patches-many.txt", why, sizeof why) == -1,
              "more patches than the limit is refused");
    }

    /* A directory of sets: one per build, the matching one applied. The set
     * for another build sorts first, so the choice is the match, not order. */
    mkdir("test-patches-dir", 0700);
    write_in("test-patches-dir", "10-other-build.patch", "0004 22220001 600dbeef\n");
    write_in("test-patches-dir", "20-this-build.patch", "0004 11110001 600dbeef\n");
    make_image(img);
    {
        char applied[256];
        n = image_patch_apply_dir("test-patches-dir", img, sizeof img, applied, sizeof applied,
                                  why, sizeof why);
        check(n == 1 && img[1] == 0x600dbeefu, "a directory applies the one set that matches");
        check(strcmp(applied, "20-this-build.patch") == 0, "the applied set is named");
    }

    /* A directory with no set for this build: nothing is written, and the
     * image is still the firmware its maker shipped. */
    mkdir("test-patches-none", 0700);
    write_in("test-patches-none", "a.patch", "0004 22220001 600dbeef\n");
    write_in("test-patches-none", "b.patch", "0008 33330002 600dbeef\n");
    make_image(img);
    {
        char applied[256];
        n = image_patch_apply_dir("test-patches-none", img, sizeof img, applied, sizeof applied,
                                  why, sizeof why);
        check(n == 0 && memcmp(img, before, sizeof img) == 0,
              "a directory with no matching set changes nothing");
        check(strstr(why, "no set") != NULL, "the reason says no set matched");
    }

    /* One unreadable set must not disable the set for this build. */
    mkdir("test-patches-mixed", 0700);
    write_in("test-patches-mixed", "00-broken.patch", "not a patch at all\n");
    write_in("test-patches-mixed", "10-this-build.patch", "0004 11110001 600dbeef\n");
    make_image(img);
    n = image_patch_apply_dir("test-patches-mixed", img, sizeof img, NULL, 0, why, sizeof why);
    check(n == 1 && img[1] == 0x600dbeefu, "a broken file does not stop the matching set");

    /* A set loaded on its own reports its count. */
    {
        struct image_patch set[8];
        p = write_file("test-patches-load.txt", "0010 11110004 600dbeef\n");
        check(image_patch_load(p, set, 8, why, sizeof why) == 1 &&
              set[0].addr == 0x10 && set[0].old == 0x11110004u && set[0].new_ == 0x600dbeefu,
              "loading reports the patch's three values");
    }

    unlink("test-patches-ok.txt");
    unlink("test-patches-mismatch.txt");
    unlink("test-patches-other.txt");
    unlink("test-patches-past.txt");
    unlink("test-patches-misaligned.txt");
    unlink("test-patches-bad.txt");
    unlink("test-patches-comments.txt");
    unlink("test-patches-tail.txt");
    unlink("test-patches-two.txt");
    unlink("test-patches-many.txt");
    unlink("test-patches-load.txt");
    unlink("test-patches-dir/10-other-build.patch");
    unlink("test-patches-dir/20-this-build.patch");
    rmdir("test-patches-dir");
    unlink("test-patches-none/a.patch");
    unlink("test-patches-none/b.patch");
    rmdir("test-patches-none");
    unlink("test-patches-mixed/00-broken.patch");
    unlink("test-patches-mixed/10-this-build.patch");
    rmdir("test-patches-mixed");

    if (failures) {
        fprintf(stderr, "%d check(s) failed\n", failures);
        return 1;
    }
    puts("PASS: patch sets are all-or-nothing and never touch another build");
    return 0;
}
