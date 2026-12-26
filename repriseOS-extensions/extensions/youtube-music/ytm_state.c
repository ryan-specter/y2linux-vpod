/* SPDX-License-Identifier: GPL-3.0-only */

#include "ytm_state.h"
#include "radio.h"
#include <stddef.h>

static int same(const char *a, const char *b)
{
    while (*a && *a == *b)
        a++, b++;
    return *a == *b;
}

/* Field `index` of `line`, cut at a whole character: a letter cut in half
 * would show as a wrong one. */
static int text_field(const char *line, uint32_t index, char *out, uint32_t capacity)
{
    int there = radio_field(line, index, out, capacity);
    uint32_t end = radio_strlen(out), start = end;

    while (start && ((uint8_t)out[start - 1] & 0xc0) == 0x80)
        start--;
    if (start) {
        uint8_t lead = (uint8_t)out[start - 1];
        uint32_t want = lead >= 0xf0 ? 3 : lead >= 0xe0 ? 2 : lead >= 0xc0 ? 1 : 0;
        if (end - start < want)
            out[start - 1] = 0;
    }
    return there && out[0];
}

static uint32_t number(const char *text)
{
    uint32_t value = 0;

    while (*text >= '0' && *text <= '9')
        value = value * 10 + (uint32_t)(*text++ - '0');
    return value;
}

/* "3:20" or "1:02:03" in seconds. */
static int seconds_of(const char *text)
{
    int total = 0, part = 0;

    if (*text < '0' || *text > '9')
        return -1;
    for (; (*text >= '0' && *text <= '9') || *text == ':'; text++) {
        if (*text == ':') {
            total = (total + part) * 60;
            part = 0;
        } else {
            part = part * 10 + *text - '0';
        }
    }
    return total + part;
}

uint32_t ytm_count(const char *songs)
{
    char digits[12];
    uint32_t n = 0;

    for (; (*songs >= '0' && *songs <= '9') || *songs == ',' || *songs == '.'; songs++)
        if (*songs >= '0' && n + 1 < sizeof digits)
            digits[n++] = *songs;
    digits[n] = 0;
    return number(digits);
}

void ytm_read_account(struct ytm *m, const char *reply)
{
    char word[16], one[4];

    m->who[0] = 0;
    m->signed_in = radio_field(reply, 0, word, sizeof word) && same(word, "signed_in") &&
                   radio_field(reply, 1, one, sizeof one) && same(one, "1");
    if (m->signed_in)
        text_field(reply, 2, m->who, sizeof m->who);
}

int ytm_read_code(struct ytm *m, const char *reply)
{
    char word[8], address[96], seconds[8];
    const char *from = address;

    if (!radio_field(reply, 0, word, sizeof word) || !same(word, "code") ||
        !radio_field(reply, 1, m->code, sizeof m->code) || !m->code[0])
        return 0;
    if (!radio_field(reply, 2, address, sizeof address) || !address[0])
        from = "google.com/device";
    /* The part people type. */
    for (const char *at = from; at[0] && at[1] && at[2]; at++)
        if (at[0] == ':' && at[1] == '/' && at[2] == '/')
            from = at + 3;
    if (from[0] == 'w' && from[1] == 'w' && from[2] == 'w' && from[3] == '.')
        from += 4;
    radio_copy(m->address, sizeof m->address, from);
    uint32_t wait = radio_field(reply, 3, seconds, sizeof seconds) ? number(seconds) : 0;
    m->wait_ms = (wait < 5 ? 5 : wait) * 1000;
    return 1;
}

int ytm_read_poll(struct ytm *m, const char *reply)
{
    char word[12];

    if (!radio_field(reply, 0, word, sizeof word))
        return -1;
    if (same(word, "pending"))
        return 0;
    if (same(word, "slow_down")) {
        m->wait_ms += 5000;
        return 0;
    }
    if (!same(word, "ok"))
        return -1;
    m->signed_in = 1;
    text_field(reply, 1, m->who, sizeof m->who);
    return 1;
}

int ytm_read_song(struct ytm_song *song, const char *line)
{
    char length[12];

    if (!radio_field(line, 0, song->id, sizeof song->id) || !song->id[0] ||
        !text_field(line, 2, song->title, sizeof song->title))
        return 0;
    text_field(line, 3, song->artist, sizeof song->artist);
    radio_field(line, 1, length, sizeof length);
    song->seconds = seconds_of(length);
    song->here = 0;
    return 1;
}

void ytm_read_songs(struct ytm *m, const char *reply)
{
    const char *line;

    m->song_count = 0;
    for (uint32_t i = 0; m->song_count < YTM_MAX_SONGS && (line = radio_line(reply, i)); i++)
        m->song_count += (uint32_t)ytm_read_song(&m->songs[m->song_count], line);
}

struct ytm_song *ytm_song_at(struct ytm *m, uint32_t index)
{
    struct ytm_song *block;

    if (index < YTM_MAX_SONGS)
        return &m->songs[index];
    index -= YTM_MAX_SONGS;
    block = index < YTM_MORE_BLOCKS * YTM_MAX_SONGS ? m->more[index / YTM_MAX_SONGS] : NULL;
    return block ? &block[index % YTM_MAX_SONGS] : NULL;
}

uint32_t ytm_read_more(struct ytm *m, const char *reply)
{
    uint32_t before = m->song_count;
    const char *line;
    struct ytm_song *song;

    for (uint32_t i = 0; (line = radio_line(reply, i)) && (song = ytm_song_at(m, m->song_count)); i++)
        m->song_count += (uint32_t)ytm_read_song(song, line);
    if (m->song_count - before > 1 && before > 1 &&
        same(ytm_song_at(m, before)->id, m->songs[0].id) &&
        same(ytm_song_at(m, before + 1)->id, m->songs[1].id))
        m->song_count = before;
    return m->song_count - before;
}

void ytm_read_playlists(struct ytm *m, const char *reply)
{
    const char *line;

    m->playlist_count = 0;
    for (uint32_t i = 0; m->playlist_count < YTM_MAX_PLAYLISTS && (line = radio_line(reply, i));
         i++) {
        struct ytm_playlist *list = &m->playlists[m->playlist_count];

        if (!radio_field(line, 0, list->id, sizeof list->id) || !list->id[0] ||
            !text_field(line, 2, list->name, sizeof list->name))
            continue;
        text_field(line, 1, list->songs, sizeof list->songs);
        m->playlist_count++;
    }
}

void ytm_song_request(const struct ytm_song *song, char *out, uint32_t capacity)
{
    radio_copy(out, capacity, song->id);
    radio_add(out, capacity, "\t");
    radio_add(out, capacity, song->title);
    radio_add(out, capacity, "\t");
    radio_add(out, capacity, song->artist);
}

int ytm_read_file(const char *reply, char *name, uint32_t capacity, uint32_t *bytes)
{
    const char *line = NULL, *last;
    char word[8], size[16];

    for (uint32_t i = 0; (last = radio_line(reply, i)); i++)
        line = last;
    if (!line || !radio_field(line, 0, word, sizeof word) || !same(word, "ok") ||
        !radio_field(line, 1, name, capacity) || !name[0] ||
        !radio_field(line, 2, size, sizeof size))
        return 0;
    *bytes = number(size);
    return *bytes != 0;
}

void ytm_song_here(struct ytm *m, const char *id)
{
    for (uint32_t i = 0; i < m->song_count; i++) {
        struct ytm_song *song = ytm_song_at(m, i);

        if (same(song->id, id))
            song->here = 1;
    }
}
