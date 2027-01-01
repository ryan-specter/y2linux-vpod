/* vPod calendar helper: see vpod-calendar.h. Portable C99. */
#include "vpod-calendar.h"

#include <ctype.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/types.h>

#ifdef _WIN32
#include <direct.h>
#define vpod_mkdir(p) _mkdir(p)
#define vpod_stat _stat
#define strcasecmp _stricmp
#define strncasecmp _strnicmp
#else
#include <strings.h>
#include <unistd.h>
#define vpod_mkdir(p) mkdir((p), 0755)
#define vpod_stat stat
#endif

#define MAX_ICS_BYTES (8u * 1024u * 1024u)
#define MAX_NAME 120

struct vpod_ics {
    char *data;
    size_t len;
    size_t cap;
    int failed;
    int events;
    int closed;
};

static void set_err(char *err, size_t cap, const char *msg) {
    if (err && cap) snprintf(err, cap, "%s", msg ? msg : "calendar error");
}

static int fail(char *err, size_t cap, const char *msg) {
    set_err(err, cap, msg);
    return -1;
}

static int grow(vpod_ics_t *b, size_t need) {
    if (b->failed) return -1;
    if (b->len + need + 1 <= b->cap) return 0;
    size_t want = b->cap ? b->cap : 1024;
    while (want < b->len + need + 1) want *= 2;
    char *p = (char *)realloc(b->data, want);
    if (!p) {
        b->failed = 1;
        return -1;
    }
    b->data = p;
    b->cap = want;
    return 0;
}

static int put_bytes(vpod_ics_t *b, const char *s, size_t n) {
    if (grow(b, n) != 0) return -1;
    memcpy(b->data + b->len, s, n);
    b->len += n;
    b->data[b->len] = '\0';
    return 0;
}

static int put_str(vpod_ics_t *b, const char *s) {
    return put_bytes(b, s, strlen(s));
}

/* Append one content line, folded at 73 octets without splitting UTF-8. */
static int put_line(vpod_ics_t *b, const char *name, const char *value) {
    const char *src = value ? value : "";
    if (put_str(b, name) != 0 || put_str(b, ":") != 0) return -1;
    size_t col = strlen(name) + 1;
    size_t left = strlen(src);
    while (left > 0) {
        size_t room = 74 - col;
        if (room == 0) {
            if (put_str(b, "\r\n ") != 0) return -1;
            col = 1;
            room = 73;
        }
        size_t take = left < room ? left : room;
        if (take < left) {
            while (take > 1 && ((unsigned char)src[take] & 0xC0) == 0x80) take--;
        }
        if (put_bytes(b, src, take) != 0) return -1;
        src += take;
        left -= take;
        col += take;
    }
    return put_str(b, "\r\n");
}

/* Escape iCalendar TEXT: backslash, semicolon, comma and newlines. */
static char *text_escape(const char *in) {
    if (!in) in = "";
    size_t n = strlen(in);
    char *out = (char *)malloc(n * 2 + 1);
    if (!out) return NULL;
    char *p = out;
    for (size_t i = 0; i < n; i++) {
        char c = in[i];
        if (c == '\\' || c == ';' || c == ',') {
            *p++ = '\\';
            *p++ = c;
        } else if (c == '\r' || c == '\n') {
            if (c == '\r' && i + 1 < n && in[i + 1] == '\n') i++;
            *p++ = '\\';
            *p++ = 'n';
        } else {
            *p++ = c;
        }
    }
    *p = '\0';
    return out;
}

static void utc_parts(time_t t, struct tm *out) {
#ifdef _WIN32
    gmtime_s(out, &t);
#else
    gmtime_r(&t, out);
#endif
}

static void stamp_utc(time_t t, char out[32]) {
    struct tm tm;
    utc_parts(t, &tm);
    snprintf(out, 32, "%04d%02d%02dT%02d%02d%02dZ",
             tm.tm_year + 1900, tm.tm_mon + 1, tm.tm_mday,
             tm.tm_hour, tm.tm_min, tm.tm_sec);
}

static void stamp_date(time_t t, char out[16]) {
    struct tm tm;
    utc_parts(t, &tm);
    snprintf(out, 16, "%04d%02d%02d",
             tm.tm_year + 1900, tm.tm_mon + 1, tm.tm_mday);
}

vpod_ics_t *vpod_ics_new(void) {
    vpod_ics_t *b = (vpod_ics_t *)calloc(1, sizeof *b);
    if (!b) return NULL;
    if (put_str(b, "BEGIN:VCALENDAR\r\nVERSION:2.0\r\n"
                   "PRODID:-//vPod//Calendar Sync//EN\r\n"
                   "CALSCALE:GREGORIAN\r\n") != 0) {
        vpod_ics_free(b);
        return NULL;
    }
    return b;
}

void vpod_ics_free(vpod_ics_t *b) {
    if (!b) return;
    free(b->data);
    free(b);
}

static int finalize(vpod_ics_t *b) {
    if (b && !b->failed && !b->closed) {
        if (put_line(b, "END", "VCALENDAR") != 0) return -1;
        b->closed = 1;
    }
    return (b && !b->failed) ? 0 : -1;
}

int vpod_ics_add_event(vpod_ics_t *b, const char *uid, const char *summary,
                       const char *location, const char *description,
                       time_t start, time_t end, int all_day) {
    if (!b || b->failed || b->closed) return -1;
    char *esum = text_escape(summary);
    char *eloc = text_escape(location);
    char *edesc = text_escape(description);
    if (!esum || !eloc || !edesc) {
        free(esum); free(eloc); free(edesc);
        b->failed = 1;
        return -1;
    }
    char stamp[32], sstart[32], send[32];
    stamp_utc(time(NULL), stamp);
    if (all_day) {
        if (end <= start) end = start + 86400;
        stamp_date(start, sstart);
        stamp_date(end, send);
    } else {
        if (end <= start) end = start + 3600;
        stamp_utc(start, sstart);
        stamp_utc(end, send);
    }
    char uidbuf[160];
    if (uid && *uid) {
        char *euid = text_escape(uid);
        if (!euid) {
            free(esum); free(eloc); free(edesc);
            b->failed = 1;
            return -1;
        }
        snprintf(uidbuf, sizeof uidbuf, "%s", euid);
        free(euid);
    } else {
        snprintf(uidbuf, sizeof uidbuf, "vpod-%ld-%d@vpod", (long)start, b->events + 1);
    }
    int rc = 0;
    if (put_line(b, "BEGIN", "VEVENT") != 0
            || put_line(b, "UID", uidbuf) != 0
            || put_line(b, "DTSTAMP", stamp) != 0) rc = -1;
    if (rc == 0) {
        if (all_day) {
            if (put_line(b, "DTSTART;VALUE=DATE", sstart) != 0
                    || put_line(b, "DTEND;VALUE=DATE", send) != 0) rc = -1;
        } else {
            if (put_line(b, "DTSTART", sstart) != 0
                    || put_line(b, "DTEND", send) != 0) rc = -1;
        }
    }
    if (rc == 0 && summary && *summary) {
        if (put_line(b, "SUMMARY", esum) != 0) rc = -1;
    }
    if (rc == 0 && location && *location) {
        if (put_line(b, "LOCATION", eloc) != 0) rc = -1;
    }
    if (rc == 0 && description && *description) {
        if (put_line(b, "DESCRIPTION", edesc) != 0) rc = -1;
    }
    if (rc == 0 && put_line(b, "END", "VEVENT") != 0) rc = -1;
    free(esum); free(eloc); free(edesc);
    if (rc != 0) {
        b->failed = 1;
        return -1;
    }
    b->events++;
    return 0;
}

size_t vpod_ics_size(vpod_ics_t *b) {
    if (!b || finalize(b) != 0) return 0;
    return b->len;
}

const char *vpod_ics_text(vpod_ics_t *b) {
    if (!b || finalize(b) != 0) return NULL;
    return b->data;
}

int vpod_ics_valid(const char *data, size_t len, int *events,
                   char *err, size_t errcap) {
    if (events) *events = 0;
    if (!data || len == 0) return fail(err, errcap, "The calendar file is empty.");
    if (len > MAX_ICS_BYTES) return fail(err, errcap, "The calendar file is too large.");
    if (memchr(data, '\0', len)) return fail(err, errcap, "The calendar file is not text.");
    int in_cal = 0, saw_cal = 0, saw_end = 0, count = 0;
    size_t pos = 0;
    while (pos < len) {
        size_t end = pos;
        while (end < len && data[end] != '\n') end++;
        size_t n = end - pos;
        if (n > 0 && data[pos + n - 1] == '\r') n--;
        if (n > 0 && data[pos] != ' ' && data[pos] != '\t') {
            char line[128];
            size_t copy = n < sizeof(line) - 1 ? n : sizeof(line) - 1;
            memcpy(line, data + pos, copy);
            line[copy] = '\0';
            if (!strncasecmp(line, "BEGIN:VCALENDAR", 15) && copy == 15) {
                in_cal = 1;
                saw_cal = 1;
            } else if (!strncasecmp(line, "END:VCALENDAR", 13) && copy == 13) {
                if (!in_cal) return fail(err, errcap, "The calendar file is malformed.");
                in_cal = 0;
                saw_end = 1;
            } else if (in_cal && copy == 12 && !strncasecmp(line, "BEGIN:VEVENT", 12)) {
                count++;
            } else if (in_cal && copy == 11 && !strncasecmp(line, "BEGIN:VTODO", 11)) {
                count++;
            }
        }
        pos = end + 1;
    }
    if (!saw_cal || !saw_end) return fail(err, errcap, "That file is not an iCalendar (.ics) file.");
    if (count == 0) return fail(err, errcap, "The calendar file has no events.");
    if (events) *events = count;
    return 0;
}

static int ends_with_ics(const char *s) {
    size_t n = strlen(s);
    return n >= 4 && !strcasecmp(s + n - 4, ".ics");
}

static int calendar_name(const char *path, char *out, size_t cap,
                         char *err, size_t errcap) {
    const char *base = path;
    for (const char *p = path; *p; p++) {
        if (*p == '/' || *p == '\\') base = p + 1;
    }
    if (!*base) return fail(err, errcap, "Choose an .ics calendar file.");
    if (!ends_with_ics(base)) return fail(err, errcap, "Choose a calendar file that ends in .ics.");
    if (strlen(base) >= MAX_NAME) return fail(err, errcap, "That calendar file name is too long.");
    if (base[0] == '.') return fail(err, errcap, "That calendar file name cannot start with a dot.");
    size_t o = 0;
    for (const char *p = base; *p && o + 1 < cap; p++) {
        unsigned char c = (unsigned char)*p;
        if (isalnum(c) || c == ' ' || c == '.' || c == '-' || c == '_' ||
                c == '(' || c == ')' || c == '&' || c == '\'') {
            out[o++] = (char)c;
        } else {
            out[o++] = '_';
        }
    }
    out[o] = '\0';
    if (!ends_with_ics(out)) return fail(err, errcap, "Choose a calendar file that ends in .ics.");
    return 0;
}

static int ensure_calendars(const char *drive_dir, char *dir, size_t cap,
                            char *err, size_t errcap) {
    if (!drive_dir || !*drive_dir) return fail(err, errcap, "The vPod drive folder is not set.");
#ifdef _WIN32
    struct _stat st;
#else
    struct stat st;
#endif
    if (vpod_stat(drive_dir, &st) != 0 || !(st.st_mode & S_IFDIR))
        return fail(err, errcap, "The vPod drive folder is not there.");
    if (snprintf(dir, cap, "%s/Calendars", drive_dir) >= (int)cap)
        return fail(err, errcap, "The vPod drive path is too long.");
    if (vpod_stat(dir, &st) != 0) {
        if (vpod_mkdir(dir) != 0 && errno != EEXIST)
            return fail(err, errcap, "Cannot create the Calendars folder on the drive.");
    }
    if (vpod_stat(dir, &st) != 0 || !(st.st_mode & S_IFDIR))
        return fail(err, errcap, "The Calendars folder on the drive is not a folder.");
    return 0;
}

int vpod_calendar_save_text(const char *drive_dir, const char *name,
                            const char *data, size_t len,
                            char *err, size_t errcap) {
    int events = 0;
    if (vpod_ics_valid(data, len, &events, err, errcap) != 0) return -1;
    char safe[MAX_NAME + 1];
    /* Accept a plain file name for saving, not a path. */
    if (strchr(name, '/') || strchr(name, '\\'))
        return fail(err, errcap, "The calendar file name cannot contain a folder.");
    if (calendar_name(name, safe, sizeof safe, err, errcap) != 0) return -1;
    char dir[4096];
    if (ensure_calendars(drive_dir, dir, sizeof dir, err, errcap) != 0) return -1;
    char out[4300], tmp[4300];
    if (snprintf(out, sizeof out, "%s/%s", dir, safe) >= (int)sizeof out
            || snprintf(tmp, sizeof tmp, "%s/%s.new", dir, safe) >= (int)sizeof tmp)
        return fail(err, errcap, "The calendar file path is too long.");
    FILE *f = fopen(tmp, "wb");
    if (!f) return fail(err, errcap, "Cannot write the calendar to the vPod drive.");
    int ok = fwrite(data, 1, len, f) == len;
    if (fflush(f) != 0) ok = 0;
    if (fclose(f) != 0) ok = 0;
    if (!ok) {
        remove(tmp);
        return fail(err, errcap, "Could not finish writing the calendar file.");
    }
#ifdef _WIN32
    remove(out);
#endif
    if (rename(tmp, out) != 0) {
        remove(tmp);
        return fail(err, errcap, "Cannot put the calendar file on the vPod drive.");
    }
    return 0;
}

int vpod_ics_save(vpod_ics_t *b, const char *drive_dir, const char *name,
                  char *err, size_t errcap) {
    if (!b || finalize(b) != 0 || !b->data)
        return fail(err, errcap, "Could not prepare the calendar.");
    if (b->events == 0)
        return fail(err, errcap, "No events were found to sync.");
    return vpod_calendar_save_text(drive_dir, name, b->data, b->len, err, errcap);
}

int vpod_calendar_import_file(const char *drive_dir, const char *source_path,
                              char *saved_name, size_t saved_cap,
                              char *err, size_t errcap) {
    if (!source_path || !*source_path)
        return fail(err, errcap, "Choose an .ics calendar file.");
    FILE *f = fopen(source_path, "rb");
    if (!f) return fail(err, errcap, "Cannot open that calendar file.");
    if (fseek(f, 0, SEEK_END) != 0) {
        fclose(f);
        return fail(err, errcap, "Cannot read that calendar file.");
    }
    long sz = ftell(f);
    if (sz < 0 || (unsigned long)sz > MAX_ICS_BYTES) {
        fclose(f);
        return fail(err, errcap, sz < 0 ? "Cannot read that calendar file."
                                        : "The calendar file is too large.");
    }
    rewind(f);
    char *data = (char *)malloc((size_t)sz + 1);
    if (!data) {
        fclose(f);
        return fail(err, errcap, "Not enough memory for that calendar file.");
    }
    size_t got = fread(data, 1, (size_t)sz, f);
    fclose(f);
    if (got != (size_t)sz) {
        free(data);
        return fail(err, errcap, "Cannot read that calendar file.");
    }
    int events = 0;
    if (vpod_ics_valid(data, got, &events, err, errcap) != 0) {
        free(data);
        return -1;
    }
    char safe[MAX_NAME + 1];
    if (calendar_name(source_path, safe, sizeof safe, err, errcap) != 0) {
        free(data);
        return -1;
    }
    int rc = vpod_calendar_save_text(drive_dir, safe, data, got, err, errcap);
    free(data);
    if (rc != 0) return rc;
    if (saved_name && saved_cap) snprintf(saved_name, saved_cap, "%s", safe);
    return 0;
}
