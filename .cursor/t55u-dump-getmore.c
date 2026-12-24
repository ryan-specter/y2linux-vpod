/* Dump Iridium Get More rows using the same menu_build the player uses.
 * Paths match the packaged player: /usr/bin/iridium-install and
 * /data/podium/guest/classic/reprise.bin. */
#define main conduit_main
#include "podium-conduit.c"
#undef main

int main(void)
{
    experience_load();
    printf("xp_systems=%s xp_single=%s\n", xp_systems, xp_single);
    printf("iridium-install=%d reprise.bin=%d osos=%d package_has_reprise=%d package_has_osos=%d\n",
           access("/usr/bin/iridium-install", X_OK) == 0,
           access("/data/podium/guest/classic/reprise.bin", R_OK) == 0,
           access("/data/podium/guest/classic/osos-2.0.5.body", R_OK) == 0,
           package_has_reprise(), package_has_osos());
    struct menu m;
    memset(&m, 0, sizeof m);
    menu_build(&m, SCREEN_TOOLS);
    printf("Get More rows (%d):\n", m.n);
    for (int i = 0; i < m.n; i++)
        printf("  %s\n", m.rows[i].label);
    menu_build(&m, SCREEN_HOME);
    printf("Home rows (%d):\n", m.n);
    for (int i = 0; i < m.n; i++)
        printf("  %s\n", m.rows[i].label);
    return 0;
}
