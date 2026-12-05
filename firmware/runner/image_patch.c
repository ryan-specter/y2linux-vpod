/*
 * image_patch - read a patch set, verify it against the image, apply it.
 *
 * File format, one patch per line:
 *
 *     ADDRESS  ORIGINAL  REPLACEMENT   # why
 *
 * all three hexadecimal 32-bit values; ADDRESS is the guest address of a word
 * in the image (the image is linked at 0). Blank lines, lines whose first
 * non-space character is '#', and anything after the third value are ignored.
 */
#define _GNU_SOURCE
#include "image_patch.h"

#include <dirent.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

/* Put a short reason in the caller's buffer, if it has room for one. */
static void explain(char *why, size_t why_size, const char *fmt, ...)
{
    va_list ap;

    if (!why || why_size == 0)
        return;
    va_start(ap, fmt);
    vsnprintf(why, why_size, fmt, ap);
    va_end(ap);
}

int image_patch_load(const char *path, struct image_patch *set, int max,
                     char *why, size_t why_size)
{
    char line[256];
    int count = 0, lineno = 0;
    FILE *f;

    if (!path || !*path) {
        explain(why, why_size, "no patch file");
        return -1;
    }
    if (!(f = fopen(path, "r"))) {
        explain(why, why_size, "cannot open %s", path);
        return -1;
    }
    while (fgets(line, sizeof line, f)) {
        unsigned long a, o, w;
        char *s;

        lineno++;
        s = line + strspn(line, " \t");
        if (*s == '#' || *s == '\n' || *s == '\0')
            continue;
        if (sscanf(s, "%lx %lx %lx", &a, &o, &w) != 3) {
            explain(why, why_size, "%s:%d is not a patch", path, lineno);
            fclose(f);
            return -1;
        }
        if ((a & 3) || a > 0xfffffffful || o > 0xfffffffful || w > 0xfffffffful) {
            explain(why, why_size, "%s:%d is not an aligned 32-bit patch", path, lineno);
            fclose(f);
            return -1;
        }
        if (count == max) {
            explain(why, why_size, "%s has more than %d patches", path, max);
            fclose(f);
            return -1;
        }
        set[count].addr = (uint32_t)a;
        set[count].old = (uint32_t)o;
        set[count].new_ = (uint32_t)w;
        count++;
    }
    fclose(f);
    return count;
}

int image_patch_check(const uint32_t *image, size_t bytes,
                      const struct image_patch *set, int count,
                      char *why, size_t why_size)
{
    for (int i = 0; i < count; i++) {
        /* A patch outside the loaded image is the same refusal as a word that
         * differs: this set was not made for this firmware. */
        if (set[i].addr > bytes || bytes - set[i].addr < 4) {
            explain(why, why_size, "%08x is past the end of the image (%zu bytes)",
                    set[i].addr, bytes);
            return -1;
        }
        if (image[set[i].addr / 4] != set[i].old) {
            explain(why, why_size, "%08x holds %08x, expected %08x",
                    set[i].addr, image[set[i].addr / 4], set[i].old);
            return -1;
        }
    }
    return 0;
}

int image_patch_apply(uint32_t *image, size_t bytes, const char *path,
                      char *why, size_t why_size)
{
    struct image_patch set[IMAGE_PATCH_MAX];
    int count, i;

    count = image_patch_load(path, set, IMAGE_PATCH_MAX, why, why_size);
    if (count < 0)
        return -1;
    if (image_patch_check(image, bytes, set, count, why, why_size) != 0)
        return -1;
    for (i = 0; i < count; i++)
        image[set[i].addr / 4] = set[i].new_;
    return count;
}

/* Enough names for a directory of build sets, which is a handful per model. */
#define PATCH_DIR_MAX 64

static int name_cmp(const void *a, const void *b)
{
    return strcmp(*(const char *const *)a, *(const char *const *)b);
}

int image_patch_apply_dir(const char *dir, uint32_t *image, size_t bytes,
                          char *applied, size_t applied_size,
                          char *why, size_t why_size)
{
    char names[PATCH_DIR_MAX][256];
    const char *order[PATCH_DIR_MAX];
    char first[512] = {0};
    int n = 0, tried = 0, first_set = 0;
    DIR *d;
    struct dirent *e;

    if (applied && applied_size)
        applied[0] = '\0';
    if (!(d = opendir(dir))) {
        explain(why, why_size, "cannot read %s", dir);
        return -1;
    }
    while ((e = readdir(d)) != NULL) {
        char path[512];
        struct stat st;

        if (e->d_name[0] == '.' || n == PATCH_DIR_MAX)
            continue;
        snprintf(path, sizeof path, "%s/%s", dir, e->d_name);
        if (stat(path, &st) != 0 || !S_ISREG(st.st_mode))
            continue;
        snprintf(names[n], sizeof names[n], "%s", e->d_name);
        order[n] = names[n];
        n++;
    }
    closedir(d);
    qsort(order, (size_t)n, sizeof order[0], name_cmp);

    for (int i = 0; i < n; i++) {
        char path[512], local[IMAGE_PATCH_WHY];
        int count;

        snprintf(path, sizeof path, "%s/%s", dir, order[i]);
        local[0] = '\0';
        count = image_patch_apply(image, bytes, path, local, sizeof local);
        if (count < 0) {
            /* Keep the first refusal: it is the set closest to the top of the
             * directory, and it is what the log shows when none matches. */
            if (!first_set) {
                snprintf(first, sizeof first, "%s: %s", order[i], local);
                first_set = 1;
            }
            continue;
        }
        tried++;
        if (applied && applied_size)
            snprintf(applied, applied_size, "%s", order[i]);
        if (count > 0)
            return count;
        /* A set with no patches matches trivially; keep looking for one that
         * actually describes this build, and report zero if none does. */
    }
    if (!tried) {
        if (first_set)
            explain(why, why_size, "no set in %s matches this firmware (%s)", dir, first);
        else
            explain(why, why_size, "no set in %s matches this firmware", dir);
    }
    return 0;
}

