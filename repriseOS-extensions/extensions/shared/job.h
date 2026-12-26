/* SPDX-License-Identifier: GPL-3.0-only */

/* Work that Linux does while the iPod runs on: a search, a pairing, a
 * download. radio_call() holds the whole iPod still until its answer is there,
 * so it is only for what answers at once. Anything that asks the network or a
 * radio is started here and looked at a few times a second from a timer.
 * working.h puts it on the iPod's progress page.
 * docs/IRIDIUM-REPRISE-BRIDGE.md has the calls. */

#ifndef JOB_H
#define JOB_H

#include "radio.h"

/* The host's operations on jobs, beside those of enum radio_op. */
enum job_op {
    JOB_OP_START = 29,   /* OP <tab> its request */
    JOB_OP_LOOK = 30,    /* JOB */
    JOB_OP_STOP = 31,    /* JOB */
    JOB_OP_READ = 32,    /* JOB <tab> OFFSET, answered with bytes of its file */
    JOB_OP_RESTART = 33, /* put what was fetched in place and start again */
    JOB_OP_LIST = 34,    /* KIND */
    JOB_OP_INFO = 35,    /* KIND <tab> ID */
    JOB_OP_INSTALL = 36, /* KIND <tab> ID, only as a job */
    JOB_OP_REMOVE = 37,  /* KIND <tab> ID */
    JOB_OP_UPDATE = 40,  /* update installed extensions and Rockbox add-ons */
    JOB_OP_LIBRARY = 41, /* the new music library as one file, only as a job */
};

struct job {
    char id[12];      /* the host's number for it; "" when there is none */
    int percent;      /* -1: not known */
    uint32_t done;    /* bytes so far */
    uint32_t total;   /* bytes in all; 0: not known */
    uint32_t speed;   /* bytes a second; 0: not known */
    int left;         /* seconds; -1: not known */
    char text[96];    /* what it is doing, in the program's words */
};

/* Start operation `op` with `request`. 1 when it runs; 0 with the host's
 * "error" line in `reply`. */
int job_start(struct job *job, int op, const char *request, char *reply, uint32_t capacity);

/* 1 while it runs, with the numbers above brought up to date. 0 once it has
 * ended: `reply` then holds the program's own lines. */
int job_look(struct job *job, char *reply, uint32_t capacity);

/* End it, running or not; the host removes what it made. */
void job_stop(struct job *job);

/* `bytes` of the file it made, from `offset`. The caller asks for no more than
 * the file has. 1 when they are in `out`. */
int job_read(const struct job *job, uint32_t offset, void *out, uint32_t bytes);

/* The line for a progress page: "1.1 MB/s, 5 seconds left" once both are
 * known, else what the program is doing, else `idle`. */
void job_line(const struct job *job, const char *idle, char *out, uint32_t capacity);

#endif
