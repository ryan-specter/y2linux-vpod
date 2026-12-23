/* SPDX-License-Identifier: GPL-3.0-only */

#include "library.h"
#include "osos-2.0.5.h"
#include "radio.h"
#include "rv_api.h"

/* Where Folder Sync looks for songs, in the form Apple's path functions take
 * and in the form Folder Sync itself hands to Directory_CreateWithParents. */
#define FOLDER "Music\\YTMusic\\"
#define FOLDER_PATH "/Music/YTMusic"

enum {
    DATA_FORK = 0x64617461, /* 'data' */
    WRITE = 2,
    CALL_IN_ENTER_DISK_MODE = 0x28, /* of App_PrepareDiskMode */
    APP_PLAYER = 0x430,  /* the one object App_PrepareDiskMode asks something of */
    APP_BYTES = 0x4d8,   /* App_PrepareDiskMode writes no further than this */
};

/* A path of Apple's legacy file functions; volume 0 is the iPod's drive. */
struct path {
    uint16_t volume;
    char name[258];
};

static struct path song;
static void *file;

int library_ready(void)
{
    return App && RV_FIELD(App, App_disk_mode_state, uint8_t) == DiskModeState_Idle &&
           RV_FIELD(StorageArbiter, StorageArbiter_owner, void *) == DiskClient;
}

int library_begin(const char *name)
{
    library_end(0);
    song.volume = 0;
    radio_copy(song.name, sizeof song.name, FOLDER);
    radio_add(song.name, sizeof song.name, name);
    Directory_CreateWithParents(FOLDER_PATH, 0);
    File_DeleteLegacyPath(&song); /* a shorter song would keep the older one's end */
    if (File_OpenLegacyPath(&song, DATA_FORK, WRITE, &file) || !file) {
        file = NULL;
        return 0;
    }
    return 1;
}

int library_write(const void *data, uint32_t bytes)
{
    uint32_t written = 0;

    return file && !File_WriteLegacyHandle(file, data, bytes, 1, &written) && written == bytes;
}

void library_end(int whole)
{
    if (!file)
        return;
    int failed = File_CloseLegacyHandle(file);
    file = NULL;
    if (!whole || failed)
        File_DeleteLegacyPath(&song);
    FileVolume_Flush(0);
}

/* Folder Sync adds songs in the library load after a computer was ejected. It
 * learns of that through a hook on the call App_EnterDiskMode makes to
 * App_PrepareDiskMode, and it has nothing another extension could call. So
 * this makes the same call through that hook, then asks RepriseOS for the
 * library load that follows.
 *
 * App_PrepareDiskMode also hands the drive to the computer: it closes the
 * fonts and unmounts the volumes, for the System object it finds in the App.
 * The stand-in App has none, so that part is left out; the rest of the
 * function only stops what is playing, which the load does again. */
int library_add_songs(rv_extension_handle self)
{
    const int32_t *call = (const int32_t *)(ADDR_App_EnterDiskMode + CALL_IN_ENTER_DISK_MODE);
    uint32_t hook = (uint32_t)(uintptr_t)call + 8 + (uint32_t)((*call << 8) >> 6);
    static uint32_t stand_in[APP_BYTES / 4];

    if (hook == ADDR_App_PrepareDiskMode || !library_ready())
        return 0;
    stand_in[APP_PLAYER / 4] = RV_FIELD(App, APP_PLAYER, uint32_t);
    ((void (*)(void *))(uintptr_t)hook)(stand_in);
    return rv_media_library_reload(self) == RV_OK;
}
