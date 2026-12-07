/* SPDX-License-Identifier: GPL-3.0-only */
/* Host unit tests for hwprobe_proto.h ring buffer and framing invariants. */

#include "hwprobe_proto.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

static void test_ring_push_drain_wrap(void) {
    struct hwprobe_event ring[HWPROBE_RING_CAP];
    struct hwprobe_event out[4];
    uint32_t wr = 0, rd = 0, dropped = 0;

    memset(ring, 0, sizeof ring);
    assert(hwprobe_ring_used(wr, rd) == 0u);

    for (uint32_t i = 0; i < HWPROBE_RING_CAP + 7u; i++) {
        assert(hwprobe_push_event(ring, &wr, &rd, &dropped,
                                  100u + i, (uint16_t)(i & 7u), 0x12u,
                                  i, i + 1u, i + 2u, i + 3u));
    }
    assert(dropped == 7u);
    assert(hwprobe_ring_used(wr, rd) == HWPROBE_RING_CAP);

    uint32_t got = hwprobe_drain_events(ring, wr, &rd, out, 2u);
    assert(got == 2u);
    assert(out[0].ts_us == 107u);
    assert(out[0].a0 == 7u);
    assert(out[1].ts_us == 108u);
    assert(out[1].a0 == 8u);
    assert(hwprobe_ring_used(wr, rd) == HWPROBE_RING_CAP - 2u);

    /* Drain remaining capacity and confirm empty. */
    uint32_t total = got;
    while ((got = hwprobe_drain_events(ring, wr, &rd, out, 4u)) > 0u) {
        total += got;
    }
    assert(total == HWPROBE_RING_CAP);
    assert(hwprobe_ring_used(wr, rd) == 0u);
}

static void test_wire_sizes_fit_ep0_dma(void) {
    assert(sizeof(struct hwprobe_info) == 44u);
    assert(2u * sizeof(struct hwprobe_event) == 48u);
    assert(sizeof(struct hwprobe_snap_hdr) == 44u);
    assert(sizeof(struct hwprobe_snap_blk) == 8u);
    assert(sizeof(struct hwprobe_trace_hdr) == 20u);
}

int main(void) {
    test_wire_sizes_fit_ep0_dma();
    test_ring_push_drain_wrap();
    printf("hwprobe proto tests: PASS\n");
    return 0;
}
