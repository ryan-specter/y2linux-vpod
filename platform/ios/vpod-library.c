/* firmware/poc/podium-library.c linked into the app. Its main() becomes a
 * callable function, exit() returns an error, and the host's SIGTERM handler
 * stays in place. The caller serialises calls. */
#define _GNU_SOURCE
#include <setjmp.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>

static jmp_buf lib_leave;
static void lib_exit(int code) __attribute__((noreturn));
static void lib_exit(int code) { longjmp(lib_leave, code ? code : 1); }

#define main podium_library_main
#define exit(c) lib_exit(c)
#define signal(s, h) ((void)(s), (void)(h), SIG_DFL)
#include "podium-library.c"
#undef main
#undef exit
#undef signal

/* Runs podium-library with a fresh set of globals. Returns its exit status. */
int vpod_library_run(int argc, char **argv) {
    int rc;
    n_tracks = unfinished = n_made = 0;
    hurry = 0;
    beside = NULL;
    keep_yt_originals = 1;
    snprintf(vpod_name, sizeof vpod_name, "iPod");
    if ((rc = setjmp(lib_leave)) == 0) rc = podium_library_main(argc, argv);
    free(tracks);
    tracks = NULL;
    return rc;
}
