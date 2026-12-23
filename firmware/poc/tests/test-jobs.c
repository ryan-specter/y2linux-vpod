/* Host test for firmware/runner/jobs.c: programs that work for the guest.
 *
 * Every program here is a small shell script the test writes itself, so the
 * test shows what the guest is told in each case an owner can meet: a download
 * with its speed, a list, a failure with and without a reason, a program that
 * hangs, one that is stopped half way, and one that names a file it must not
 * give away. */
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "jobs.h"

static char dir[256], tool[300], out[8192];

/* Write the program the next job runs. */
static void program(const char *body)
{
    FILE *f = fopen(tool, "w");
    assert(f);
    fprintf(f, "#!/bin/sh\n%s\n", body);
    fclose(f);
    assert(chmod(tool, 0755) == 0);
}

/* Start it. quiet: how long it may be silent; file: it makes a file. */
static int start(int quiet, int file, const char *input, const char **why)
{
    char *argv[] = { "tool", NULL };
    struct job_spec spec = { tool, argv, input, quiet, file ? "OUT" : NULL };
    return job_start(&spec, why);
}

/* Look until the program has ended, and leave its last answer in out. */
static void finish(int id)
{
    for (int i = 0; i < 1000; i++) {
        job_look(id, out, sizeof out);
        if (strncmp(out, "run\t", 4) != 0) return;
        usleep(10000);
    }
    assert(!"the program never ended");
}

/* Look until the answer holds text while the program still runs. */
static void await(int id, const char *text)
{
    for (int i = 0; i < 1000; i++) {
        job_look(id, out, sizeof out);
        assert(strncmp(out, "run\t", 4) == 0);
        if (strstr(out, text)) return;
        usleep(10000);
    }
    fprintf(stderr, "last answer: %s", out);
    assert(!"the answer never came");
}

static void check(const char *what, const char *want)
{
    if (strcmp(out, want) != 0) {
        fprintf(stderr, "%s\n  got  %s  want %s", what, out, want);
        exit(1);
    }
    printf("ok   %s\n", what);
}

int main(int argc, char **argv)
{
    const char *why;
    char buf[64], path[512];
    int id, ids[4];
    long long done, total, speed, left;
    int percent;

    assert(argc == 2);
    snprintf(dir, sizeof dir, "%s", argv[1]);
    snprintf(tool, sizeof tool, "%s/tool", dir);
    snprintf(path, sizeof path, "%s/in", dir);
    setenv("VPOD_INCOMING", path, 1);
    mkdir(path, 0700);

    /* A download: its numbers, then the file. */
    program("echo '@download 0 4000000 Halo'; sleep 1.2; echo '@download 1000000 4000000 Halo'\n"
            "sleep 0.3; printf 'song data' > \"$OUT/Halo.m4a\"; echo '@progress 100 Adding'; sleep 0.3\n"
            "printf 'ok\\t%s/Halo.m4a\\n' \"$OUT\"");
    id = start(5000, 1, NULL, &why);
    assert(id > 0 && !why);
    await(id, "Halo");
    check("a download starts at 0 percent", "run\t0\t0\t4000000\t-1\t-1\tHalo\n");
    await(id, "1000000");
    assert(sscanf(out, "run\t%d\t%lld\t%lld\t%lld\t%lld\tHalo", &percent, &done, &total, &speed, &left) == 5);
    assert(percent == 25 && done == 1000000 && total == 4000000);
    assert(speed > 500000 && speed < 1000000);
    assert(left == (3000000 + speed - 1) / speed);
    printf("ok   25 percent, %lld bytes a second, %lld seconds left\n", speed, left);
    assert(job_read(id, 0, buf, sizeof buf) == -1);
    await(id, "Adding");
    check("a step without bytes", "run\t100\t-1\t-1\t-1\t-1\tAdding\n");
    finish(id);
    check("the file's name and size, no path", "ok\tHalo.m4a\t9\n");
    assert(job_read(id, 0, buf, 5) == 5 && memcmp(buf, "song ", 5) == 0);
    assert(job_read(id, 5, buf, sizeof buf) == 4 && memcmp(buf, "data", 4) == 0);
    assert(job_read(id, 9, buf, sizeof buf) == 0);
    printf("ok   the file reads in pieces, 0 at its end\n");
    snprintf(path, sizeof path, "%s/in/%d", dir, id);
    assert(access(path, F_OK) == 0);
    job_stop(id);
    assert(access(path, F_OK) != 0 && job_read(id, 0, buf, 1) == -1);
    printf("ok   and is gone when the job is ended\n");

    /* A list, a password on the standard input, a reason, no reason. */
    program("read -r p; [ \"$p\" = 'not on the command line' ] || exit 1; printf 'a\\t1\\nb\\t2\\n'");
    finish(start(5000, 0, "not on the command line", &why));
    check("a list, and the line for its input", "a\t1\nb\t2\n");
    program("printf 'error\\tWrong password.\\n'; exit 1");
    finish(start(5000, 0, NULL, &why));
    check("the program's own reason", "error\tWrong password.\n");
    program("echo half; exit 3");
    finish(start(5000, 0, NULL, &why));
    check("a failure without a reason", "error\tThat did not work. Try again.\n");
    program("exit 0");
    finish(start(5000, 0, NULL, &why));
    check("a program with nothing to say", "ok\n");

    /* A program that hangs is ended, and so is what it started. */
    snprintf(path, sizeof path, "%s/late", dir);
    snprintf(out, sizeof out, "(sleep 2; touch '%s') & sleep 30", path);
    program(out);
    finish(start(300, 0, NULL, &why));
    check("a program that hangs", "error\tThat took too long. Try again.\n");

    /* Stopped half way: nothing stays behind. */
    program("printf x > \"$OUT/half.m4a\"; echo '@download 1 2 Half'; sleep 30");
    id = start(5000, 1, NULL, &why);
    await(id, "Half");
    job_stop(id);
    snprintf(out, sizeof out, "%s/in/%d", dir, id);
    assert(access(out, F_OK) != 0);
    job_look(id, out, sizeof out);
    check("a stopped job", "error\tThat was stopped.\n");
    sleep(2);
    assert(access(path, F_OK) != 0);
    printf("ok   no helper outlived its program\n");

    /* Only the job's own file is given to the guest. */
    program("printf 'ok\\t/etc/passwd\\n'");
    id = start(5000, 1, NULL, &why);
    finish(id);
    check("a file outside the folder", "error\tThe file was damaged on the way. Try again.\n");
    assert(job_read(id, 0, buf, 1) == -1);
    program("ln -s /etc/passwd \"$OUT/p\"; printf 'ok\\t%s/p\\n' \"$OUT\"");
    id = start(5000, 1, NULL, &why);
    finish(id);
    check("a link out of the folder", "error\tThe file was damaged on the way. Try again.\n");

    /* What a runner that was ended left behind goes at the next download. */
    snprintf(path, sizeof path, "%s/in/7", dir);
    assert(mkdir(path, 0700) == 0);
    job_stop(start(5000, 1, NULL, &why));
    assert(access(path, F_OK) != 0);
    printf("ok   an old folder is cleared away\n");

    /* Four at once, not five; a finished one gives its place away. */
    program("sleep 30");
    for (int i = 0; i < 4; i++) assert((ids[i] = start(60000, 0, NULL, &why)) > 0);
    assert(start(60000, 0, NULL, &why) == 0 && why);
    printf("ok   the fifth is refused: %s\n", why);
    job_stop(ids[1]);
    program("echo done");
    id = start(5000, 0, NULL, &why);
    finish(id);
    check("one more after one was stopped", "done\n");
    assert(start(5000, 0, NULL, &why) > 0);
    job_look(id, out, sizeof out);
    check("the finished one gave its place away", "error\tThat was stopped.\n");
    for (int i = 0; i < 4; i++) job_stop(ids[i]);

    snprintf(tool, sizeof tool, "%s/nothing-here", dir);
    assert(start(5000, 0, NULL, &why) == 0 && why);
    printf("ok   a missing program: %s\n", why);
    puts("test-jobs: PASS");
    return 0;
}
