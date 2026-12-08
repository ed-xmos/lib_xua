// Copyright 2026 XMOS LIMITED.
// This Software is subject to the terms of the XMOS Public Licence: Version 1.
#include <string.h>
#include <stdint.h>
#include "test_harness.h"
#include "xua_pkt_fifo.h"

#define MAX_PKT   (100u)
#define N_PKTS    (4u)
static uint32_t storage[XUA_PKT_FIFO_STORAGE_WORDS(N_PKTS, MAX_PKT)];

static void fill(uint8_t *p, uint32_t len, uint8_t seed)
{
    for (uint32_t i = 0; i < len; i++) p[i] = (uint8_t)(seed + i);
}

static int verify(const uint8_t *p, uint32_t len, uint8_t seed)
{
    for (uint32_t i = 0; i < len; i++) if (p[i] != (uint8_t)(seed + i)) return 0;
    return 1;
}

static void test_init_rejects_small_storage(void)
{
    xua_pkt_fifo_t f;
    uint32_t tiny[4];
    CHECK(!xua_pkt_fifo_init(&f, tiny, 4, MAX_PKT));
    CHECK(xua_pkt_fifo_init(&f, storage, sizeof(storage) / 4, MAX_PKT));
}

static void test_empty_fifo(void)
{
    xua_pkt_fifo_t f;
    xua_pkt_fifo_init(&f, storage, sizeof(storage) / 4, MAX_PKT);
    uint32_t len = 123;
    CHECK(xua_pkt_fifo_is_empty(&f));
    CHECK(xua_pkt_fifo_read_peek(&f, &len) == NULL);
    CHECK_EQ(len, 0);
    xua_pkt_fifo_read_release(&f); /* Harmless on empty */
    CHECK_EQ(xua_pkt_fifo_count(&f), 0);
}

static void test_single_packet_roundtrip(void)
{
    xua_pkt_fifo_t f;
    xua_pkt_fifo_init(&f, storage, sizeof(storage) / 4, MAX_PKT);

    uint8_t *w = xua_pkt_fifo_write_begin(&f);
    CHECK(w != NULL);
    CHECK(((uintptr_t)w & 3) == 0);
    fill(w, 37, 5);
    CHECK_EQ(xua_pkt_fifo_count(&f), 0); /* Not visible until committed */
    xua_pkt_fifo_write_commit(&f, 37);
    CHECK_EQ(xua_pkt_fifo_count(&f), 1);

    uint32_t len;
    const uint8_t *r = xua_pkt_fifo_read_peek(&f, &len);
    CHECK(r == w);
    CHECK_EQ(len, 37);
    CHECK(verify(r, len, 5));
    xua_pkt_fifo_read_release(&f);
    CHECK(xua_pkt_fifo_is_empty(&f));
}

static void test_fills_up_and_refuses(void)
{
    xua_pkt_fifo_t f;
    xua_pkt_fifo_init(&f, storage, sizeof(storage) / 4, MAX_PKT);

    unsigned n = 0;
    while (xua_pkt_fifo_write_begin(&f) != NULL)
    {
        xua_pkt_fifo_write_commit(&f, MAX_PKT);
        n++;
        CHECK(n < 100);
        if (n >= 100) break;
    }
    /* Capacity promise of XUA_PKT_FIFO_STORAGE_WORDS */
    CHECK(n >= N_PKTS);
    CHECK_EQ(xua_pkt_fifo_count(&f), n);

    /* Releasing one makes room again (eventually - may need the wrap) */
    xua_pkt_fifo_read_release(&f);
    xua_pkt_fifo_read_release(&f);
    CHECK(xua_pkt_fifo_write_begin(&f) != NULL);
}

static void test_commit_without_begin_is_ignored(void)
{
    xua_pkt_fifo_t f;
    xua_pkt_fifo_init(&f, storage, sizeof(storage) / 4, MAX_PKT);
    xua_pkt_fifo_write_commit(&f, 10);
    CHECK(xua_pkt_fifo_is_empty(&f));

    CHECK(xua_pkt_fifo_write_begin(&f) != NULL);
    xua_pkt_fifo_write_abort(&f);
    xua_pkt_fifo_write_commit(&f, 10);
    CHECK(xua_pkt_fifo_is_empty(&f));
}

static void test_oversize_commit_is_clamped(void)
{
    xua_pkt_fifo_t f;
    xua_pkt_fifo_init(&f, storage, sizeof(storage) / 4, MAX_PKT);
    xua_pkt_fifo_write_begin(&f);
    xua_pkt_fifo_write_commit(&f, MAX_PKT + 50);
    uint32_t len;
    xua_pkt_fifo_read_peek(&f, &len);
    CHECK_EQ(len, MAX_PKT);
}

static void test_trim_and_flush(void)
{
    xua_pkt_fifo_t f;
    xua_pkt_fifo_init(&f, storage, sizeof(storage) / 4, MAX_PKT);
    for (int i = 0; i < 4; i++)
    {
        uint8_t *w = xua_pkt_fifo_write_begin(&f);
        CHECK(w != NULL);
        fill(w, 8, (uint8_t)(i * 10));
        xua_pkt_fifo_write_commit(&f, 8);
    }
    xua_pkt_fifo_read_trim(&f, 2);
    CHECK_EQ(xua_pkt_fifo_count(&f), 2);
    uint32_t len;
    const uint8_t *r = xua_pkt_fifo_read_peek(&f, &len);
    CHECK(verify(r, len, 20)); /* Oldest two were dropped */
    xua_pkt_fifo_read_flush(&f);
    CHECK(xua_pkt_fifo_is_empty(&f));
}

/* Interleave writer and reader with pseudo-random sizes and rates for many
 * iterations, checking every packet arrives intact and in order and that
 * packets never overlap the storage bounds. */
static void test_soak_random(void)
{
    static uint32_t guarded[XUA_PKT_FIFO_STORAGE_WORDS(N_PKTS, MAX_PKT) + 2];
    const uint32_t words = XUA_PKT_FIFO_STORAGE_WORDS(N_PKTS, MAX_PKT);
    guarded[0] = 0xDEADBEEF;
    guarded[words + 1] = 0xCAFEF00D;

    xua_pkt_fifo_t f;
    xua_pkt_fifo_init(&f, &guarded[1], words, MAX_PKT);

    uint32_t rng = 12345;
    uint32_t wr_seq = 0, rd_seq = 0;
    uint32_t lens[1024];
    unsigned refused = 0;

    for (int iter = 0; iter < 200000; iter++)
    {
        rng = rng * 1103515245u + 12345u;
        unsigned op = (rng >> 16) % 3;
        if (op != 0)
        {
            uint8_t *w = xua_pkt_fifo_write_begin(&f);
            if (w)
            {
                uint32_t len = (rng >> 8) % (MAX_PKT + 1);
                CHECK((uint8_t *)w >= (uint8_t *)&guarded[1]);
                CHECK((uint8_t *)w + MAX_PKT <= (uint8_t *)&guarded[words + 1]);
                fill(w, len, (uint8_t)wr_seq);
                lens[wr_seq % 1024] = len;
                xua_pkt_fifo_write_commit(&f, len);
                wr_seq++;
            }
            else
            {
                refused++;
            }
        }
        if (op != 1)
        {
            uint32_t len;
            const uint8_t *r = xua_pkt_fifo_read_peek(&f, &len);
            if (r)
            {
                CHECK_EQ(len, lens[rd_seq % 1024]);
                CHECK(verify(r, len, (uint8_t)rd_seq));
                xua_pkt_fifo_read_release(&f);
                rd_seq++;
            }
        }
        CHECK_EQ(xua_pkt_fifo_count(&f), wr_seq - rd_seq);
        if (th_failures > 20) break;
    }
    CHECK(guarded[0] == 0xDEADBEEF);
    CHECK(guarded[words + 1] == 0xCAFEF00D);
    CHECK(rd_seq > 50000);
    CHECK(refused > 0); /* Exercised the full condition */
}

void run_pkt_fifo_tests(void)
{
    RUN(test_init_rejects_small_storage);
    RUN(test_empty_fifo);
    RUN(test_single_packet_roundtrip);
    RUN(test_fills_up_and_refuses);
    RUN(test_commit_without_begin_is_ignored);
    RUN(test_oversize_commit_is_clamped);
    RUN(test_trim_and_flush);
    RUN(test_soak_random);
}
