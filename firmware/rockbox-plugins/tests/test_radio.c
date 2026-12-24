/* SPDX-License-Identifier: GPL-2.0-or-later */

/* Host unit tests for rb_radio.c (hypercall 0x101 transport & TSV parser). */

#include "rb_radio.h"
#include <stdio.h>
#include <string.h>

static int fail_count;
static uint32_t last_op;
static char last_req[256];
static const char *next_reply = "";
static int next_ret = 0;

static void check(int cond, const char *name)
{
    if (!cond) {
        fprintf(stderr, "FAIL: %s\n", name);
        fail_count++;
    }
}

int rb_radio_trap(uintptr_t block_addr)
{
    struct rb_radio_block *b = (struct rb_radio_block *)block_addr;
    char *dst = (char *)b->reply;
    const char *src = (const char *)b->request;
    size_t n;

    last_op = b->op;
    last_req[0] = 0;
    if (src && b->request_len) {
        n = b->request_len < sizeof last_req - 1 ? b->request_len : sizeof last_req - 1;
        memcpy(last_req, src, n);
        last_req[n] = 0;
    }
    if (dst && b->reply_size && next_reply) {
        n = strlen(next_reply);
        if (n >= b->reply_size)
            n = b->reply_size - 1;
        memcpy(dst, next_reply, n);
        dst[n] = 0;
    }
    return next_ret;
}

int main(void)
{
    char buf[128], f[64];
    int rc;

    /* Basic request/reply + positive length return from classic.c */
    next_reply = "COMPLETED\tHomeNet\t192.168.1.42\n";
    next_ret = 30;
    rc = rb_radio_call(RB_OP_WIFI_STATE, NULL, buf, sizeof buf);
    check(rc == RB_RADIO_ANSWERED, "positive return maps to ANSWERED");
    check(last_op == RB_OP_WIFI_STATE, "op passed");
    check(rb_radio_line_count(buf) == 1, "one line");
    check(rb_radio_field(rb_radio_line(buf, 0), 0, f, sizeof f) && strcmp(f, "COMPLETED") == 0, "field 0");
    check(rb_radio_field(rb_radio_line(buf, 0), 1, f, sizeof f) && strcmp(f, "HomeNet") == 0, "field 1");
    check(rb_radio_field(rb_radio_line(buf, 0), 2, f, sizeof f) && strcmp(f, "192.168.1.42") == 0, "field 2");
    check(!rb_radio_field(rb_radio_line(buf, 0), 3, f, sizeof f), "missing field 3");

    /* Zero return (s5l8702_radio_data) and error line parsing */
    next_reply = "error\tWrong password\n";
    next_ret = RB_RADIO_FAILED;
    rc = rb_radio_call(RB_OP_WIFI_JOIN, "HomeNet\tsecret", buf, sizeof buf);
    check(rc == RB_RADIO_FAILED, "negative status preserved");
    check(strcmp(last_req, "HomeNet\tsecret") == 0, "request forwarded");
    check(rb_radio_error_detail(buf, f, sizeof f) && strcmp(f, "Wrong password") == 0, "error detail");
    check(!rb_radio_is_ok(buf), "error is not ok");

    /* Multi-line with blank line + trailing ok */
    next_reply = "\nline1\ta\n\nline2\tb\nok\n";
    next_ret = 0;
    rc = rb_radio_call(RB_OP_YTM_PLAYLISTS, NULL, buf, sizeof buf);
    check(rc == RB_RADIO_ANSWERED, "zero return maps to ANSWERED");
    check(rb_radio_line_count(buf) == 3, "blank lines skipped");
    check(rb_radio_is_ok(buf), "trailing ok detected");

    /* Tiny reply capacity rejected before trap */
    rc = rb_radio_call(RB_OP_FEATURES, NULL, buf, 1);
    check(rc == RB_RADIO_FAILED, "capacity < 2 refused");

    /* Host jobs: start, progress, final reply, cancel and old-bridge fallback */
    {
        struct rb_radio_job job;

        next_reply = "ok\t12\n";
        next_ret = RB_RADIO_ANSWERED;
        rc = rb_radio_job_start(&job, RB_OP_BT_SCAN, "8", buf, sizeof buf);
        check(rc == 1 && job.id == 12, "job start returns id");
        check(last_op == RB_OP_JOB_START, "job start op");
        check(strcmp(last_req, "3\t8") == 0, "job start request");

        next_reply = "run\t42\t1024\t2048\t512\t2\tScanning for devices\n";
        rc = rb_radio_job_look(&job, buf, sizeof buf);
        check(rc == 1, "job look reports running");
        check(last_op == RB_OP_JOB_LOOK && strcmp(last_req, "12") == 0, "job look request");
        check(job.percent == 42 && job.done == 1024 && job.total == 2048 &&
              job.speed == 512 && job.left == 2, "job progress parsed");
        check(strcmp(job.text, "Scanning for devices") == 0, "job text parsed");

        next_reply = "AA:BB:CC:DD:EE:01\tP\taudio\tHeadphones\nok\n";
        rc = rb_radio_job_look(&job, buf, sizeof buf);
        check(rc == 0 && strstr(buf, "Headphones") != NULL, "job look returns final lines");

        rb_radio_job_stop(&job);
        check(job.id == 0, "job stop clears id");
        check(last_op == RB_OP_JOB_STOP && strcmp(last_req, "12") == 0, "job stop request");

        next_reply = "";
        next_ret = RB_RADIO_NO_CONTROL;
        rc = rb_radio_job_start(&job, RB_OP_BT_SCAN, "8", buf, sizeof buf);
        check(rc == -1, "old bridge signals sync fallback");

        next_reply = "error\tYour Y2 is still busy.\n";
        next_ret = RB_RADIO_ANSWERED;
        rc = rb_radio_job_start(&job, RB_OP_BT_SCAN, "8", buf, sizeof buf);
        check(rc == 0 && strstr(buf, "still busy") != NULL, "job refusal keeps error");
    }

    /* Status strings */
    check(strcmp(rb_radio_status_text(RB_RADIO_NO_CONTROL), "No radio control") == 0, "no control text");
    check(strcmp(rb_radio_status_text(RB_RADIO_TIMED_OUT), "Radio control timed out") == 0, "timeout text");
    check(rb_radio_status_text(RB_RADIO_ANSWERED) == NULL, "answered has no error text");

    if (fail_count) {
        fprintf(stderr, "%d failure(s)\n", fail_count);
        return 1;
    }
    printf("test_radio: PASS\n");
    return 0;
}
