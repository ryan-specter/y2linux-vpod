/* vPod calendar helper: builds and validates iCalendar (.ics) files for the
 * iPod Classic Calendars folder, shared by C hosts and language bridges. */
#ifndef VPOD_CALENDAR_H
#define VPOD_CALENDAR_H

#include <stddef.h>
#include <time.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Opaque iCalendar builder. vpod_ics_new() starts a VCALENDAR; add events,
 * then save it with vpod_ics_save() and free it. */
typedef struct vpod_ics vpod_ics_t;

vpod_ics_t *vpod_ics_new(void);
void vpod_ics_free(vpod_ics_t *b);

/* Add a VEVENT. start/end are UTC epoch seconds. all_day 1 writes DATE
 * values (caller passes UTC midnight; end is exclusive). uid may be NULL.
 * Returns 0, or -1 if the builder is out of memory. */
int vpod_ics_add_event(vpod_ics_t *b, const char *uid, const char *summary,
                       const char *location, const char *description,
                       time_t start, time_t end, int all_day);

/* Finished text and size (NUL-terminated). NULL/0 when out of memory. */
const char *vpod_ics_text(vpod_ics_t *b);
size_t vpod_ics_size(vpod_ics_t *b);

/* Validate iCalendar text: one VCALENDAR with at least one VEVENT or VTODO.
 * events receives the count when non-NULL. Returns 0, or -1 with err. */
int vpod_ics_valid(const char *data, size_t len, int *events,
                   char *err, size_t errcap);

/* Write validated .ics data to <drive_dir>/Calendars/<name> (atomically).
 * name is sanitized; it must end in .ics. Returns 0, or -1 with err. */
int vpod_calendar_save_text(const char *drive_dir, const char *name,
                            const char *data, size_t len,
                            char *err, size_t errcap);

/* Write the builder's calendar to <drive_dir>/Calendars/<name>. */
int vpod_ics_save(vpod_ics_t *b, const char *drive_dir, const char *name,
                  char *err, size_t errcap);

/* Copy a local .ics file to <drive_dir>/Calendars/<source basename> after
 * validation. saved_name (optional) receives the final file name. */
int vpod_calendar_import_file(const char *drive_dir, const char *source_path,
                              char *saved_name, size_t saved_cap,
                              char *err, size_t errcap);

/* The synced calendar file name used by every vPod host. */
#define VPOD_CALENDAR_SYNCED_NAME "vPod.ics"

#ifdef __cplusplus
}
#endif

#endif /* VPOD_CALENDAR_H */
