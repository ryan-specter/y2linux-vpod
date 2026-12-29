/* SPDX-License-Identifier: GPL-3.0-only */
/* Voice Memos: exposes the stock iPod Classic Voice Memos screen and its
 * recording rows without consuming any raw hook slots.
 *
 * The stock firmware hides the Voice Memos menu row and its recording rows
 * until an external voice-recorder accessory closes the dock detect contact
 * and sets the runtime mic-present flag (0x0824ff5e). On the Y2, the runner's
 * capture path always provides clean audio (real mic PCM when available, or
 * silence before the kernel mic driver is flashed) so enabling the stock rows
 * lets Voice Memos open and record safely without crashing.
 */

#include "rv_api.h"
#include <stdint.h>

/* Classic 2.0.5 runtime addresses:
 *   0x0824ff5e  uint8_t mic/recorder accessory-present flag
 *   0x08194ff0  void SettingsModel_SetItemVisible(uint32_t item_id, int visible)
 *   0x0dad0790  Main/Extras Voice Memos row
 *   0x0dad0db9..0x0dad0dbb  Voice Memos recording action rows
 */
#define OSOS_MIC_PRESENT_ADDR    0x0824ff5eu
#define OSOS_SET_ITEM_VISIBLE    0x08194ff0u

#define ITEM_VOICE_MEMOS_MAIN    0x0dad0790u
#define ITEM_VOICE_MEMOS_REC_0   0x0dad0db9u
#define ITEM_VOICE_MEMOS_REC_1   0x0dad0dbau
#define ITEM_VOICE_MEMOS_REC_2   0x0dad0dbbu

#define ENABLE_DELAY_MS          2500u

static rv_extension_handle self;

/* Call the ARM-mode OSOS visibility helper safely from Thumb module code. */
__attribute__((target("arm"), noinline))
static void osos_show_row(uint32_t item_id)
{
    void (*fn)(uint32_t, int) = (void (*)(uint32_t, int))OSOS_SET_ITEM_VISIBLE;
    fn(item_id, 1);
}

/* Reveal the stock Voice Memos menu and recording rows once menus are built. */
static void enable_voice_memos(void *arg)
{
    (void)arg;
    *(volatile uint8_t *)OSOS_MIC_PRESENT_ADDR = 1u;
    osos_show_row(ITEM_VOICE_MEMOS_MAIN);
    osos_show_row(ITEM_VOICE_MEMOS_REC_0);
    osos_show_row(ITEM_VOICE_MEMOS_REC_1);
    osos_show_row(ITEM_VOICE_MEMOS_REC_2);
    rv_log("voice-memos: stock rows enabled");
}

static const struct rv_descriptor extension = {
    .size = sizeof extension,
};

const struct rv_descriptor *rv_module_entry(rv_extension_handle handle)
{
    self = handle;
    rv_timer_start(self, ENABLE_DELAY_MS, 0, enable_voice_memos, NULL);
    return &extension;
}
