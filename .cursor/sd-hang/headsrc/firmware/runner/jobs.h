/* jobs.h: programs that work for the guest while the guest runs on.
 *
 * A call from the guest (cpu.c, env_semihost) holds the guest still until it
 * is answered. A search, a pairing or a download may not run inside such a
 * call: the menus would freeze. The guest starts the program here instead,
 * asks a few times a second how far it is, and gets the program's own lines
 * when it has ended. docs/IRIDIUM-REPRISE-BRIDGE.md has the calls as an
 * extension sees them; s5l8702.c maps them onto this file.
 *
 * All functions are for the thread that runs the guest. None of them waits,
 * except job_stop(), which gives a program 0.3 s to tidy up. */
#ifndef JOBS_H
#define JOBS_H

#include <stddef.h>

/* What to start, and what it is allowed. */
struct job_spec {
    const char *tool;           /* path of the program */
    char *const *argv;
    const char *input;          /* one line for its standard input (a password), or NULL */
    int quiet_ms;               /* ended when it has said nothing for this long */
    const char *folder_env;     /* it makes a file: the variable that names the folder; else NULL */
};

/* Start a program. Returns the job's number, or 0 with a sentence for the
 * owner in *why. */
int job_start(const struct job_spec *spec, const char **why);

/* Say how a job is doing, as one or more lines in out (always ended with a
 * NUL):
 *   run <tab> PERCENT <tab> DONE <tab> TOTAL <tab> SPEED <tab> SECONDS <tab> TEXT
 * while the program runs (bytes, bytes a second, seconds left; -1: not known),
 * else the program's own lines. A job that made a file answers
 *   ok <tab> NAME <tab> BYTES
 * and one that failed always has a line "error <tab> sentence". */
void job_look(int id, char *out, size_t cap);

/* End a job, running or not, and remove what it made. */
void job_stop(int id);

/* Read from the file a finished job made. Returns the bytes read, 0 at the
 * end, -1 when there is no such file. */
long job_read(int id, unsigned long offset, void *buf, size_t len);

#endif
