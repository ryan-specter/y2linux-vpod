/* The S5L8702's UARTC block, port 0 as hardware.
 *
 * The Classic's 30-pin connector carries this port (0x3CC00000, one of four
 * 0x4000 apart) and Rockbox's s5l8702 driver and the retail boot both program
 * the same register set: line control at +0x00, control at +0x04, FIFO control
 * at +0x08, modem control at +0x0C, transmit/receive status at +0x10, receive
 * error status at +0x14, FIFO status at +0x18, modem status at +0x1C, transmit
 * holding at +0x20, receive holding at +0x24, baud divisor at +0x28, and the
 * autobaud and fine-tune registers above them.
 *
 * This is a model, not a register file: a transmitted byte leaves for the
 * accessory, a received byte waits in a 16-deep FIFO, and the port asks for
 * its interrupt line (VIC0 24) only while the guest has enabled receive
 * interrupts and a byte is waiting. A read of the receive register pops the
 * byte; a byte the guest never reads is dropped after the FIFO fills, which is
 * what the part does.
 *
 * Port 0 is the accessory link. Ports 1-3 are modelled the same way so that a
 * guest which programs the debug port's second channel does not read a window
 * the machine lacks; nothing is attached to them.
 */
#ifndef UARTC_H
#define UARTC_H

#include <stdint.h>

#define UARTC_PORTS        4
#define UARTC_PORT_STRIDE  0x4000u
#define UARTC_WINDOW       0x10000u
#define UARTC_FIFO_DEPTH   16

/* Register offsets, in bytes. */
#define UARTC_ULCON    0x00u
#define UARTC_UCON     0x04u
#define UARTC_UFCON    0x08u
#define UARTC_UMCON    0x0Cu
#define UARTC_UTRSTAT  0x10u
#define UARTC_UERSTAT  0x14u
#define UARTC_UFSTAT   0x18u
#define UARTC_UMSTAT   0x1Cu
#define UARTC_UTXH     0x20u
#define UARTC_URXH     0x24u
#define UARTC_UBRDIV   0x28u
#define UARTC_UABRCNT  0x2Cu
#define UARTC_UABRSTAT 0x30u
#define UARTC_UBRCONTX 0x34u
#define UARTC_UBRCONRX 0x38u

/* UCON: the receive mode and the interrupt enables that decide the line. */
#define UARTC_UCON_RX_MODE(v)   ((v) & 0x3u)
#define UARTC_UCON_RX_INT       (1u << 12)
#define UARTC_UCON_RX_TOUT_EN   (1u << 7)

/* UTRSTAT. */
#define UARTC_UTRSTAT_RX_READY  (1u << 0)
#define UARTC_UTRSTAT_TX_EMPTY  (1u << 1)
#define UARTC_UTRSTAT_TX_SHIFTER_EMPTY (1u << 2)
#define UARTC_UTRSTAT_RX_TOUT   (1u << 3)
#define UARTC_UTRSTAT_RX_INT    (1u << 4)
#define UARTC_UTRSTAT_TX_INT    (1u << 5)
#define UARTC_UTRSTAT_ERR_INT   (1u << 6)
#define UARTC_UTRSTAT_ABR_INT   (1u << 8)
#define UARTC_UTRSTAT_IRQ_MASK  0x178u

/* UFCON: FIFO enable and the two resets. */
#define UARTC_UFCON_ENABLE      (1u << 0)
#define UARTC_UFCON_RX_RST      (1u << 1)
#define UARTC_UFCON_TX_RST      (1u << 2)

/* The sink for transmitted bytes: the accessory's receive input. Called from
 * uartc_write() with the machine's own context. */
typedef void (*uartc_sink)(void *ctx, uint8_t byte);

void uartc_reset(void);

/* Attach the byte sink of one port (NULL detaches it). */
void uartc_set_sink(int port, uartc_sink sink, void *ctx);

/* The guest's access. `off` is the byte offset inside the port's 0x100 page. */
uint32_t uartc_read(int port, unsigned off);
void uartc_write(int port, unsigned off, uint32_t v);

/* One byte from the accessory, for the guest to read. Returns 1 when the FIFO
 * took it, 0 when the byte was dropped (the FIFO is full). */
int uartc_push(int port, uint8_t byte);

/* The next byte the guest's port can receive, or -1. */
int uartc_take(int port);

int uartc_rx_ready(int port);

/* 1 when the port's 16-byte RX FIFO has no free slot for another byte.
 * Inputs: port index (0..UARTC_PORTS-1). Outputs: 1 if full, 0 otherwise.
 * Side effects: none. */
int uartc_rx_full(int port);

/* 1 when the port would assert one of its interrupt sources: the guest enabled
 * receive interrupts and a byte waits, or a receive error is latched. */
int uartc_irq(int port);

/* Give the port time: the line status is computed from the FIFOs, so this only
 * keeps the counters honest between guest reads. */
void uartc_poll(void);

/* Diagnostics for the run report: bytes the guest transmitted, bytes the port
 * delivered, and bytes dropped because the guest did not read them. */
unsigned uartc_tx_count(int port);
unsigned uartc_rx_count(int port);
unsigned uartc_rx_dropped(int port);

#endif /* UARTC_H */
