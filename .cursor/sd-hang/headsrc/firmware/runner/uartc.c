/* The UARTC block: see uartc.h for the register map and the contract. */
#include "uartc.h"

#include <string.h>

struct uartc_port {
    uint32_t ulcon, ucon, ufcon, umcon;
    uint32_t uerstat, umstat, utrstat_irq;
    uint32_t ubrdiv, uabrstat, ubrcontx, ubrconrx;
    uint32_t uabr;
    uint8_t rx[UARTC_FIFO_DEPTH];
    unsigned rx_head, rx_tail, rx_n;
    uint8_t last_rx, last_tx;
    unsigned tx, rx_taken, dropped;
    uartc_sink sink;
    void *ctx;
};

static struct uartc_port ports[UARTC_PORTS];

void uartc_reset(void)
{
    memset(ports, 0, sizeof ports);
}

void uartc_set_sink(int port, uartc_sink sink, void *ctx)
{
    if (port < 0 || port >= UARTC_PORTS) {
        return;
    }
    ports[port].sink = sink;
    ports[port].ctx = ctx;
}

int uartc_push(int port, uint8_t byte)
{
    struct uartc_port *p;

    if (port < 0 || port >= UARTC_PORTS) {
        return 0;
    }
    p = &ports[port];
    if (p->rx_n >= UARTC_FIFO_DEPTH) {
        /* The part drops the newest byte once the FIFO is full; the guest's
         * loss is counted so a run can tell a slow reader from silence. */
        p->dropped++;
        return 0;
    }
    p->rx[p->rx_head] = byte;
    p->rx_head = (p->rx_head + 1u) % UARTC_FIFO_DEPTH;
    p->rx_n++;
    p->utrstat_irq |= UARTC_UTRSTAT_RX_INT | UARTC_UTRSTAT_RX_TOUT;
    return 1;
}

int uartc_take(int port)
{
    struct uartc_port *p;
    uint8_t b;

    if (port < 0 || port >= UARTC_PORTS) {
        return -1;
    }
    p = &ports[port];
    if (!p->rx_n) {
        return -1;
    }
    b = p->rx[p->rx_tail];
    p->rx_tail = (p->rx_tail + 1u) % UARTC_FIFO_DEPTH;
    p->rx_n--;
    if (!p->rx_n)
        p->utrstat_irq &= ~(UARTC_UTRSTAT_RX_INT | UARTC_UTRSTAT_RX_TOUT);
    p->last_rx = b;
    p->rx_taken++;
    return b;
}

int uartc_rx_ready(int port)
{
    if (port < 0 || port >= UARTC_PORTS) {
        return 0;
    }
    return ports[port].rx_n != 0;
}

int uartc_rx_full(int port)
{
    if (port < 0 || port >= UARTC_PORTS) {
        return 0;
    }
    return ports[port].rx_n >= UARTC_FIFO_DEPTH;
}

static uint32_t uartc_utrstat(const struct uartc_port *p)
{
    /* The transmitter never holds a byte: the sink takes it at the write, so
     * both "buffer empty" and "shifter empty" are always true. The receiver is
     * ready while a byte waits, and latched IRQ status bits stay visible
     * until cleared with a W1C store to UTRSTAT. */
    return (p->rx_n ? UARTC_UTRSTAT_RX_READY : 0u) |
           UARTC_UTRSTAT_TX_EMPTY | UARTC_UTRSTAT_TX_SHIFTER_EMPTY |
           (p->utrstat_irq & UARTC_UTRSTAT_IRQ_MASK);
}

static uint32_t uartc_ufstat(const struct uartc_port *p)
{
    uint32_t v = p->rx_n < 16u ? p->rx_n : 15u;

    if (p->rx_n >= UARTC_FIFO_DEPTH) {
        v |= 1u << 14;              /* RX FIFO full */
    }
    return v;
}

uint32_t uartc_read(int port, unsigned off)
{
    struct uartc_port *p;

    if (port < 0 || port >= UARTC_PORTS) {
        return 0;
    }
    p = &ports[port];
    switch (off & 0xFFu) {
    case UARTC_ULCON:   return p->ulcon;
    case UARTC_UCON:    return p->ucon;
    case UARTC_UFCON:   return p->ufcon;
    case UARTC_UMCON:   return p->umcon;
    case UARTC_UTRSTAT: return uartc_utrstat(p);
    case UARTC_UERSTAT:
        /* Latched errors clear when read, as the part's status registers do. */
        {
            uint32_t v = p->uerstat;

            p->uerstat = 0;
            return v;
        }
    case UARTC_UFSTAT:  return uartc_ufstat(p);
    case UARTC_UMSTAT:  return p->umstat;
    case UARTC_UTXH:
        /* The transmit holding register reads back the last byte written. */
        return p->last_tx;
    case UARTC_URXH:
        {
            int b = uartc_take(port);

            /* A read with nothing waiting returns the last byte, which is what
             * a driver that reads one byte too many sees on the wire; the FIFO
             * itself is untouched. */
            return b >= 0 ? (uint32_t)(uint8_t)b : (uint32_t)p->last_rx;
        }
    case UARTC_UBRDIV:  return p->ubrdiv;
    case UARTC_UABRCNT: return p->uabr;
    case UARTC_UABRSTAT:return p->uabrstat;
    case UARTC_UBRCONTX:return p->ubrcontx;
    case UARTC_UBRCONRX:return p->ubrconrx;
    default:
        return 0;
    }
}

void uartc_write(int port, unsigned off, uint32_t v)
{
    struct uartc_port *p;

    if (port < 0 || port >= UARTC_PORTS) {
        return;
    }
    p = &ports[port];
    switch (off & 0xFFu) {
    case UARTC_ULCON:
        p->ulcon = v;
        break;
    case UARTC_UCON:
        p->ucon = v;
        break;
    case UARTC_UFCON:
        p->ufcon = v & ~(UARTC_UFCON_RX_RST | UARTC_UFCON_TX_RST);
        if (v & UARTC_UFCON_RX_RST) {
            p->rx_head = p->rx_tail = p->rx_n = 0;
            p->utrstat_irq &= ~(UARTC_UTRSTAT_RX_INT | UARTC_UTRSTAT_RX_TOUT);
        }
        break;
    case UARTC_UMCON:
        p->umcon = v;
        break;
    case UARTC_UTRSTAT:
        p->utrstat_irq &= ~(v & UARTC_UTRSTAT_IRQ_MASK);
        break;
    case UARTC_UERSTAT:
    case UARTC_UFSTAT:
        /* Error/FIFO status registers are read-only; writes are ignored. */
        break;
    case UARTC_UMSTAT:
        p->umstat = v;
        break;
    case UARTC_UTXH:
        /* One byte left the port. The sink is the accessory's receive input
         * when one is attached; with no sink the byte goes nowhere, which is
         * an empty connector. The low byte is the data, as on the part. */
        p->last_tx = (uint8_t)(v & 0xFFu);
        p->tx++;
        if (p->sink) {
            p->sink(p->ctx, p->last_tx);
        }
        break;
    case UARTC_URXH:
        /* Writing the receive register arms nothing on this part. */
        break;
    case UARTC_UBRDIV:
        p->ubrdiv = v;
        break;
    case UARTC_UABRCNT:
        p->uabr = v;
        break;
    case UARTC_UABRSTAT:
        p->uabrstat = v;
        break;
    case UARTC_UBRCONTX:
        p->ubrcontx = v;
        break;
    case UARTC_UBRCONRX:
        p->ubrconrx = v;
        break;
    default:
        break;
    }
}

int uartc_irq(int port)
{
    struct uartc_port *p;

    if (port < 0 || port >= UARTC_PORTS) {
        return 0;
    }
    p = &ports[port];
    /* The receive interrupt is enabled by UCON bit 12 and, on this part, only
     * fires in the interrupt receive mode (UCON RX mode 1). A byte in the FIFO
     * with interrupts disabled is the guest's poll, not the line. */
    if ((p->ucon & UARTC_UCON_RX_INT) &&
        UARTC_UCON_RX_MODE(p->ucon) == 1u) {
        return p->rx_n != 0 &&
               (p->utrstat_irq & (UARTC_UTRSTAT_RX_INT | UARTC_UTRSTAT_RX_TOUT)) != 0;
    }
    return 0;
}

void uartc_poll(void)
{
    /* The FIFO and status are computed on demand, so there is nothing to
     * advance. The function exists so the machine has one place to call. */
}

unsigned uartc_tx_count(int port)
{
    return (port >= 0 && port < UARTC_PORTS) ? ports[port].tx : 0u;
}

unsigned uartc_rx_count(int port)
{
    return (port >= 0 && port < UARTC_PORTS) ? ports[port].rx_taken : 0u;
}

unsigned uartc_rx_dropped(int port)
{
    return (port >= 0 && port < UARTC_PORTS) ? ports[port].dropped : 0u;
}
