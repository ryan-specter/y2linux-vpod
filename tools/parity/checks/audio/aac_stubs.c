/* Stubs for the runner services the native AAC decode test does not use.
 * firmware/poc/tests/test-aac-songs.c includes firmware/runner/s5l8702.c
 * directly and only drives the DSP decoder; linking with -ffunction-sections
 * -Wl,-dead_strip leaves these three symbols unresolved, nothing else. */
#include <stdint.h>

int g_dev_replay;

void frameout_event(uint32_t kind, uint32_t value)
{
    (void)kind;
    (void)value;
}

void frameout_state(uint32_t kind, uint32_t value)
{
    (void)kind;
    (void)value;
}
