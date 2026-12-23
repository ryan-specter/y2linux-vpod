/* SPDX-License-Identifier: GPL-3.0-only */

#include "job.h"

/* Decimal digits of `line`'s field `index`; `none` when it is not a number,
 * which the host writes as -1. */
static uint32_t field_number(const char *line, uint32_t index, uint32_t none)
{
    char digits[16];
    uint32_t value = 0;

    if (!radio_field(line, index, digits, sizeof digits) || digits[0] < '0' || digits[0] > '9')
        return none;
    for (uint32_t i = 0; digits[i] >= '0' && digits[i] <= '9'; i++)
        value = value * 10 + (uint32_t)(digits[i] - '0');
    return value;
}

static void add_number(char *out, uint32_t capacity, uint32_t value)
{
    char digits[12];
    uint32_t at = sizeof digits - 1;

    digits[at] = 0;
    do {
        digits[--at] = (char)('0' + value % 10);
        value /= 10;
    } while (value);
    radio_add(out, capacity, digits + at);
}

static int starts_with(const char *text, const char *head)
{
    while (*head)
        if (*text++ != *head++)
            return 0;
    return 1;
}

int job_start(struct job *job, int op, const char *request, char *reply, uint32_t capacity)
{
    char start[1024] = "";

    job->id[0] = job->text[0] = 0;
    job->percent = job->left = -1;
    job->done = job->total = job->speed = 0;
    add_number(start, sizeof start, (uint32_t)op);
    radio_add(start, sizeof start, "\t");
    radio_add(start, sizeof start, request ? request : "");
    int result = radio_call((enum radio_op)JOB_OP_START, start, reply, capacity);
    for (uint32_t i = 0; i < sizeof start; i++)
        ((volatile char *)start)[i] = 0; /* it can hold a Wi-Fi password */
    if (result == RADIO_ANSWERED && starts_with(reply, "ok\t"))
        return radio_field(reply, 1, job->id, sizeof job->id);
    /* An Iridium from before jobs answers nothing at all. */
    if (!starts_with(reply, "error\t"))
        radio_copy(reply, capacity, "error\tUpdate Iridium on your Y2, then try again.\n");
    return 0;
}

int job_look(struct job *job, char *reply, uint32_t capacity)
{
    if (radio_call((enum radio_op)JOB_OP_LOOK, job->id, reply, capacity) != RADIO_ANSWERED)
        radio_copy(reply, capacity, "error\tThat was stopped.\n");
    if (!starts_with(reply, "run\t"))
        return 0;
    job->percent = (int)field_number(reply, 1, (uint32_t)-1);
    job->done = field_number(reply, 2, 0);
    job->total = field_number(reply, 3, 0);
    job->speed = field_number(reply, 4, 0);
    job->left = (int)field_number(reply, 5, (uint32_t)-1);
    radio_field(reply, 6, job->text, sizeof job->text);
    return 1;
}

void job_stop(struct job *job)
{
    char reply[16];

    if (job->id[0])
        radio_call((enum radio_op)JOB_OP_STOP, job->id, reply, sizeof reply);
    job->id[0] = 0;
}

int job_read(const struct job *job, uint32_t offset, void *out, uint32_t bytes)
{
    char where[32];

    radio_copy(where, sizeof where, job->id);
    radio_add(where, sizeof where, "\t");
    add_number(where, sizeof where, offset);
    return radio_call((enum radio_op)JOB_OP_READ, where, out, bytes) == RADIO_ANSWERED;
}

void job_line(const struct job *job, const char *idle, char *out, uint32_t capacity)
{
    uint32_t left = (uint32_t)job->left;

    out[0] = 0;
    if (!job->speed || job->left < 0) {
        /* While it downloads, the text is only the name of what it fetches. */
        radio_copy(out, capacity, job->text[0] && !job->total ? job->text : idle);
        return;
    }
    if (job->speed >= 1000000) {
        add_number(out, capacity, job->speed / 1000000);
        radio_add(out, capacity, ".");
        add_number(out, capacity, job->speed % 1000000 / 100000);
        radio_add(out, capacity, " MB/s, ");
    } else {
        add_number(out, capacity, (job->speed + 999) / 1000);
        radio_add(out, capacity, " KB/s, ");
    }
    if (left >= 3600) {
        radio_add(out, capacity, "over an hour left");
    } else if (left >= 60) {
        left = (left + 30) / 60;
        add_number(out, capacity, left);
        radio_add(out, capacity, left == 1 ? " minute left" : " minutes left");
    } else {
        add_number(out, capacity, left ? left : 1);
        radio_add(out, capacity, left > 1 ? " seconds left" : " second left");
    }
}
