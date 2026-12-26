/* SPDX-License-Identifier: GPL-3.0-only */

#include "library.h"
#include "osos-2.0.5.h"
#include "radio.h"
#include "rv_api.h"
#include "rv_libc.h"

enum {
    DATA_FORK = 0x64617461, /* 'data' */
    READ = 1,
    WRITE = 2,              /* leaves what an existing file has */
    TO_CARD = 1,            /* a write that waits until the card has the bytes */
    NO_FILE = -43,
    NO_FOLDER = -120,
};

/* What the iPod's FAT code has written down about drive NUMBER while it is
 * mounted, or NULL; 0 is the iPod's own drive. */
#define FatDrive_Get ((uint8_t *(*)(int number))0x082d7128)
#define FatDrive_offset_mask 0x68     /* file position & this = position in its cluster */
#define FatDrive_cluster_blocks 0x1cc /* uint16_t: blocks of 512 bytes in a cluster */

/* A path of Apple's legacy file functions; volume 0 is the iPod's drive. */
struct path {
    uint16_t volume;
    char name[258];
};

/* The file that library_begin() opened, and the bytes written to it. */
static struct path file_path;
static void *file;
static uint32_t file_size;

/* `path`, up to the end of its line, as Apple's file functions take it: no
 * slash before it, and "\" between folders. */
static void set_path(struct path *out, const char *path)
{
    uint32_t at = 0;

    if (*path == '/')
        path++;
    for (; *path && *path != '\r' && *path != '\n' && at + 1 < sizeof out->name; path++)
        out->name[at++] = *path == '/' ? '\\' : *path;
    out->name[at] = 0;
    out->volume = 0;
}

int library_ready(void)
{
    return App && RV_FIELD(App, App_disk_mode_state, uint8_t) == DiskModeState_Idle &&
           RV_FIELD(StorageArbiter, StorageArbiter_owner, void *) == DiskClient;
}

/* The iPod works out the bytes of a cluster in 16 bits (0x082d7434). For the
 * 64 KB clusters of a large card that gives 0, and a mask of all ones: every
 * write that begins inside a cluster then goes to a new one, so the file has a
 * hole there and its rest in the wrong place, and no call says so. With the right
 * mask all is well, until the drive is mounted again. Larger clusters are beyond
 * help: the iPod finds the block inside a cluster with 16 bits, too. */
static int mend_drive(void)
{
    uint8_t *drive = FatDrive_Get(0);
    uint32_t bytes;

    if (!drive || RV_FIELD(drive, FatDrive_offset_mask, uint32_t) != UINT32_MAX)
        return 1;
    bytes = RV_FIELD(drive, FatDrive_cluster_blocks, uint16_t) * 512u;
    if (bytes != 0x10000)
        return 0;
    RV_FIELD(drive, FatDrive_offset_mask, uint32_t) = bytes - 1;
    return 1;
}

/* Create the file `name` and its folders anew and open it for writing, with its
 * path in `path`; NULL when the drive does not take it. */
static void *create(struct path *path, const char *name)
{
    char folder[258];
    void *made = NULL;

    if (!mend_drive())
        return NULL;
    set_path(path, name);
    rv_copy_utf8(folder, sizeof folder, name);
    for (uint32_t at = radio_strlen(folder); at-- && folder[at] != '/';)
        folder[at] = 0;
    folder[radio_strlen(folder) - 1] = 0;
    Directory_CreateWithParents(folder, 0);
    File_DeleteLegacyPath(path); /* a shorter file would keep the older one's end */
    return File_OpenLegacyPath(path, DATA_FORK, WRITE, &made) ? NULL : made;
}

int library_begin(const char *path)
{
    library_end(0);
    file_size = 0;
    file = create(&file_path, path);
    return file != NULL;
}

int library_write(const void *data, uint32_t bytes)
{
    uint32_t written = 0;

    if (!file || File_WriteLegacyHandle(file, data, bytes, TO_CARD, &written) || written != bytes)
        return 0;
    file_size += bytes;
    return 1;
}

/* Open the file at `path` for reading, with its size; NULL when it is not there. */
static void *look(struct path *path, uint32_t *bytes)
{
    void *there = NULL;

    if (File_OpenLegacyPath(path, DATA_FORK, READ, &there) || !there)
        return NULL;
    if (File_GetLegacyHandleSize(there, bytes))
        *bytes = 0;
    return there;
}

int library_end(int whole)
{
    uint32_t bytes = 0;
    void *there;

    if (!file)
        return 0;
    File_CloseLegacyHandle(file); /* says that it worked, always; so look */
    file = NULL;
    there = whole ? look(&file_path, &bytes) : NULL;
    if (there)
        File_CloseLegacyHandle(there);
    whole = there && bytes == file_size;
    if (!whole)
        File_DeleteLegacyPath(&file_path);
    return whole;
}

int library_has(const char *path)
{
    struct path at;
    uint32_t bytes = 0;
    void *there;

    set_path(&at, path);
    there = look(&at, &bytes);
    if (there)
        File_CloseLegacyHandle(there);
    return bytes != 0;
}

int library_replace(const char *from, const char *to)
{
    uint32_t text[2][NativeString_bytes / 4], path[2][NativePath_bytes / 4];
    struct path old;
    const char *to_name = to;

    /* File_RenameNativePaths takes the new name without its folder, and refuses
     * while a file of that name is there. */
    set_path(&old, to);
    File_DeleteLegacyPath(&old);
    for (const char *at = to; *at; at++)
        if (*at == '/')
            to_name = at + 1;
    for (int i = 0; i < 2; i++) {
        NativeString_InitUtf8((struct NativeString *)text[i], i ? to_name : from);
        NativePath_InitFromString((struct NativePath *)path[i], (struct NativeString *)text[i]);
    }
    File_RenameNativePaths((struct NativePath *)path[0], (struct NativePath *)path[1], 0);
    for (int i = 0; i < 2; i++) {
        NativePath_Destroy((struct NativePath *)path[i]);
        NativeString_Destroy((struct NativeString *)text[i]);
    }
    return library_has(to);
}

/* The path of the playlist file NAME. */
static void list_path(char *out, uint32_t capacity, const char *name)
{
    rv_format(out, capacity, "/Playlists/%s.m3u8", name);
}

char *library_read_list(rv_extension_handle self, const char *name)
{
    char path[258];
    struct path at;
    void *list = NULL;
    uint32_t bytes = 0, got = 0;
    char *text;

    list_path(path, sizeof path, name);
    set_path(&at, path);
    int no = File_OpenLegacyPath(&at, DATA_FORK, READ, &list);
    if (no == NO_FILE || no == NO_FOLDER)
        return rv_alloc(self, 1);
    if (no || !list)
        return NULL;
    text = File_GetLegacyHandleSize(list, &bytes) ? NULL : rv_alloc(self, bytes + 1);
    if (text && bytes && (File_ReadLegacyHandle(list, text, bytes, 0, &got) || got != bytes)) {
        rv_free(self, text);
        text = NULL;
    }
    File_CloseLegacyHandle(list);
    return text;
}

int library_write_list(const char *name, const char *text)
{
    char path[258];
    struct path at;
    uint32_t bytes = radio_strlen(text), written = 0;
    void *list;

    list_path(path, sizeof path, name);
    if (!bytes) {
        set_path(&at, path);
        File_DeleteLegacyPath(&at);
        return 1;
    }
    list = create(&at, path);
    if (!list)
        return 0;
    int no = File_WriteLegacyHandle(list, text, bytes, TO_CARD, &written);
    File_CloseLegacyHandle(list);
    return !no && written == bytes;
}
