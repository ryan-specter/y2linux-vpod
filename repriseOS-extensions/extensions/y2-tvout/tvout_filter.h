/* SPDX-License-Identifier: GPL-3.0-only */

/* Pure item-ID filter for hiding OSOS 2.0.5 TV-out settings rows without
 * hiding LCD playback or accessibility options. Kept free of division and
 * OSOS runtime symbols so host unit tests compile directly. */

#ifndef Y2_TVOUT_FILTER_H
#define Y2_TVOUT_FILTER_H

#include <stddef.h>
#include <stdint.h>

/* Resource IDs of the five TV-out MenuRow entries in OSOS 2.0.5:
 *   - ITEM 0x34 (Videos > Settings): 0x0dad0827..0x0dad0829
 *   - ITEM 0x3d (Photos > Settings): 0x0dad0a4d..0x0dad0a4e
 * Non-TV rows in Videos > Settings (0x0dad082a Fit to Screen, 0x0dad082b
 * Alternate Audio, 0x0dad082c Captions, 0x0dad082d Subtitles) stay visible. */
#define Y2_TVOUT_ITEM_VIDEO_TV_OUT     0x0dad0827u /* Video_Settings_List_TV_Out */
#define Y2_TVOUT_ITEM_VIDEO_TV_SIGNAL  0x0dad0828u /* Video_Settings_List_TV_Signal */
#define Y2_TVOUT_ITEM_VIDEO_TV_SCREEN  0x0dad0829u /* Video_Settings_List_WideScreenTV */
#define Y2_TVOUT_ITEM_PHOTOS_TV_OUT    0x0dad0a4du /* Photos_Settings_TV_Out_Item */
#define Y2_TVOUT_ITEM_PHOTOS_TV_SIGNAL 0x0dad0a4eu /* Photos_Settings_TV_Signal_Item */

/* Return the static array of TV-out MenuRow IDs and optionally store its length
 * in *count. Returns a non-NULL pointer with lifetime equal to the program. */
const uint32_t *y2_tvout_hidden_ids(size_t *count);

/* Return 1 when item_id is one of the five TV-out rows to hide, 0 otherwise.
 * Has no side effects. */
int y2_tvout_should_hide(uint32_t item_id);

/* Return the visibility passed to MenuItem_SetVisible for item_id: 0 when
 * enabled is non-zero and item_id is a TV-out row; otherwise (requested != 0).
 * Has no side effects. */
uint32_t y2_tvout_filter_visible(uint32_t item_id, uint32_t requested, int enabled);

#endif
