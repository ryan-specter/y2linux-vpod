/* SPDX-License-Identifier: GPL-3.0-only */

/* The radio data channel, and the reader for its tab-separated answer. */

#include "radio.h"
#include <stddef.h>
#ifndef RADIO_HOST_TEST
#include "host.h"
#include "rv_api.h"
#endif

/* The parameter block the host reads at the trap: operation, request text,
 * its length, the reply buffer, its size, and the ticket the asynchronous
 * form uses (unused here: the host answers in one call). The layout is the
 * contract in docs/GUEST-MENUS.md. */
#ifdef RADIO_HOST_TEST
typedef uintptr_t radio_addr_t;
#else
typedef uint32_t radio_addr_t;
#endif

struct radio_block {
    uint32_t op;
    radio_addr_t request;
    uint32_t request_len;
    radio_addr_t reply;
    uint32_t reply_size;
    uint32_t ticket;
};

/* The host answers hypercall 0x101. It reads the guest instruction UDF
 * 0xe7f600f5 as the semihosting call the runner already traps, so r0 carries
 * the operation and r1 the block address, and the return value comes back in
 * r0. A test supplies its own `radio_trap` instead of executing the word. */
#ifdef RADIO_HOST_TEST
int radio_trap(uintptr_t block);
int radio_menu_trap(uint32_t page);
#else
static RV_ARM int radio_menu_trap(uint32_t page)
{
    register uint32_t r0 __asm__("r0") = 0x100u;
    register uint32_t r1 __asm__("r1") = page;

    __asm__ volatile(".word 0xe7f600f5" : "+r"(r0) : "r"(r1) : "memory");
    return (int)r0;
}
#endif

int radio_menu(uint32_t page)
{
#ifndef RADIO_HOST_TEST
    if (!host_here())
        return RADIO_NO_CONTROL;
#endif
    return radio_menu_trap(page);
}

#ifndef RADIO_HOST_TEST
static RV_ARM int radio_trap(uint32_t block)
{
    register uint32_t r0 __asm__("r0") = 0x101u;
    register uint32_t r1 __asm__("r1") = block;

    __asm__ volatile(".word 0xe7f600f5" : "+r"(r0) : "r"(r1) : "memory");
    return (int)r0;
}
#endif

uint32_t radio_strlen(const char *text)
{
    uint32_t n = 0;

    while (text && text[n])
        n++;
    return n;
}

void radio_copy(char *dst, uint32_t capacity, const char *src)
{
    uint32_t i = 0;

    if (!dst || !capacity)
        return;
    while (src && src[i] && i + 1 < capacity) {
        dst[i] = src[i];
        i++;
    }
    dst[i] = 0;
}

void radio_add(char *dst, uint32_t capacity, const char *src)
{
    uint32_t at = radio_strlen(dst);

    if (!dst || !capacity || at + 1 >= capacity)
        return;
    radio_copy(dst + at, capacity - at, src);
}

int radio_call(enum radio_op op, const char *request, char *reply, uint32_t capacity)
{
    struct radio_block block;
    int result;

    if (!reply || capacity < 2)
        return RADIO_FAILED;
    reply[0] = 0;
#ifndef RADIO_HOST_TEST
    if (!host_here())
        return RADIO_NO_CONTROL;
#endif
    block.op = (uint32_t)op;
    block.request = (radio_addr_t)(uintptr_t)request;
    block.request_len = radio_strlen(request);
    block.reply = (radio_addr_t)(uintptr_t)reply;
    block.reply_size = capacity;
    block.ticket = 0;
    result = radio_trap((radio_addr_t)(uintptr_t)&block);
    return result < 0 ? result : RADIO_ANSWERED;
}

const char *radio_status_text(int result)
{
    switch (result) {
    case RADIO_NO_CONTROL:
        return "No radio control";
    case RADIO_FAILED:
        return "Radio control failed";
    case RADIO_TIMED_OUT:
        return "Radio control timed out";
    default:
        return NULL;
    }
}

const char *radio_line(const char *reply, uint32_t index)
{
    const char *at = reply;

    while (at && *at) {
        if (!index)
            return at;
        while (*at && *at != '\n')
            at++;
        if (*at)
            at++;
        index--;
    }
    return NULL;
}

uint32_t radio_line_count(const char *reply)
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

int radio_field(const char *line, uint32_t index, char *out, uint32_t capacity)
{
    const char *at = line;
    uint32_t n = 0;

    if (!out || !capacity)
        return 0;
    out[0] = 0;
    while (at && *at && *at != '\n' && index) {
        if (*at == '\t')
            index--;
        at++;
    }
    if (!at || !*at || *at == '\n' || index)
        return 0;
    while (*at && *at != '\t' && *at != '\n' && n + 1 < capacity) {
        out[n] = *at;
        n++;
        at++;
    }
    out[n] = 0;
    return 1;
}

static int field_eq(const char *a, const char *b)
{
    uint32_t i = 0;

    while (a[i] && b[i]) {
        if (a[i] != b[i])
            return 0;
        i++;
    }
    return a[i] == b[i];
}

int radio_is_ok(const char *reply)
{
    uint32_t n = radio_line_count(reply);
    char tok[16];

    if (!n)
        return 0;
    if (!radio_field(radio_line(reply, n - 1), 0, tok, sizeof tok))
        return 0;
    return field_eq(tok, "ok");
}

int radio_error_detail(const char *reply, char *out, uint32_t capacity)
{
    uint32_t i, n = radio_line_count(reply);
    char tok[16];

    for (i = 0; i < n; i++) {
        const char *ln = radio_line(reply, i);

        if (radio_field(ln, 0, tok, sizeof tok) && field_eq(tok, "error")) {
            if (!radio_field(ln, 1, out, capacity) || !out[0])
                radio_copy(out, capacity, "Operation failed");
            return 1;
        }
    }
    return 0;
}

int radio_is_offline(const char *reply)
{
    uint32_t i, n = radio_line_count(reply);
    char tok[16];

    for (i = 0; i < n; i++) {
        const char *ln = radio_line(reply, i);

        if (radio_field(ln, 0, tok, sizeof tok) && field_eq(tok, "error"))
            return radio_field(ln, 2, tok, sizeof tok) && field_eq(tok, "offline");
    }
    return 0;
}
