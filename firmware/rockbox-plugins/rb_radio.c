/* SPDX-License-Identifier: GPL-2.0-or-later */

/* Hypercall 0x101 transport and tab-separated reply parser for Rockbox plugins. */

#include "rb_radio.h"
#include <stddef.h>

#ifndef RB_HOST_TEST
/* Guest-side parameter block read by firmware/runner/s5l8702.c
 * (s5l8702_radio_data). Must be six 32-bit words matching docs/GUEST-MENUS.md. */
struct rb_radio_block {
    uint32_t op;
    uint32_t request;
    uint32_t request_len;
    uint32_t reply;
    uint32_t reply_size;
    uint32_t ticket;
};

_Static_assert(sizeof(struct rb_radio_block) == 24, "radio_block size");

/* Issue hypercall 0x101 via the runner's semihosting trap word (UDF 0xe7f600f5,
 * privtrap.c fixed word 5). Compiled strictly in ARM state so the 32-bit trap
 * encoding matches both the host interpreter (interp.c) and native runner (cpu.c). */
static __attribute__((target("arm"), noinline)) int
rb_radio_trap(uint32_t block_addr)
{
    register uint32_t r0 __asm__("r0") = 0x101u;
    register uint32_t r1 __asm__("r1") = block_addr;

    __asm__ volatile(".word 0xe7f600f5"
                     : "+r"(r0)
                     : "r"(r1)
                     : "memory");
    return (int)r0;
}
#endif

uint32_t rb_str_len(const char *s)
{
    uint32_t n = 0;

    while (s && s[n])
        n++;
    return n;
}

int rb_str_eq(const char *a, const char *b)
{
    uint32_t i = 0;

    if (!a || !b)
        return 0;
    while (a[i] && b[i]) {
        if (a[i] != b[i])
            return 0;
        i++;
    }
    return a[i] == b[i];
}

int rb_str_has(const char *s, char c)
{
    uint32_t i = 0;

    while (s && s[i]) {
        if (s[i] == c)
            return 1;
        i++;
    }
    return 0;
}

void rb_str_copy(char *dst, uint32_t capacity, const char *src)
{
    uint32_t i = 0;

    if (!dst || !capacity)
        return;
    while (src && src[i] && i + 1u < capacity) {
        dst[i] = src[i];
        i++;
    }
    dst[i] = 0;
}

void rb_str_add(char *dst, uint32_t capacity, const char *src)
{
    uint32_t at;

    if (!dst || !capacity)
        return;
    at = rb_str_len(dst);
    if (at + 1u >= capacity)
        return;
    rb_str_copy(dst + at, capacity - at, src);
}

void rb_mem_zero(void *dst, uint32_t n)
{
    volatile uint8_t *p = (volatile uint8_t *)dst;
    uint32_t i;

    for (i = 0; i < n; i++)
        p[i] = 0;
}

/* The call itself. Returns what the host returned. */
static int trap(enum rb_radio_op op, const char *request,
                void *reply, uint32_t capacity)
{
    struct rb_radio_block block;

    block.op = (uint32_t)op;
#ifdef RB_HOST_TEST
    block.request = (uintptr_t)request;
    block.reply = (uintptr_t)reply;
#else
    block.request = (uint32_t)(uintptr_t)request;
    block.reply = (uint32_t)(uintptr_t)reply;
#endif
    block.request_len = rb_str_len(request);
    block.reply_size = capacity;
    block.ticket = 0;

#ifdef RB_HOST_TEST
    return rb_radio_trap((uintptr_t)&block);
#else
    return rb_radio_trap((uint32_t)(uintptr_t)&block);
#endif
}

int rb_radio_call(enum rb_radio_op op, const char *request,
                  char *reply, uint32_t capacity)
{
    int result;

    if (!reply || capacity < 2u)
        return RB_RADIO_FAILED;
    reply[0] = 0;
    result = trap(op, request, reply, capacity);
    reply[capacity - 1u] = 0;
    return result < 0 ? result : RB_RADIO_ANSWERED;
}

/* True when `text` starts with the literal `head`. */
static int text_starts(const char *text, const char *head)
{
    while (head && *head) {
        if (!text || *text++ != *head++)
            return 0;
    }
    return 1;
}

/* Parse an optionally signed decimal integer; returns 0 when malformed. */
static int parse_int(const char *text)
{
    int neg = 0, value = 0, digits = 0;

    if (!text)
        return 0;
    if (*text == '-') {
        neg = 1;
        text++;
    } else if (*text == '+') {
        text++;
    }
    while (*text >= '0' && *text <= '9') {
        if (digits < 8)
            value = value * 10 + (*text - '0');
        digits++;
        text++;
    }
    if (!digits || *text)
        return 0;
    return neg ? -value : value;
}

/* Append an unsigned decimal number to `out` without division, so the
 * freestanding ARM plugin links with no libgcc helpers. */
static void add_number(char *out, uint32_t capacity, uint32_t value)
{
    static const uint32_t places[] = {
        1000000000u, 100000000u, 10000000u, 1000000u, 100000u,
        10000u, 1000u, 100u, 10u, 1u
    };
    char digits[12];
    uint32_t i, n = 0;
    int started = 0;

    for (i = 0; i < sizeof places / sizeof places[0]; i++) {
        uint32_t d = 0;

        while (value >= places[i]) {
            value -= places[i];
            d++;
        }
        if (d || started || places[i] == 1u) {
            digits[n++] = (char)('0' + d);
            started = 1;
        }
    }
    digits[n] = 0;
    rb_str_add(out, capacity, digits);
}

int rb_radio_job_start(struct rb_radio_job *job, enum rb_radio_op op,
                       const char *request, char *reply, uint32_t capacity)
{
    char start[512];
    char idbuf[16];
    int res, id;

    if (!job || !reply || capacity < 2u)
        return 0;
    rb_mem_zero(job, (uint32_t)sizeof *job);
    job->percent = -1;
    job->left = -1;
    reply[0] = 0;

    start[0] = 0;
    add_number(start, (uint32_t)sizeof start, (uint32_t)op);
    rb_str_add(start, (uint32_t)sizeof start, "\t");
    rb_str_add(start, (uint32_t)sizeof start, request);
    res = rb_radio_call(RB_OP_JOB_START, start, reply, capacity);
    rb_mem_zero(start, (uint32_t)sizeof start);

    if (res == RB_RADIO_ANSWERED && text_starts(reply, "ok\t") &&
        rb_radio_field(rb_radio_line(reply, 0), 1u, idbuf, (uint32_t)sizeof idbuf)) {
        id = parse_int(idbuf);
        if (id > 0) {
            job->id = id;
            return 1;
        }
    }
    /* An older bridge or an unscripted mock answers no job line: use the
     * synchronous operation instead. A real refusal carries an error line. */
    if (!text_starts(reply, "error\t"))
        return -1;
    return 0;
}

int rb_radio_job_look(struct rb_radio_job *job, char *reply, uint32_t capacity)
{
    char idbuf[16];
    const char *line;
    char field[16];
    int res;

    if (!job || !job->id || !reply || capacity < 2u)
        return 0;
    idbuf[0] = 0;
    add_number(idbuf, (uint32_t)sizeof idbuf, (uint32_t)job->id);
    res = rb_radio_call(RB_OP_JOB_LOOK, idbuf, reply, capacity);
    if (res != RB_RADIO_ANSWERED)
        return -1;
    if (!text_starts(reply, "run\t"))
        return 0;

    line = rb_radio_line(reply, 0);
    if (rb_radio_field(line, 1u, field, (uint32_t)sizeof field))
        job->percent = parse_int(field);
    if (rb_radio_field(line, 2u, field, (uint32_t)sizeof field))
        job->done = (uint32_t)parse_int(field);
    if (rb_radio_field(line, 3u, field, (uint32_t)sizeof field))
        job->total = (uint32_t)parse_int(field);
    if (rb_radio_field(line, 4u, field, (uint32_t)sizeof field))
        job->speed = (uint32_t)parse_int(field);
    if (rb_radio_field(line, 5u, field, (uint32_t)sizeof field))
        job->left = parse_int(field);
    if (!rb_radio_field(line, 6u, job->text, (uint32_t)sizeof job->text))
        job->text[0] = 0;
    if (job->percent > 100)
        job->percent = 100;
    return 1;
}

int rb_radio_job_read(const struct rb_radio_job *job, uint32_t offset,
                      void *out, uint32_t bytes)
{
    char where[32] = "";

    add_number(where, (uint32_t)sizeof where, (uint32_t)job->id);
    rb_str_add(where, (uint32_t)sizeof where, "\t");
    add_number(where, (uint32_t)sizeof where, offset);
    return trap(RB_OP_JOB_READ, where, out, bytes) == (int)bytes;
}

int rb_radio_job_file(const char *reply, char *name, uint32_t capacity,
                      uint32_t *bytes)
{
    char size[16];

    if (!text_starts(reply, "ok\t") ||
        !rb_radio_field(rb_radio_line(reply, 0), 1u, name, capacity) ||
        !rb_radio_field(rb_radio_line(reply, 0), 2u, size, (uint32_t)sizeof size))
        return 0;
    *bytes = (uint32_t)parse_int(size);
    return name[0] && *bytes;
}

void rb_radio_job_stop(struct rb_radio_job *job)
{
    char idbuf[16], reply[32];

    if (!job || !job->id)
        return;
    idbuf[0] = 0;
    add_number(idbuf, (uint32_t)sizeof idbuf, (uint32_t)job->id);
    rb_radio_call(RB_OP_JOB_STOP, idbuf, reply, (uint32_t)sizeof reply);
    job->id = 0;
}

const char *rb_radio_status_text(int status)
{
    switch (status) {
    case RB_RADIO_NO_CONTROL:
        return "No radio control";
    case RB_RADIO_FAILED:
        return "Radio control failed";
    case RB_RADIO_TIMED_OUT:
        return "Radio control timed out";
    default:
        return NULL;
    }
}

const char *rb_radio_line(const char *reply, uint32_t index)
{
    const char *at = reply;

    while (at && *at) {
        const char *end = at;
        while (*end && *end != '\n')
            end++;
        if (end != at) {
            if (index == 0)
                return at;
            index--;
        }
        at = *end ? end + 1 : end;
    }
    return NULL;
}

uint32_t rb_radio_line_count(const char *reply)
{
    uint32_t lines = 0;
    const char *at = reply;

    while (at && *at) {
        const char *end = at;
        while (*end && *end != '\n')
            end++;
        if (end != at)
            lines++;
        at = *end ? end + 1 : end;
    }
    return lines;
}

int rb_radio_field(const char *line, uint32_t index, char *out, uint32_t capacity)
{
    const char *at = line;
    uint32_t n = 0;

    if (out && capacity)
        out[0] = 0;
    while (at && *at && *at != '\n' && *at != '\r' && index) {
        if (*at == '\t')
            index--;
        at++;
    }
    if (!at || !*at || *at == '\n' || *at == '\r' || index)
        return 0;
    while (*at && *at != '\t' && *at != '\n' && *at != '\r') {
        if (out && n + 1u < capacity)
            out[n++] = *at;
        at++;
    }
    if (out && capacity)
        out[n] = 0;
    return 1;
}

int rb_radio_is_ok(const char *reply)
{
    uint32_t n = rb_radio_line_count(reply);
    char tok[16];

    if (!n)
        return 0;
    if (!rb_radio_field(rb_radio_line(reply, n - 1u), 0, tok, sizeof tok))
        return 0;
    return rb_str_eq(tok, "ok");
}

int rb_radio_error_detail(const char *reply, char *out, uint32_t capacity)
{
    uint32_t i, n = rb_radio_line_count(reply);
    char tok[16];

    for (i = 0; i < n; i++) {
        const char *ln = rb_radio_line(reply, i);
        if (rb_radio_field(ln, 0, tok, sizeof tok) && rb_str_eq(tok, "error")) {
            if (out && capacity) {
                if (!rb_radio_field(ln, 1, out, capacity) || !out[0])
                    rb_str_copy(out, capacity, "Operation failed");
            }
            return 1;
        }
    }
    return 0;
}
