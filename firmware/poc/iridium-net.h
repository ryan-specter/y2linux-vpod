/* Whether the player can reach the network: the platform's own state file
 * says Online (the same source its clock service uses), or the radio has
 * joined a Wi-Fi network. Header-only, so every front end asks the same way
 * before it offers something that needs the internet. */
#ifndef IRIDIUM_NET_H
#define IRIDIUM_NET_H

#include <stdio.h>
#include <string.h>

static __attribute__((unused)) int iridium_online(void)
{
    char buf[4096];
    size_t n = 0;
    FILE *f = fopen("/run/y2/network.json", "re");
    if (f) {
        n = fread(buf, 1, sizeof buf - 1, f);
        fclose(f);
        buf[n] = 0;
        char *s = strstr(buf, "\"state\"");
        if (s && strstr(s, "Online"))
            return 1;
    }
    f = popen("/usr/bin/podium-radio-ctl wifi-state 2>/dev/null", "r");
    if (!f)
        return 0;
    n = fread(buf, 1, sizeof buf - 1, f);
    pclose(f);
    buf[n] = 0;
    return strstr(buf, "COMPLETED") != NULL;
}

#endif
