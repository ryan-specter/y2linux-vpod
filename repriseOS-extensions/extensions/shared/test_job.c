/* SPDX-License-Identifier: GPL-3.0-only */

/* Host test of job.c: what goes over the wire, and what the page says. */
#define RADIO_HOST_TEST 1
#include "job.c"
#include "radio.c"
#include <assert.h>
#include <stdio.h>
#include <string.h>

static uint32_t asked;
static char request[128];
static const char *answer;
static int result;

int radio_menu_trap(uint32_t page)
{
    (void)page;
    return 0;
}

int radio_trap(uintptr_t at)
{
    struct radio_block *b = (struct radio_block *)at;

    asked = b->op;
    snprintf(request, sizeof request, "%.*s", (int)b->request_len, (const char *)b->request);
    if (result >= 0)
        snprintf((char *)b->reply, b->reply_size, "%s", answer);
    return result;
}

static void line_is(struct job *job, const char *look, const char *want)
{
    char reply[256], line[96];

    answer = look;
    assert(job_look(job, reply, sizeof reply) == 1);
    assert(asked == JOB_OP_LOOK && !strcmp(request, "7"));
    job_line(job, "Getting Ready", line, sizeof line);
    if (strcmp(line, want)) {
        fprintf(stderr, "got \"%s\", want \"%s\"\n", line, want);
        assert(0);
    }
}

int main(void)
{
    struct job job;
    char reply[256], piece[8];

    answer = "ok\t7\n";
    assert(job_start(&job, RADIO_OP_YTM_DOWNLOAD, "dQw4\tHalo", reply, sizeof reply) == 1);
    assert(asked == JOB_OP_START && !strcmp(request, "26\tdQw4\tHalo") && !strcmp(job.id, "7"));

    line_is(&job, "run\t-1\t-1\t-1\t-1\t-1\t\n", "Getting Ready");
    assert(job.percent == -1 && !job.total);
    line_is(&job, "run\t0\t0\t8400000\t-1\t-1\tHalo\n", "Getting Ready");
    assert(job.total == 8400000);
    line_is(&job, "run\t38\t3200000\t8400000\t1140000\t5\tHalo\n", "1.1 MB/s, 5 seconds left");
    assert(job.percent == 38 && job.done == 3200000);
    line_is(&job, "run\t99\t1\t2\t640200\t1\tHalo\n", "641 KB/s, 1 second left");
    line_is(&job, "run\t1\t1\t2\t20000\t95\tHalo\n", "20 KB/s, 2 minutes left");
    line_is(&job, "run\t1\t1\t2\t20000\t4000\tHalo\n", "20 KB/s, over an hour left");
    line_is(&job, "run\t100\t-1\t-1\t-1\t-1\tAdding the Cover\n", "Adding the Cover");

    answer = "ok\tHalo.m4a\t8400000\n";
    assert(job_look(&job, reply, sizeof reply) == 0 && !strcmp(reply, answer));
    answer = "song";
    assert(job_read(&job, 4096, piece, sizeof piece) == 1);
    assert(asked == JOB_OP_READ && !strcmp(request, "7\t4096") && !memcmp(piece, "song", 4));
    result = -2;
    assert(job_read(&job, 0, piece, sizeof piece) == 0);
    assert(job_look(&job, reply, sizeof reply) == 0 && radio_error_detail(reply, reply, sizeof reply));
    result = 0;
    job_stop(&job);
    assert(asked == JOB_OP_STOP && !strcmp(request, "7") && !job.id[0]);

    /* A host that refuses, and one from before jobs. */
    answer = "error\tYour Y2 is still busy.\n";
    assert(job_start(&job, 27, "x", reply, sizeof reply) == 0 && !strcmp(reply, answer));
    result = -2;
    assert(job_start(&job, 27, "x", reply, sizeof reply) == 0 && !strncmp(reply, "error\tUpdate Iridium", 20));
    puts("test_job: PASS");
    return 0;
}
