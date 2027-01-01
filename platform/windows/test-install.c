/* Portable check for the Windows host's numeric install progress (C12).
 *   cc -std=gnu99 -Wall -Wextra -Werror -Isrc test-install.c src/vpod_install.c */
#include "src/vpod_install.h"
#include <stdio.h>
#include <string.h>

static int failures = 0;
static void check(int cond, const char *msg) {
    if (!cond) { fprintf(stderr, "FAIL: %s\n", msg); failures++; }
    else printf("ok   %s\n", msg);
}

int main(void) {
    /* Downloading: percent follows the downloaded bytes of the payload. */
    check(vpod_install_percent(VPOD_INSTALL_STAGING, 0, 1000, 0) == 5, "staging starts at 5%");
    check(vpod_install_percent(VPOD_INSTALL_STAGING, 500, 1000, 0) == 5 + 32, "half the payload is 37%");
    check(vpod_install_percent(VPOD_INSTALL_STAGING, 1000, 1000, 0) == 70, "full payload is 70%");
    check(vpod_install_percent(VPOD_INSTALL_STAGING, 2000, 1000, 0) == 70, "percent is clamped");
    check(vpod_install_percent(VPOD_INSTALL_STAGING, 0, 0, 2000) == 5 + 5, "unknown size still advances with time");
    check(vpod_install_percent(VPOD_INSTALL_STAGING, 0, 0, 100000) == 60, "time-based staging is bounded");
    /* The percent never goes backwards across the phases. */
    int a = vpod_install_percent(VPOD_INSTALL_STAGING, 1000, 1000, 0);
    int b = vpod_install_percent(VPOD_INSTALL_STAGED, 0, 1000, 0);
    int c = vpod_install_percent(VPOD_INSTALL_APPLYING, 0, 1000, 0);
    int d = vpod_install_percent(VPOD_INSTALL_APPLYING, 0, 1000, 60000);
    int e = vpod_install_percent(VPOD_INSTALL_RESTARTING, 0, 1000, 0);
    int f = vpod_install_percent(VPOD_INSTALL_DONE, 0, 1000, 0);
    check(a == 70 && b == 72 && c == 75 && d == 90 && e == 95 && f == 100, "phase ladder 70/72/75/90/95/100");
    check(vpod_install_percent(VPOD_INSTALL_FAILED, 0, 0, 0) == -1, "failed state has no percent");
    check(vpod_install_percent(VPOD_INSTALL_IDLE, 0, 0, 0) == 0, "idle is 0%");

    char buf[160];
    vpod_install_label(VPOD_INSTALL_STAGING, "Doom", 0, 42, buf, sizeof buf);
    check(strstr(buf, "Installing Doom") && strstr(buf, "Downloading") && strstr(buf, "42%"),
          "staging label names the item, phase and percent");
    vpod_install_label(VPOD_INSTALL_APPLYING, "Doom", 0, 80, buf, sizeof buf);
    check(strstr(buf, "Installing Doom") && strstr(buf, "80%"), "applying label");
    vpod_install_label(VPOD_INSTALL_APPLYING, "Doom", 1, 80, buf, sizeof buf);
    check(strstr(buf, "Removing Doom") && strstr(buf, "80%"), "removal label");
    vpod_install_label(VPOD_INSTALL_RESTARTING, "Doom", 0, 95, buf, sizeof buf);
    check(strstr(buf, "Restarting vPod") && strstr(buf, "95%"), "restarting label");
    vpod_install_label(VPOD_INSTALL_DONE, "Doom", 0, 100, buf, sizeof buf);
    check(strstr(buf, "Installed Doom") != NULL, "done label");
    vpod_install_label(VPOD_INSTALL_FAILED, "Doom", 0, -1, buf, sizeof buf);
    check(strstr(buf, "Failed Doom") != NULL, "failed label");
    vpod_install_label(VPOD_INSTALL_STAGING, "Doom", 0, -1, buf, sizeof buf);
    check(strstr(buf, "42%") == NULL && strstr(buf, "Installing Doom") != NULL, "no percent when unknown");

    if (failures) { fprintf(stderr, "%d failure(s)\n", failures); return 1; }
    printf("test-install: PASS (numeric progress ladder and labels)\n");
    return 0;
}
