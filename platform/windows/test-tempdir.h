/* Small temp-directory helper shared by the Windows host's portable tests.
 * POSIX hosts use mkdtemp(); a MinGW cross-compile gets a %TEMP% folder named
 * after the test and its pid so the same test sources build on both. */
#ifndef VPOD_TEST_TMPDIR_H
#define VPOD_TEST_TMPDIR_H

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef _WIN32
#include <direct.h>
#include <process.h>
static char *vpod_test_tmpdir(char *tmpl) {
    const char *base = getenv("TEMP");
    if (!base || !*base) base = ".";
    const char *leaf = strrchr(tmpl, '/');
    leaf = leaf ? leaf + 1 : tmpl;
    char buf[240];
    snprintf(buf, sizeof buf, "%s\\%s-%d", base, leaf, (int)_getpid());
    _mkdir(buf);
    snprintf(tmpl, 240, "%s", buf);
    return tmpl;
}
#else
#include <unistd.h>
static char *vpod_test_tmpdir(char *tmpl) { return mkdtemp(tmpl); }
#endif

#endif /* VPOD_TEST_TMPDIR_H */
