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
    assert(sizeof(struct hwprobe_trace_hdr) == 28u);
    assert((HWPROBE_TRACE_SEGS & (HWPROBE_TRACE_SEGS - 1u)) == 0u);
    assert(sizeof(struct hwprobe_event) == 24u);
    assert(HWPROBE_DEFAULT_MASK & (1u << HWPROBE_EV_DRAW));

    /* A commit must not move a cursor another consumer already advanced. */
    uint32_t rd = 4;
    assert(hwprobe_commit_read(&rd, 4, 9) == 1);
    assert(rd == 9);
    rd = 6;
    assert(hwprobe_commit_read(&rd, 4, 9) == 0);
    assert(rd == 6);

    /* A CLEAR_RING generation change also refuses the stale commit. */
    rd = 4;
    assert(hwprobe_commit_read_gen(&rd, 4, 9, 1, 1) == 1);
    assert(rd == 9);
    rd = 4;
    assert(hwprobe_commit_read_gen(&rd, 4, 9, 2, 1) == 0);
    assert(rd == 4);
}

int main(void) {
    test_wire_sizes_fit_ep0_dma();
    test_ring_push_drain_wrap();
    printf("hwprobe proto tests: PASS\n");
    return 0;
}
