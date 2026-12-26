/* SPDX-License-Identifier: GPL-3.0-only */

#include "playlist.h"
#include "radio.h"
#include <stddef.h>
#ifndef RADIO_HOST_TEST
#include "rv_libc.h"
#endif

void playlist_name(const char *title, char *out, uint32_t capacity)
{
    static const char refused[] = "\"*/:<>?\\|";
    uint32_t at = 0;

    for (; title[at] && at + 1 < capacity; at++) {
        out[at] = title[at];
        if ((uint8_t)title[at] < ' ' || (!at && title[at] == '.'))
            out[at] = '-';
        for (const char *no = refused; *no; no++)
            if (title[at] == *no)
                out[at] = '-';
    }
    out[at] = 0;
}

/* What follows `head` at `text`, NULL when `text` begins otherwise. */
static const char *after(const char *text, const char *head)
{
    while (*head)
        if (*text++ != *head++)
            return NULL;
    return text;
}

const char *playlist_find(const char *text, const char *id)
{
    int found = 0;

    while (*text) {
        const char *rest = after(text, "#IRIDIUM-ID:");

        if (rest)
            found = (rest = after(rest, id)) && (!*rest || *rest == '\r' || *rest == '\n');
        else if (found && *text != '#')
            return text;
        while (*text && *text++ != '\n')
            ;
    }
    return NULL;
}

void playlist_add(const char *text, const char *title, const struct ytm_song *song,
                  const char *file, char *out, uint32_t capacity)
{
    uint32_t at = radio_strlen(text);

    if (at)
        rv_format(out, capacity, "%s%s", text, text[at - 1] == '\n' ? "" : "\n");
    else
        rv_format(out, capacity, "#EXTM3U\n#PLAYLIST:%s\n", title);
    at = radio_strlen(out);
    rv_format(out + at, capacity - at, "#EXTINF:%d,%s%s%s\n#IRIDIUM-ID:%s\n" SONGS "%s\n",
              song->seconds, song->artist, song->artist[0] ? " - " : "", song->title, song->id,
              file);
}
