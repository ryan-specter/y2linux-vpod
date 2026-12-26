/* The Y2 USB data-host classification and the bridge start gate: see usb_role.h. */
#include "usb_role.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define USB_PRESENCE_DIR_DEFAULT "/sys/class/power_supply"

/* The supply directory is overridable so tests can feed usb_type and online
 * values from a temporary tree. */
static const char *power_supply_dir(void)
{
    const char *dir = getenv("PODIUM_POWER_SUPPLY_DIR");
    return dir && dir[0] ? dir : USB_PRESENCE_DIR_DEFAULT;
}

static void trim(char *s)
{
    char *p = s;
    size_t n;

    while (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n')
        p++;
    if (p != s)
        memmove(s, p, strlen(p) + 1);
    n = strlen(s);
    while (n && (s[n - 1] == ' ' || s[n - 1] == '\t' ||
                 s[n - 1] == '\r' || s[n - 1] == '\n'))
        s[--n] = 0;
}

int usb_role_host_from_type(const char *type)
{
    char buf[64], active[24], *open, *close;
    size_t n;

    if (!type)
        return 0;
    n = strlen(type);
    if (n >= sizeof buf)
        n = sizeof buf - 1;
    memcpy(buf, type, n);
    buf[n] = 0;
    trim(buf);
    /* power_supply's usb_type prints the active type in brackets followed by
     * the supported list: "[SDP] SDP DCP CDP BrickID".  Only the bracketed
     * value is the current source; a type that merely appears later in the
     * supported list is not. */
    open = strchr(buf, '[');
    if (open) {
        close = strchr(open + 1, ']');
        if (!close)
            return 0;
        n = (size_t)(close - open - 1);
        if (n >= sizeof active)
            n = sizeof active - 1;
        memcpy(active, open + 1, n);
        active[n] = 0;
        trim(active);
        return strcmp(active, "SDP") == 0 || strcmp(active, "CDP") == 0;
    }
    /* A bare token is accepted for simple writers and test fixtures. */
    return strcmp(buf, "SDP") == 0 || strcmp(buf, "CDP") == 0;
}

/* Whether a test has unplugged the cable without a hand on it:
 * PODIUM_USB_CABLE=0, or "0" in /run/podium/usb-cable-sim (the run-time
 * switch usb_bridge_cable() also honours). Returns 1 only for an explicit
 * "cable out"; a missing file or "1" leaves the real supply to decide. */
static int usb_cable_simulated_out(void)
{
    const char *sim = getenv("PODIUM_USB_CABLE");
    FILE *f;
    int c;

    if (sim && sim[0] == '0' && !sim[1])
        return 1;
    f = fopen("/run/podium/usb-cable-sim", "r");
    if (!f)
        return 0;
    c = fgetc(f);
    fclose(f);
    return c == '0';
}

int usb_bridge_host_attached(void)
{
    const char *sim = getenv("PODIUM_USB_HOST");
    char path[380], buf[32];
    FILE *f;
    int host = 0;

    if (sim && (sim[0] == '0' || sim[0] == '1') && !sim[1])
        return sim[0] == '1';
    /* A simulated unplug (the same switches usb_bridge_cable() reads) takes
     * the computer away with the supply. Without this the accessory stayed
     * withdrawn for a host the guest's power chip already said was gone. */
    if (usb_cable_simulated_out())
        return 0;
    /* A zero online bit means the cable is out, even if a stale type remained.
     * A missing online file leaves usb_type as the source of truth. */
    snprintf(path, sizeof path, "%s/y2-usb-presence/online", power_supply_dir());
    f = fopen(path, "r");
    if (f) {
        int online = 0;
        if (fgets(buf, sizeof buf, f)) {
            trim(buf);
            online = strcmp(buf, "1") == 0;
        }
        fclose(f);
        if (!online)
            return 0;
    }
    snprintf(path, sizeof path, "%s/y2-usb-presence/usb_type", power_supply_dir());
    f = fopen(path, "r");
    if (!f) {
        /* Fallback for kernels without y2-usb-presence (e.g. MT6572 Y1 Linux 3.4.5):
         * /sys/class/power_supply/usb/online is 1 for USB data hosts (SDP/CDP)
         * and 0 for wall chargers (which use ac/online). */
        snprintf(path, sizeof path, "%s/usb/online", power_supply_dir());
        f = fopen(path, "r");
        if (!f)
            return 0;
        if (fgets(buf, sizeof buf, f)) {
            trim(buf);
            host = strcmp(buf, "1") == 0;
        }
        fclose(f);
        return host;
    }
    if (fgets(buf, sizeof buf, f))
        host = usb_role_host_from_type(buf);
    fclose(f);
    return host;
}

int usb_bridge_role_start_allowed(int cable_present, int insert_allowed)
{
    /* DCP and APPLE_BRICK_ID keep the accessory presented and must never
     * start the guest bridge.  UNKNOWN and a missing usb_type are treated as
     * "not a data host" until the kernel classifies the source. */
    return cable_present && insert_allowed && usb_bridge_host_attached();
}
