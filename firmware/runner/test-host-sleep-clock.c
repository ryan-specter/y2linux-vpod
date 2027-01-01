/* Check that a non-native host does not count a sleep twice. */
#include "cpu.c"
#include <assert.h>

int main(void) {
    g_frozen_at = 0;
    g_credit_ns = 0;
    g_stolen_ns = 0;
    uint64_t before = cpu_guest_time_us();
    usleep(20000);
    uint64_t elapsed = cpu_guest_time_us() - before;
    guest_time_advance(elapsed * 1000u);
    assert(g_stolen_ns == 0);
    assert(catch_up(2000000u) == 0);
    uint64_t advanced = cpu_guest_time_us() - before;
    assert(advanced >= elapsed && advanced < elapsed + 10000u);

    /* Inside a frozen native handler, idle time still has to be credited. */
    g_frozen_at = host_now_ns();
    g_credit_ns = g_frozen_at;
    g_stolen_ns = 50000000u;
    guest_time_advance(1000000u);
    assert(g_stolen_ns == 49000000u);
    assert(catch_up(1000000u) == 1000000u);
    assert(g_stolen_ns == 48000000u);
    puts("host sleep clock: PASS");
    return 0;
}
