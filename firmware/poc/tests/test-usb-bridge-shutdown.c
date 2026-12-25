/* Regression test for usb_bridge.c shutdown and bus-reset races:
 *  1. post() drops events (and frees e.data) once g_running == 0, so a detached
 *     ctrl_main/ep_main cannot enqueue EV_RESET/EV_SETUP after bridge_stop().
 *  2. wait_answer_ms() wakes immediately with ANS_STALL when g_running becomes
 *     0 under g_ans_lock (never sleeps the full 5 s timeout).
 *  3. ep_unblock() marks t->flush = 1 when t->in && t->sending even before
 *     t->in_io is set, closing the dequeue-to-ep_io() reset race.
 *  4. bridge_stop() clears stale per-session CBW/EVPD/WB/halt state.
 */
#define _GNU_SOURCE
#include <assert.h>
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "usb_bridge.c"

/* Stubs required by usb_bridge.c (no machine linked). */
int s5l8702_clock_from_write_buffer(const uint8_t b[12]) { (void)b; return 0; }
void gpio_set_input(unsigned port, unsigned bit, int level) {
    (void)port; (void)bit; (void)level;
}
void arc_connect(int on) { (void)on; }
void arc_disconnect(void) {}
void arc_reset(void) {}
void arc_setup(const uint8_t s[8], const uint8_t *d, uint32_t l, int loc, unsigned tok) {
    (void)s; (void)d; (void)l; (void)loc; (void)tok;
}
void arc_ep_done(int ep, int in, const uint8_t *d, uint32_t l) {
    (void)ep; (void)in; (void)d; (void)l;
}
int arc_connected(void) { return 0; }
int cable_usb_insert_allowed(void) { return 1; }

static void *stop_soon(void *arg) {
    (void)arg;
    struct timespec ts = { 0, 50 * 1000000L };
    nanosleep(&ts, NULL);
    pthread_mutex_lock(&g_ans_lock);
    __atomic_store_n(&g_running, 0, __ATOMIC_RELEASE);
    pthread_cond_broadcast(&g_ans_cond);
    pthread_mutex_unlock(&g_ans_lock);
    return NULL;
}

int main(void) {
    /* 1. post() drops events when g_running == 0 (no stale EV_RESET after stop). */
    __atomic_store_n(&g_running, 0, __ATOMIC_RELEASE);
    g_head = g_tail = NULL;
    uint8_t *payload = malloc(16);
    assert(payload != NULL);
    memset(payload, 0xaa, 16);
    post((struct event){ .type = EV_RESET, .data = payload, .len = 16 });
    assert(g_head == NULL && g_tail == NULL);
    printf("post_stopped: ok\n");

    /* 2. wait_answer_ms() wakes promptly when g_running flips to 0. */
    __atomic_store_n(&g_running, 1, __ATOMIC_RELEASE);
    begin_request();
    pthread_t th;
    assert(pthread_create(&th, NULL, stop_soon, NULL) == 0);
    long long t0 = bridge_now_ms();
    int ans = wait_answer_ms(3000);
    long long dt = bridge_now_ms() - t0;
    pthread_join(th, NULL);
    assert(ans == ANS_STALL);
    assert(!last_answer_guest());
    assert(dt < 1000);
    printf("wait_answer_stop: ok (%lld ms)\n", dt);

    /* 3. ep_unblock() flushes an IN worker with sending=1 and in_io=0. */
    memset(g_eps, 0, sizeof g_eps);
    pthread_mutex_init(&g_eps[0].lock, NULL);
    pthread_cond_init(&g_eps[0].cond, NULL);
    g_eps[0].used = 1;
    g_eps[0].ep = 3;
    g_eps[0].in = 1;
    g_eps[0].host_addr = 0x83;
    g_eps[0].sending = 1;
    g_eps[0].in_io = 0;
    g_eps[0].flush = 0;
    __atomic_store_n(&g_running, 1, __ATOMIC_RELEASE);
    ep_unblock(0);
    assert(__atomic_load_n(&g_eps[0].flush, __ATOMIC_ACQUIRE) == 1);
    g_eps[0].used = 0;
    printf("ep_unblock_sending: ok\n");

    /* 4. bridge_stop() clears stale CBW/EVPD/WB/halt transport state. */
    g_cbw_op = 0x28;
    g_cbw_tag = 0xdeadbeefu;
    g_cbw_in_len = 4096;
    g_evpd_page = 0xc2;
    g_wb_pending = 1;
    g_wb_have = 4;
    g_host_lifts_halt[3][1] = 1;
    g_fd = -1;
    g_ctrl_alive = 0;
    bridge_stop();
    assert(g_cbw_op == -1);
    assert(g_cbw_tag == 0);
    assert(g_cbw_in_len == 0);
    assert(g_evpd_page == -1);
    assert(g_wb_pending == 0 && g_wb_have == 0);
    assert(g_host_lifts_halt[3][1] == 0);
    printf("bridge_stop_clears_state: ok\n");

    printf("test-usb-bridge-shutdown: PASS\n");
    return 0;
}
