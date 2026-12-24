/* The UARTC port model: the plan's B.1 and B.2 gates, run on the host.
 *
 * The contract a guest driver expects: a transmitted byte leaves the port, a
 * received byte waits in the FIFO and raises the line only while the guest has
 * enabled receive interrupts, a read of the receive register pops one byte,
 * the FIFO reports its depth, and a full FIFO drops the newest byte instead of
 * losing the oldest. */
#include "uartc.h"

#include <stdio.h>
#include <string.h>

static int fails;
static unsigned sink_bytes;
static uint8_t sink_last;

static void ok(int cond, const char *what)
{
    if (!cond) {
        printf("FAIL %s\n", what);
        fails++;
    }
}

static void sink(void *ctx, uint8_t b)
{
    (void)ctx;
    sink_bytes++;
    sink_last = b;
}

int main(void)
{
    unsigned i;
    /* What the guest's boot writes to the port, from live DRAM 0x08364a64:
     * ULCON 3 (8N1), UCON 0x405, UFCON 1 (FIFO on), UTRSTAT 0x170, UBRDIV 0x0c. */
    static const struct { unsigned off, val; } boot[] = {
        { UARTC_ULCON, 0x3 }, { UARTC_UCON, 0x405 }, { UARTC_UFCON, 0x1 },
        { UARTC_UTRSTAT, 0x170 }, { UARTC_UBRDIV, 0x0c },
    };

    uartc_reset();
    uartc_set_sink(0, sink, NULL);

    for (i = 0; i < sizeof boot / sizeof boot[0]; i++) {
        uartc_write(0, boot[i].off, boot[i].val);
    }
    ok(uartc_read(0, UARTC_ULCON) == 0x3, "the line control reads back");
    ok(uartc_read(0, UARTC_UCON) == 0x405, "the control register reads back");
    ok(uartc_read(0, UARTC_UFCON) == 0x1, "the FIFO control reads back");
    ok(uartc_read(0, UARTC_UBRDIV) == 0x0c, "the divisor reads back");
    ok((uartc_read(0, UARTC_UTRSTAT) & UARTC_UTRSTAT_TX_EMPTY) != 0,
       "the transmitter reports empty");

    /* A transmitted byte reaches the accessory. */
    uartc_write(0, UARTC_UTXH, 0xFF);
    uartc_write(0, UARTC_UTXH, 0x55);
    ok(sink_bytes == 2, "two transmitted bytes reached the sink");
    ok(sink_last == 0x55, "the sink saw the last byte");
    ok(uartc_tx_count(0) == 2, "the transmit count is the guest's own");

    /* Nothing waiting: no line, whatever the enable says. */
    ok(!uartc_irq(0), "no byte: no line");
    ok(!uartc_rx_ready(0), "no byte: not ready");

    /* The guest enables receive interrupts in interrupt mode, then a byte
     * arrives. That is the only combination that asserts the line: the mode
     * bits decide it, and UCON must have both the enable and mode 1. */
    uartc_write(0, UARTC_UCON, 0x1000 | 0x1);       /* RX int, mode 1 */
    ok(uartc_push(0, 0xA5), "the FIFO took the byte");
    ok(uartc_rx_ready(0), "the byte is ready");
    ok(uartc_irq(0), "byte + RX interrupt enabled: the line is asserted");
    ok((uartc_read(0, UARTC_UTRSTAT) & UARTC_UTRSTAT_RX_READY) != 0,
       "UTRSTAT reports the byte");
    ok((uartc_read(0, UARTC_UFSTAT) & 0xFu) == 1, "UFSTAT counts one byte");
    ok((uartc_read(0, UARTC_URXH) & 0xFF) == 0xA5, "URXH pops the byte");
    ok(!uartc_irq(0), "the read drops the line");
    ok(!uartc_rx_ready(0), "the read empties the FIFO");

    /* Polling mode: a byte waits but the line stays quiet. */
    uartc_write(0, UARTC_UCON, 0x1000);             /* RX int, mode 0 */
    uartc_push(0, 0x11);
    ok(!uartc_irq(0), "polling mode: no line");
    ok(uartc_rx_ready(0), "polling mode: the byte still waits");
    ok((uartc_read(0, UARTC_URXH) & 0xFF) == 0x11, "polling mode: read pops it");

    /* Interrupt mode but the enable cleared: quiet. */
    uartc_write(0, UARTC_UCON, 0x1);
    uartc_push(0, 0x22);
    ok(!uartc_irq(0), "receive enable clear: no line");
    uartc_write(0, UARTC_UCON, 0x1000 | 0x1);
    ok(uartc_irq(0), "receive enable set: the waiting byte asserts it");

    /* A full FIFO drops the newest byte and says so; the oldest survives. */
    uartc_reset();
    uartc_set_sink(0, sink, NULL);
    for (i = 0; i < UARTC_FIFO_DEPTH; i++) {
        ok(uartc_push(0, (uint8_t)i), "the FIFO takes a byte up to its depth");
    }
    ok(!uartc_push(0, 0xEE), "the full FIFO refuses the newest byte");
    ok(uartc_rx_dropped(0) == 1, "the dropped byte is counted");
    ok((uartc_read(0, UARTC_UFSTAT) & (1u << 14)) != 0, "UFSTAT says full");
    ok((uartc_read(0, UARTC_URXH) & 0xFF) == 0, "the oldest byte is first");

    /* The FIFO reset bit empties it; the guest's own bring-up uses it. */
    uartc_write(0, UARTC_UFCON, UARTC_UFCON_RX_RST);
    ok(!uartc_rx_ready(0), "the FIFO reset empties the receive queue");

    /* Ports are separate: a byte on port 1 is not port 0's. */
    uartc_push(1, 0x77);
    ok(!uartc_rx_ready(0), "port 0 is not port 1");
    ok((uartc_read(1, UARTC_URXH) & 0xFF) == 0x77, "port 1 has its own byte");

    /* Wait for W1C clear vs read-only TX empty bits: writing all ones clears
     * the latched IRQ status bits (0x178) while read-only bits never latch. */
    uartc_write(0, UARTC_UTRSTAT, 0xFFFFFFFF);
    ok((uartc_read(0, UARTC_UTRSTAT) & 0xFFFFFFFF) != 0xFFFFFFFF,
       "UTRSTAT is not arbitrary");

    uartc_write(0, UARTC_UCON, 0x1000 | 0x1);
    ok(uartc_push(0, 0x5Au), "push sets RX IRQ status");
    ok((uartc_read(0, UARTC_UTRSTAT) & UARTC_UTRSTAT_RX_INT) != 0,
       "UTRSTAT reports RX_INT after push");
    ok(uartc_irq(0), "RX_INT drives IRQ line");
    uartc_write(0, UARTC_UTRSTAT, UARTC_UTRSTAT_RX_INT | UARTC_UTRSTAT_RX_TOUT);
    ok((uartc_read(0, UARTC_UTRSTAT) & (UARTC_UTRSTAT_RX_INT | UARTC_UTRSTAT_RX_TOUT)) == 0,
       "W1C clears latched IRQ bits");
    ok(!uartc_irq(0), "W1C clears IRQ line while byte stays in FIFO");
    ok((uartc_read(0, UARTC_URXH) & 0xFF) == 0x5Au, "buffered byte survives W1C");
    uartc_write(0, UARTC_UFCON, UARTC_UFCON_ENABLE | UARTC_UFCON_RX_RST | UARTC_UFCON_TX_RST);
    ok((uartc_read(0, UARTC_UFCON) & (UARTC_UFCON_RX_RST | UARTC_UFCON_TX_RST)) == 0,
       "UFCON reset bits self-clear");
    uartc_write(0, UARTC_UTXH, 0x3Cu);
    ok((uartc_read(0, UARTC_UTXH) & 0xFF) == 0x3Cu, "UTXH reads back last_tx");

    /* >16 B multi-chunk RX FIFO drain/refill: refilling when !uartc_rx_full(0)
     * must deliver a 26-byte packet cleanly across URXH reads with 0 drops. */
    {
        uint8_t pkt[26], out[26];
        unsigned pushed = 0, got = 0;

        uartc_reset();
        for (unsigned i = 0; i < sizeof pkt; i++)
            pkt[i] = (uint8_t)(0xA0u + i);
        while (!uartc_rx_full(0) && pushed < sizeof pkt)
            ok(uartc_push(0, pkt[pushed++]) == 1, "chunk 1 push succeeds");
        ok(uartc_rx_full(0) == 1 && pushed == 16u, "FIFO reports full at 16 B");
        ok(uartc_push(0, 0xEEu) == 0, "push beyond 16 B is rejected when full");
        while (uartc_rx_ready(0)) {
            out[got++] = (uint8_t)(uartc_read(0, UARTC_URXH) & 0xFFu);
            while (!uartc_rx_full(0) && pushed < sizeof pkt)
                ok(uartc_push(0, pkt[pushed++]) == 1, "URXH refill push succeeds");
        }
        ok(got == sizeof pkt && memcmp(pkt, out, sizeof pkt) == 0,
           "26 B packet streams across 16 B FIFO without losing byte 17");
    }

    if (fails) {
        printf("test-uartc: FAIL %d check(s)\n", fails);
        return 1;
    }
    printf("test-uartc: PASS all checks, port 0 carries the accessory\n");
    return 0;
}
