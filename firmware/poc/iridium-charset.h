/* Shared on-screen character sets and Return glyph for Iridium text entry.
 *
 * All Iridium text inputs (conduit, radio, YouTube Music) use these four
 * sets, like OSOS song search (abc, ABC, 123, symbols). Every set adds a
 * Space key and one final Return/Enter glyph after the characters, so the
 * wheel can always type a space and select Enter on screen; the Next-track
 * button also confirms and is named "Enter" in hints. */
#ifndef IRIDIUM_CHARSET_H
#define IRIDIUM_CHARSET_H

#include <stdint.h>
#include <string.h>

#define IR_CHARSET_COUNT 4
static const char *const IR_CHARSET_SETS[IR_CHARSET_COUNT] = {
    "abcdefghijklmnopqrstuvwxyz",
    "ABCDEFGHIJKLMNOPQRSTUVWXYZ",
    "0123456789",
    "!@#$%^&*()-_=+.,:;?/'\"[]{}<>|\\`~",
};
static const char *const IR_CHARSET_NAMES[IR_CHARSET_COUNT] = { "abc", "ABC", "123", "#+=" };

/* 16x16 monochrome Return/Enter glyph (stem down, bend left, arrowhead). */
#define IR_ENTER_GLYPH_W 16
#define IR_ENTER_GLYPH_H 16
static const uint8_t IR_ENTER_GLYPH[IR_ENTER_GLYPH_W * IR_ENTER_GLYPH_H] = {
      0,   0,   0,   0,   0,   0,   0,   0,   0,   0,   0,   0,   0,   0,   0,   0,
      0,   0,   0,   0,   0,   0,   0,   0,   0,   0,   0,  17, 110,  29,   0,   0,
      0,   0,   0,   0,   0,   0,   0,   0,   0,   0,   0, 111, 255, 150,   0,   0,
      0,   0,   0,   0,   0,   0,   0,   0,   0,   0,   0,  94, 251, 157,   0,   0,
      0,   0,   0,   0,   0,   0,   0,   0,   0,   0,   0,  91, 255, 155,   0,   0,
      0,   0,   0,   0,   0,   0,   0,   0,   0,   0,   0,  92, 255, 156,   0,   0,
      0,   0,   0,   0,   0,   0,  94, 200,  37,   0,   0,  92, 255, 156,   0,   0,
      0,   0,   0,   0,   0,  88, 254, 255, 122,   0,   0,  95, 255, 156,   0,   0,
      0,   0,   0,   0,  88, 254, 250, 119,   0,   0,   0,  80, 254, 153,   0,   0,
      0,   0,   0,  86, 254, 254, 228, 117, 124, 126, 124, 167, 255, 169,   0,   0,
      0,   0,   0, 247, 254, 252, 255, 255, 255, 255, 255, 255, 231, 100,   0,   0,
      0,   0,   0, 112, 255, 252, 215, 114, 126, 124, 121, 125,  73,   0,   0,   0,
      0,   0,   0,   0, 114, 255, 243,  94,   0,   0,   0,   0,   0,   0,   0,   0,
      0,   0,   0,   0,   0, 114, 255, 255, 124,   0,   0,   0,   0,   0,   0,   0,
      0,   0,   0,   0,   0,   0, 112, 241,  96,   0,   0,   0,   0,   0,   0,   0,
      0,   0,   0,   0,   0,   0,   0,  42,   0,   0,   0,   0,   0,   0,   0,   0,
};

/* Index of the Space choice, which follows the set's characters. */
static inline int ir_charset_space_index(int set)
{
    return (int)strlen(IR_CHARSET_SETS[set]);
}

/* Index of the Delete choice, which follows Space (matching RepriseOS keyboard.h). */
static inline int ir_charset_delete_index(int set)
{
    return ir_charset_space_index(set) + 1;
}

/* Index of the Enter/Done choice (the last choice in every set). */
static inline int ir_charset_enter_index(int set)
{
    return ir_charset_space_index(set) + 2;
}

/* Number of character choices (characters, Space, Delete, then Enter). */
static inline int ir_charset_choices(int set)
{
    return ir_charset_enter_index(set) + 1;
}

/* The character of a choice. Space is a space; Delete and Enter are not
 * characters, so those picks return 0 and the caller must not append them. */
static inline char ir_charset_pick(int set, int pick)
{
    int space = ir_charset_space_index(set);
    if (pick == space)
        return ' ';
    if (pick < 0 || pick >= space)
        return 0;
    return IR_CHARSET_SETS[set][pick];
}

/* Name and label fields open on ABC, like the iPod's own name entry. */
static inline int ir_charset_title_is_name(const char *title)
{
    if (!title)
        return 0;
    return strstr(title, "name") || strstr(title, "Name") ||
           strstr(title, "label") || strstr(title, "Label");
}

static inline int ir_charset_start_set(const char *title)
{
    return ir_charset_title_is_name(title) ? 1 : 0;
}

/* After a capital letter the strip returns to abc, so the next letter is
 * lowercase unless the owner asks for ABC again. Other sets stay put. */
static inline int ir_charset_after_char(int set, char ch)
{
    if (set == 1 && ch >= 'A' && ch <= 'Z')
        return 0;
    return set;
}

#endif
