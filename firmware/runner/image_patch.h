/*
 * image_patch - the compatibility layer's only way to change a firmware.
 *
 * A patch is a 32-bit word in the guest image, with the value the image must
 * hold there and the value that replaces it. The set is applied to the copy of
 * the firmware in DRAM when the runner loads it, never to the file on disk, so
 * the installed image stays exactly what its installer wrote.
 *
 * A set is all-or-nothing. Every ORIGINAL is checked before the first word is
 * written: a firmware from another build (a retail revision, a modified
 * distribution, a different iPod model) leaves at least one word different, and
 * then no patch is applied at all. A half-applied set would be a firmware in a
 * state nobody tested; an unpatched firmware is one that its maker shipped.
 */
#ifndef IMAGE_PATCH_H
#define IMAGE_PATCH_H

#include <stddef.h>
#include <stdint.h>

/* A patch file is small: 256 words is far more than any feature needs and
 * keeps the whole set on the stack beside the image pointer. */
#define IMAGE_PATCH_MAX 256

/* Room for a full reason, including both words of a mismatch. */
#define IMAGE_PATCH_WHY 192

struct image_patch {
    uint32_t addr;      /* guest address of the word, a multiple of four */
    uint32_t old;       /* what the image must hold there */
    uint32_t new_;      /* what replaces it */
};

/* Read a patch file into set. Returns the number of patches, or -1 with why
 * filled when the file cannot be read or a line is not a patch. An empty file
 * (no patches at all) is 0, which is not an error. */
int image_patch_load(const char *path, struct image_patch *set, int max,
                     char *why, size_t why_size);

/* Check that every patch in set still describes image. Returns 0 when the set
 * applies, -1 with why filled at the first word that differs. Writes nothing. */
int image_patch_check(const uint32_t *image, size_t bytes,
                      const struct image_patch *set, int count,
                      char *why, size_t why_size);

/* Load and apply a patch file to image. Returns the number of patches written,
 * 0 when the file has no patches, or -1 with why filled: the file is not a
 * patch set, or it belongs to another firmware and nothing was written. */
int image_patch_apply(uint32_t *image, size_t bytes, const char *path,
                      char *why, size_t why_size);

/* Apply a patch file, or a directory of sets, to the guest image at load.
 * A null or empty path does nothing. Defined in machine.c. */
void image_patches_apply_path(uint32_t *image, size_t bytes, const char *path);

/* A directory of patch sets, one file per firmware build; each file is named
 * after the build it targets (any name, by convention *.patch). The first set
 * whose ORIGINAL words all match is applied, and its name is put in applied,
 * so the log says which build this is. No match leaves the image untouched
 * and returns 0: the firmware then boots exactly as its maker shipped it,
 * with the host features that need a patch off. A file that is not a patch
 * set is reported and skipped, not fatal: one bad file must not disable the
 * sets for other builds. Returns the number of patches written, or -1 when
 * the directory itself cannot be read. */
int image_patch_apply_dir(const char *dir, uint32_t *image, size_t bytes,
                          char *applied, size_t applied_size,
                          char *why, size_t why_size);

#endif
