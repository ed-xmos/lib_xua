// Copyright 2026 XMOS LIMITED.
// This Software is subject to the terms of the XMOS Public Licence: Version 1.
/* Real two-thread SPSC test of the packet FIFO: one producer thread, one
 * consumer thread, no locks. Checks ordering and integrity under contention. */
#include <pthread.h>
#include <stdint.h>
#include <sched.h>
#include "test_harness.h"
#include "xua_pkt_fifo.h"

#define MAX_PKT 64u
#define N_ITEMS 300000u
static uint32_t storage[XUA_PKT_FIFO_STORAGE_WORDS(3, MAX_PKT)];
static xua_pkt_fifo_t fifo;
static volatile int errors;

static void *producer(void *arg)
{
    (void)arg;
    for (uint32_t seq = 0; seq < N_ITEMS;)
    {
        uint8_t *w = xua_pkt_fifo_write_begin(&fifo);
        if (!w) { sched_yield(); continue; }
        uint32_t len = 4 + (seq % 15) * 4;
        for (uint32_t i = 0; i < len / 4; i++) ((uint32_t *)w)[i] = seq * 31 + i;
        xua_pkt_fifo_write_commit(&fifo, len);
        seq++;
    }
    return 0;
}

static void *consumer(void *arg)
{
    (void)arg;
    for (uint32_t seq = 0; seq < N_ITEMS;)
    {
        uint32_t len;
        const uint8_t *r = xua_pkt_fifo_read_peek(&fifo, &len);
        if (!r) { sched_yield(); continue; }
        if (len != 4 + (seq % 15) * 4) errors++;
        for (uint32_t i = 0; i < len / 4; i++)
            if (((const uint32_t *)r)[i] != seq * 31 + i) { errors++; break; }
        xua_pkt_fifo_read_release(&fifo);
        seq++;
    }
    return 0;
}

static void test_spsc_two_threads(void)
{
    xua_pkt_fifo_init(&fifo, storage, sizeof(storage) / 4, MAX_PKT);
    pthread_t p, c;
    pthread_create(&p, 0, producer, 0);
    pthread_create(&c, 0, consumer, 0);
    pthread_join(p, 0);
    pthread_join(c, 0);
    CHECK_EQ(errors, 0);
    CHECK(xua_pkt_fifo_is_empty(&fifo));
}

void run_threaded_tests(void)
{
    RUN(test_spsc_two_threads);
}
