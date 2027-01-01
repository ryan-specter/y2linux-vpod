/* SPDX-License-Identifier: GPL-3.0-only */

/* vPod Play's USB debug default. A Play build boots the guest silently and
 * drives it from the host, so RepriseOS's own USB Debug switch has to be on
 * without anyone opening Settings > USB Debug. The USB Debug extension keeps
 * that switch (key 3, "Debugging") and its partner (key 2, "Disk Mode") in its
 * data folder: /Reprise/Data/Extensions/usb-debug/.settings/0003 and .../0002,
 * each a two-byte header (type, length) and a little-endian int32 value.
 *
 * The Play host writes those two records before every boot (seedUsbDebug in
 * VpodMac). This module is the in-guest guard: a six-second timer after load
 * (a card write at module entry stalls the firmware's own boot, measured)
 * puts Debugging back on and Disk Mode off on every boot, and when
 * Settings > Reset Settings empties the stores the reset hook writes them
 * again, so a Play build never comes back with the host locked out of the
 * running guest. The boot write is verified live on RepriseOS 0.5.5: with the
 * usb-debug store deleted, one boot restores .../0003 = 01 04 01 00 00 00 and
 * .../0002 = 01 04 00 00 00 00 and the guest still presents its main menu.
 * On any build that does not stage this module nothing happens: the gate is
 * the installed extension, never a firmware or build name. */

#include "rv_api.h"
#include "rv_libc.h"
#include "rv_sites.h"
#include "rv_ui.h"
#include "osos-2.0.5.h"
#include <stddef.h>

enum {
    DATA_FORK = 0x64617461, /* 'data' */
    READ = 1,
    WRITE = 2,   /* leaves what an existing file has */
    TO_CARD = 1, /* a write that waits until the card has the bytes */
};

#define SETTINGS_FOLDER "/Reprise/Data/Extensions/usb-debug/.settings"
#define DEBUG_FILE SETTINGS_FOLDER "/0003"     /* USB Debug: Debugging */
#define DISK_MODE_FILE SETTINGS_FOLDER "/0002" /* USB Debug: Disk Mode */

/* Apple's legacy file path: volume 0 is the iPod's own drive and folders are
 * separated by backslashes. */
struct path {
    uint16_t volume;
    char name[258];
};

static rv_extension_handle self;

static void set_path(struct path *out, const char *text)
{
    uint32_t at = 0;

    if (*text == '/')
        text++;
    for (; *text && at + 1 < sizeof out->name; text++)
        out->name[at++] = *text == '/' ? '\\' : *text;
    out->name[at] = 0;
    out->volume = 0;
}

/* Write the bool record: replacing the file (a shorter one leaves the old end
 * behind) and making the folder above it. 1 when the bytes reached the card. */
static int write_bool(const char *text, int value)
{
    struct path at;
    void *file = NULL;
    char folder[sizeof at.name];
    uint32_t written = 0;
    uint8_t record[6];

    memcpy(folder, text, strlen(text) + 1);
    char *slash = folder + strlen(folder);
    while (slash > folder && *slash != '/')
        slash--;
    if (slash > folder) {
        *slash = 0;
        Directory_CreateWithParents(folder, 0);
    }
    record[0] = RV_SETTING_TYPE_BOOL;
    record[1] = 4;
    record[2] = (uint8_t)(value != 0);
    record[3] = record[4] = record[5] = 0;
    set_path(&at, text);
    File_DeleteLegacyPath(&at);
    if (File_OpenLegacyPath(&at, DATA_FORK, WRITE, &file) || !file)
        return 0;
    File_WriteLegacyHandle(file, record, sizeof record, TO_CARD, &written);
    File_CloseLegacyHandle(file);
    return written == sizeof record;
}

/* The host reads how the last reset left the switch: "set" when this module
 * wrote it, "failed" when the card refused the write. */
static void report(const char *text)
{
    struct rv_file *file;
    rv_file_delete(self, "status");
    if (rv_file_open(self, "status", RV_FILE_WRITE, &file) == RV_OK) {
        rv_file_write(self, file, text, (uint32_t)strlen(text));
        rv_file_close(self, file);
    }
}

static void write_back(const char *when);

/* Settings > Reset Settings emptied the stores: put USB Debug back on. */
static uint32_t on_reset_all_settings(const void *next)
{
    uint32_t result = rv_hook_next(next, 0, 0, 0, 0, 0, 0);
    write_back("reset");
    return result;
}

static void boot_tick(void *arg)
{
    (void)arg;
    write_back("boot");
}

/* Writes both records and reports how the card took them. A card write at
 * module entry stalls the firmware's own boot, so the boot write waits for a
 * timer instead. */
static void write_back(const char *when)
{
    if (write_bool(DEBUG_FILE, 1) && write_bool(DISK_MODE_FILE, 0))
        report(when);
    else
        report("failed");
}

static const struct rv_hook hooks[] = {
    RV_HOOK_FILTER(RV_SITE_SettingsModel_ResetAllSettings_call, on_reset_all_settings),
};

static const struct rv_descriptor extension = {
    .size = sizeof extension,
    RV_HOOKS(hooks),
};

const struct rv_descriptor *rv_module_entry(rv_extension_handle handle)
{
    self = handle;
    rv_timer_start(self, 6000, 0, boot_tick, NULL);
    return &extension;
}
