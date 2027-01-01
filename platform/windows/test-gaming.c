/* Portable check for the Windows host's Gaming Extras driver
 * (docs/GAMING-EXTRAS.md): gx.state parsing, gx.cmd formatting, slot rules,
 * the status summary and the ON-in-Play / OFF-in-vPod default.
 *   cc -std=gnu99 -Wall -Wextra -Werror -Isrc test-gaming.c src/vpod_gaming.c src/vpod_input.c */
#include "src/vpod_gaming.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include "test-tempdir.h"

static int failures = 0;
static void check(int cond, const char *msg) {
    if (!cond) { fprintf(stderr, "FAIL: %s\n", msg); failures++; }
    else printf("ok   %s\n", msg);
}

int main(void) {
    /* gx.state exactly as the runner writes it (docs/GAMING-EXTRAS.md). */
    const char *state =
        "enabled=1\n"
        "paused=1\n"
        "seq=7\n"
        "last=saved quick\n"
        "game=reprise\n"
        "interval_ms=1000\n"
        "slots=quick,slot1\n"
        "rewind_frames=24\n"
        "rewind_bytes=24117248\n"
        "rewind_span_ms=24000\n"
        "capture_us=5200\n"
        "guest_us=55723000000\n";
    VpodGamingState st;
    check(vpod_gaming_parse_state(state, &st) == 0, "gx.state parses");
    check(st.enabled == 1 && st.paused == 1, "enabled and paused read");
    check(strcmp(st.last, "saved quick") == 0, "last command read");
    check(vpod_gaming_slot_count(&st) == 2, "two slots listed");
    check(strcmp(st.slots, "quick,slot1") == 0, "slot list kept verbatim");
    check(st.rewind_frames == 24 && st.rewind_bytes == 24117248, "rewind ring read");
    check(st.rewind_span_ms == 24000, "rewind span read");
    check(st.capture_us == 5200 && st.guest_us == 55723000000LL, "timing fields read");

    /* A file without enabled= is not a runner state (the runner has not
       written one yet, or the guest machine is not the Classic). */
    VpodGamingState empty;
    check(vpod_gaming_parse_state("", &empty) == -1, "empty state refused");
    check(vpod_gaming_parse_state("paused=1\n", &empty) == -1, "state without enabled refused");
    check(vpod_gaming_parse_state(NULL, &empty) == -1, "NULL state refused");

    char buf[128];
    check(vpod_gaming_cmd(buf, sizeof buf, 1, "pause", NULL) > 0 && strcmp(buf, "1 pause\n") == 0, "pause command line");
    check(vpod_gaming_cmd(buf, sizeof buf, 2, "resume", NULL) > 0 && strcmp(buf, "2 resume\n") == 0, "resume command line");
    check(vpod_gaming_cmd(buf, sizeof buf, 3, "save", "quick") > 0 && strcmp(buf, "3 save quick\n") == 0, "save quick line");
    check(vpod_gaming_cmd(buf, sizeof buf, 4, "load", "slot1") > 0 && strcmp(buf, "4 load slot1\n") == 0, "load slot line");
    check(vpod_gaming_cmd(buf, sizeof buf, 5, "delete", "slot2") > 0 && strcmp(buf, "5 delete slot2\n") == 0, "delete slot line");
    check(vpod_gaming_cmd(buf, sizeof buf, 6, "rewind", "on") > 0 && strcmp(buf, "6 rewind on\n") == 0, "rewind on");
    check(vpod_gaming_cmd(buf, sizeof buf, 7, "rewind", "back") > 0 && strcmp(buf, "7 rewind back\n") == 0, "rewind back");
    check(vpod_gaming_cmd(buf, sizeof buf, 8, "bogus", NULL) < 0, "unknown verb refused");
    check(vpod_gaming_cmd(buf, sizeof buf, 9, "save", NULL) < 0, "save without a slot refused");
    check(vpod_gaming_cmd(buf, sizeof buf, 10, "save", "Quick") < 0, "uppercase slot refused");
    check(vpod_gaming_cmd(buf, sizeof buf, 11, "save", "slot/1") < 0, "path slot refused");
    check(vpod_gaming_cmd(buf, sizeof buf, 12, "save", "abcdefghijklmnopqrstuvwxy") < 0, "25-char slot refused");
    check(vpod_gaming_cmd(buf, sizeof buf, 13, "rewind", "up") < 0, "bad rewind dir refused");
    check(vpod_gaming_cmd(buf, 4, 1, "pause", NULL) < 0, "short buffer refused");

    check(vpod_gaming_valid_slot("quick") == 1, "quick is a valid slot");
    check(vpod_gaming_valid_slot("abcdefghijklmnopqrstuvwx") == 1, "24-char slot accepted");
    check(vpod_gaming_valid_slot("") == 0, "empty slot invalid");

    vpod_gaming_summary(&st, buf, sizeof buf);
    check(strcmp(buf, "Paused \xC2\xB7 24s rewind") == 0, "summary line: paused and rewind span");
    VpodGamingState idle;
    memset(&idle, 0, sizeof idle);
    idle.enabled = 1;
    vpod_gaming_summary(&idle, buf, sizeof buf);
    check(buf[0] == '\0', "idle summary is empty");
    idle.paused = 1;
    vpod_gaming_summary(&idle, buf, sizeof buf);
    check(strcmp(buf, "Paused") == 0, "paused-only summary");
    idle.paused = 0;
    idle.rewind_frames = 3;
    idle.rewind_span_ms = 2000;
    vpod_gaming_summary(&idle, buf, sizeof buf);
    check(strcmp(buf, "2s rewind") == 0, "rewind-only summary");

    /* Setting default: ON in vPod Play, OFF in regular vPod until enabled. */
    check(vpod_gaming_default_on(0) == 0, "default off in regular vPod");
    check(vpod_gaming_default_on(1) == 1, "default on in vPod Play");
    char tmpl[] = "/tmp/vpod-gaming-XXXXXX";
    char *dir = vpod_test_tmpdir(tmpl);
    if (!dir) return 2;
    char path[256];
    snprintf(path, sizeof path, "%s/settings.ini", dir);
    check(vpod_gaming_setting_get(path, 0) == 0, "regular vPod without a settings file: off");
    check(vpod_gaming_setting_get(path, 1) == 1, "vPod Play without a settings file: on");
    vpod_gaming_setting_save(path, 1);
    check(vpod_gaming_setting_get(path, 0) == 1, "enabled persists across default-off");
    vpod_gaming_setting_save(path, 0);
    check(vpod_gaming_setting_get(path, 1) == 0, "disabled persists across default-on");
    remove(path);
    rmdir(dir);

    if (failures) { fprintf(stderr, "%d failure(s)\n", failures); return 1; }
    printf("test-gaming: PASS (state, commands, slots, summary, default, setting)\n");
    return 0;
}
