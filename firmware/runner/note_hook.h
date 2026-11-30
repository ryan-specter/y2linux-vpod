/* Linux menus inside the guest's Notes reader (note_hook.c). */
#ifndef NOTE_HOOK_H
#define NOTE_HOOK_H
#include <stdint.h>

/* The actions of the hooked notes. A device is NOTE_DEVICE + 1..NOTE_DEVICES. */
enum { NOTE_MENU = 1, NOTE_SEARCH, NOTE_ON, NOTE_OFF, NOTE_HERE, NOTE_WIRELESS, NOTE_DEVICE = 0x10 };
#define NOTE_DEVICES 8

/* Find the hooked notes on the disk; hit gets the action when the guest
 * reads one. Safe on any disk: no FAT32 volume means no hook. */
void note_hook_init(void (*hit)(int action));

/* The guest read n sectors from lba into buf: give hooked notes Linux's
 * text, and report their actions. */
void note_hook_read(uint64_t lba, uint32_t n, uint8_t *buf);

/* Fire a pending action whose isolation window has passed (call often). */
void note_hook_poll(void);

#endif
