#include "iridium-wheel-pad.h"
#include <stdio.h>
int main(void) {
    struct iwp_follow f; struct iwp_events e; long long t = 1000;
    int masks[] = {1<<4, 1<<5, 1<<4, 1<<5, 1<<6, 1<<5};
    iwp_prepare(&f);
    for (unsigned i = 0; i < sizeof masks / sizeof *masks; i++) {
        int pos = iwp_position(masks[i]);
        int changed = iwp_read(&f, pos, t, &e);
        printf("mask=%04x pos=%2d changed=%d down=%d rows=%+d lift=%d touchpos=%d\n",
               masks[i], pos, changed, e.down, e.rows, e.lift, e.pos);
        t += 80;
    }
    return 0;
}
