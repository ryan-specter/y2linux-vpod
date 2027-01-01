/* Checks the shared vPod calendar builder, validator and drive writer. */
#include "../vpod-calendar.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#ifdef _WIN32
#include <direct.h>
#define make_dir(p) _mkdir(p)
#else
#include <unistd.h>
#define make_dir(p) mkdir((p), 0755)
#endif

static int failures = 0;

static void check(int ok, const char *what) {
    if (!ok) {
        fprintf(stderr, "FAIL: %s\n", what);
        failures++;
    }
}

static int read_file(const char *path, char *buf, size_t cap) {
    FILE *f = fopen(path, "rb");
    if (!f) return -1;
    size_t n = fread(buf, 1, cap - 1, f);
    fclose(f);
    buf[n] = '\0';
    return (int)n;
}

static void write_file(const char *path, const char *text) {
    FILE *f = fopen(path, "wb");
    if (!f) return;
    fwrite(text, 1, strlen(text), f);
    fclose(f);
}

int main(void) {
    char err[256] = "";
    int events = 0;
    vpod_ics_t *b = vpod_ics_new();
    check(b != NULL, "builder new");
    check(vpod_ics_add_event(b, "ev-1@vpod", "Dentist; check-up, bring ID",
                             "Clinic", "Line one\nLine two", 1767261600,
                             1767265200, 0) == 0, "add timed event");
    check(vpod_ics_add_event(b, NULL, "Holiday", "", "", 1767225600,
                             1767312000, 1) == 0, "add all-day event");
    const char *ics = vpod_ics_text(b);
    check(ics && strstr(ics, "BEGIN:VCALENDAR\r\n") == ics, "calendar header");
    check(strstr(ics, "BEGIN:VEVENT\r\n") != NULL, "event present");
    check(strstr(ics, "SUMMARY:Dentist\\; check-up\\, bring ID") != NULL, "text escaped");
    check(strstr(ics, "DESCRIPTION:Line one\\nLine two") != NULL, "newline escaped");
    check(strstr(ics, "DTSTART:20260101T100000Z") != NULL, "UTC start");
    check(strstr(ics, "DTSTART;VALUE=DATE:20260101") != NULL, "all-day start");
    check(strstr(ics, "DTEND;VALUE=DATE:20260102") != NULL, "all-day end");
    check(vpod_ics_valid(ics, vpod_ics_size(b), &events, err, sizeof err) == 0, "builder output valid");
    check(events == 2, "two events counted");

    /* Every line is at most 75 octets (folded lines included). */
    size_t line_len = 0, max_line = 0;
    for (const char *p = ics; *p; p++) {
        if (*p == '\r') continue;
        if (*p == '\n') {
            if (line_len > max_line) max_line = line_len;
            line_len = 0;
        } else {
            line_len++;
        }
    }
    check(max_line <= 75, "lines folded to 75 octets");

    char dir[] = "/tmp/vpod-cal-test-XXXXXX";
#ifndef _WIN32
    char *root = mkdtemp(dir);
#else
    char *root = dir;
    make_dir(root);
#endif
    check(root != NULL, "temp dir");
    if (!root) return 1;

    check(vpod_ics_save(b, root, "vPod.ics", err, sizeof err) == 0, "save builder output");
    char path[512], buf[8192];
    snprintf(path, sizeof path, "%s/Calendars/vPod.ics", root);
    check(read_file(path, buf, sizeof buf) > 0, "saved file exists");
    check(strstr(buf, "DTSTART:20260101T100000Z") != NULL, "saved UTC start");
    check(vpod_ics_save(b, root, "wrong.txt", err, sizeof err) != 0, "reject non-ics name");
    check(vpod_ics_save(b, root, "../escape.ics", err, sizeof err) != 0, "reject path name");

    /* Import validates and keeps the picked file name. */
    snprintf(path, sizeof path, "%s/import-me.ics", root);
    write_file(path,
               "BEGIN:VCALENDAR\r\nVERSION:2.0\r\nPRODID:-//Test//EN\r\n"
               "BEGIN:VEVENT\r\nUID:x\r\nDTSTART:20260102T090000Z\r\n"
               "END:VEVENT\r\nEND:VCALENDAR\r\n");
    char saved[128] = "";
    check(vpod_calendar_import_file(root, path, saved, sizeof saved, err, sizeof err) == 0,
          "import valid ics");
    check(strcmp(saved, "import-me.ics") == 0, "import name kept");
    snprintf(path, sizeof path, "%s/Calendars/import-me.ics", root);
    check(read_file(path, buf, sizeof buf) > 0, "imported file exists");

    /* Invalid files are refused and leave the drive alone. */
    snprintf(path, sizeof path, "%s/not-cal.ics", root);
    write_file(path, "hello\n");
    check(vpod_calendar_import_file(root, path, saved, sizeof saved, err, sizeof err) != 0,
          "reject non-calendar text");
    snprintf(path, sizeof path, "%s/empty-cal.ics", root);
    write_file(path, "BEGIN:VCALENDAR\r\nEND:VCALENDAR\r\n");
    check(vpod_calendar_import_file(root, path, saved, sizeof saved, err, sizeof err) != 0,
          "reject calendar with no events");
    snprintf(path, sizeof path, "%s/calendar.txt", root);
    write_file(path, "BEGIN:VCALENDAR\r\nBEGIN:VEVENT\r\nEND:VEVENT\r\nEND:VCALENDAR\r\n");
    check(vpod_calendar_import_file(root, path, saved, sizeof saved, err, sizeof err) != 0,
          "reject non-ics ending");

    /* A zero-event builder refuses to save. */
    vpod_ics_t *empty = vpod_ics_new();
    check(vpod_ics_save(empty, root, "empty.ics", err, sizeof err) != 0, "refuse empty sync");
    vpod_ics_free(empty);
    vpod_ics_free(b);

    if (failures == 0) printf("PASS vpod-calendar\n");
    return failures ? 1 : 0;
}
