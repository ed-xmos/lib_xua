// Copyright 2026 XMOS LIMITED.
// This Software is subject to the terms of the XMOS Public Licence: Version 1.
#include <string.h>
#include <stdint.h>
#include "test_harness.h"
#include "xua_stream.h"
#include "xua_sample_codec.h"

#define MAX_PKT (8u * 4u * 26u)
static uint32_t storage[XUA_PKT_FIFO_STORAGE_WORDS(5, MAX_PKT)];
static uint32_t scratch[MAX_PKT / 4];

/* ------------------------------------------------------------ codec */

static void test_codec_roundtrip(void)
{
    uint8_t buf[4];
    const int32_t s = (int32_t)0x89ABCDEF;

    xua_sample_write(buf, s, 4);
    CHECK_EQ(xua_sample_read(buf, 4), s);
    CHECK_EQ(buf[0], 0xEF); /* Little endian on the wire */

    xua_sample_write(buf, s, 3);
    CHECK_EQ(buf[0], 0xCD); CHECK_EQ(buf[1], 0xAB); CHECK_EQ(buf[2], 0x89);
    CHECK_EQ(xua_sample_read(buf, 3), (int32_t)0x89ABCD00);

    xua_sample_write(buf, s, 2);
    CHECK_EQ(buf[0], 0xAB); CHECK_EQ(buf[1], 0x89);
    CHECK_EQ(xua_sample_read(buf, 2), (int32_t)0x89AB0000);
}

static void test_volume(void)
{
    CHECK_EQ(xua_apply_volume(0x12345678, XUA_VOLUME_UNITY), 0x12345678);
    CHECK_EQ(xua_apply_volume(-0x12345678, XUA_VOLUME_UNITY), -0x12345678);
    CHECK_EQ(xua_apply_volume(0x40000000, XUA_VOLUME_UNITY / 2), 0x20000000);
    CHECK_EQ(xua_apply_volume(0x7fffffff, 0), 0);
}

/* ------------------------------------------------------------ OUT */

/* Write one packet of @n frames with sample value = base + frame*16 + chan */
static void host_send(xua_pkt_fifo_t *f, xua_stream_format_t fmt, unsigned n, int32_t base)
{
    uint8_t *p = xua_pkt_fifo_write_begin(f);
    CHECK(p != NULL);
    if (!p) return;
    uint8_t *w = p;
    for (unsigned fr = 0; fr < n; fr++)
        for (unsigned ch = 0; ch < fmt.num_chans; ch++)
        {
            xua_sample_write(w, (base + (int32_t)(fr * 16 + ch)) << 8, fmt.subslot_bytes);
            w += fmt.subslot_bytes;
        }
    xua_pkt_fifo_write_commit(f, (uint32_t)(w - p));
}

static void test_out_prefill_and_order(void)
{
    xua_pkt_fifo_t f;
    xua_out_stream_t s;
    xua_pkt_fifo_init(&f, storage, sizeof(storage) / 4, MAX_PKT);
    xua_out_stream_init(&s, &f, 2, 0);
    xua_stream_format_t fmt = {2, 4};
    xua_out_stream_restart(&s, fmt);

    int32_t smp[4];
    /* Nothing buffered: silence */
    CHECK(!xua_out_stream_pop_frame(&s, smp, 4));
    CHECK_EQ(smp[0], 0);

    host_send(&f, fmt, 6, 0x1000);
    CHECK(!xua_out_stream_pop_frame(&s, smp, 4)); /* Still prefilling (1 < 2) */
    host_send(&f, fmt, 6, 0x2000);

    for (unsigned fr = 0; fr < 6; fr++)
    {
        CHECK(xua_out_stream_pop_frame(&s, smp, 4));
        CHECK_EQ(smp[0], (0x1000 + (int32_t)fr * 16) << 8);
        CHECK_EQ(smp[1], (0x1000 + (int32_t)fr * 16 + 1) << 8);
        CHECK_EQ(smp[2], 0); /* Channels beyond the USB stream are zeroed */
        CHECK_EQ(smp[3], 0);
    }
    CHECK_EQ(xua_pkt_fifo_count(&f), 1); /* First packet released as soon as consumed */
    for (unsigned fr = 0; fr < 6; fr++)
    {
        CHECK(xua_out_stream_pop_frame(&s, smp, 4));
        CHECK_EQ(smp[0], (0x2000 + (int32_t)fr * 16) << 8);
    }
    /* Ran dry: back into underflow, silence until prefilled again */
    CHECK(!xua_out_stream_pop_frame(&s, smp, 4));
    CHECK(s.underflow);
    CHECK_EQ(s.underflow_count, 1);
    host_send(&f, fmt, 6, 0x3000);
    CHECK(!xua_out_stream_pop_frame(&s, smp, 4));
}

static void test_out_formats(void)
{
    const xua_stream_format_t fmts[] = {{2, 2}, {2, 3}, {8, 4}, {1, 3}};
    for (unsigned k = 0; k < sizeof(fmts) / sizeof(fmts[0]); k++)
    {
        xua_pkt_fifo_t f;
        xua_out_stream_t s;
        xua_pkt_fifo_init(&f, storage, sizeof(storage) / 4, MAX_PKT);
        xua_out_stream_init(&s, &f, 1, 0);
        xua_out_stream_restart(&s, fmts[k]);
        host_send(&f, fmts[k], 5, 0x100);

        int32_t smp[8];
        const int32_t mask = fmts[k].subslot_bytes == 2 ? (int32_t)0xffff0000 : (int32_t)0xffffff00;
        for (unsigned fr = 0; fr < 5; fr++)
        {
            CHECK(xua_out_stream_pop_frame(&s, smp, 8));
            for (unsigned ch = 0; ch < fmts[k].num_chans; ch++)
                CHECK_EQ(smp[ch], ((0x100 + (int32_t)(fr * 16 + ch)) << 8) & mask);
        }
        CHECK(xua_pkt_fifo_is_empty(&f));
    }
}

static void test_out_malformed_packets(void)
{
    xua_pkt_fifo_t f;
    xua_out_stream_t s;
    xua_pkt_fifo_init(&f, storage, sizeof(storage) / 4, MAX_PKT);
    xua_out_stream_init(&s, &f, 1, 0);
    xua_stream_format_t fmt = {2, 4};
    xua_out_stream_restart(&s, fmt);

    /* Runt packet (less than one frame) followed by a packet with a partial frame tail */
    uint8_t *p = xua_pkt_fifo_write_begin(&f);
    xua_pkt_fifo_write_commit(&f, 4);
    p = xua_pkt_fifo_write_begin(&f);
    for (int i = 0; i < 5; i++) ((int32_t *)p)[i] = (i + 1) << 8;
    xua_pkt_fifo_write_commit(&f, 20); /* 2.5 frames */
    host_send(&f, fmt, 1, 0x700);

    int32_t smp[2];
    CHECK(xua_out_stream_pop_frame(&s, smp, 2));
    CHECK_EQ(smp[0], 1 << 8); CHECK_EQ(smp[1], 2 << 8);
    CHECK(xua_out_stream_pop_frame(&s, smp, 2));
    CHECK_EQ(smp[0], 3 << 8); CHECK_EQ(smp[1], 4 << 8);
    CHECK(xua_out_stream_pop_frame(&s, smp, 2)); /* Tail of 1 sample skipped */
    CHECK_EQ(smp[0], 0x700 << 8);
}

static void test_out_restart_discards(void)
{
    xua_pkt_fifo_t f;
    xua_out_stream_t s;
    xua_pkt_fifo_init(&f, storage, sizeof(storage) / 4, MAX_PKT);
    xua_out_stream_init(&s, &f, 1, 0);
    xua_stream_format_t fmt = {2, 4};
    xua_out_stream_restart(&s, fmt);
    host_send(&f, fmt, 3, 1);
    host_send(&f, fmt, 3, 1);
    int32_t smp[2];
    CHECK(xua_out_stream_pop_frame(&s, smp, 2)); /* Mid-packet */
    xua_stream_format_t fmt2 = {2, 2};
    xua_out_stream_restart(&s, fmt2);
    CHECK(xua_pkt_fifo_is_empty(&f));
    CHECK(!xua_out_stream_pop_frame(&s, smp, 2));
}

static void test_out_backlog_is_bounded(void)
{
    /* Client stalled while the host kept sending: the backlog is cut back to
     * the prefill level at the next packet boundary, oldest data first */
    xua_pkt_fifo_t f;
    xua_out_stream_t s;
    xua_pkt_fifo_init(&f, storage, sizeof(storage) / 4, MAX_PKT);
    xua_out_stream_init(&s, &f, 2, 4);
    xua_stream_format_t fmt = {2, 4};
    xua_out_stream_restart(&s, fmt);

    for (int p = 0; p < 3; p++)
        host_send(&f, fmt, 1, 0x100 * (p + 1));
    int32_t smp[2];
    CHECK(xua_out_stream_pop_frame(&s, smp, 2));        /* Within the limit: no trim */
    CHECK_EQ(smp[0], 0x100 << 8);
    CHECK_EQ(s.trimmed_pkts, 0);

    for (int p = 3; p < 8; p++)                         /* Backlog of 7 > 4 */
        host_send(&f, fmt, 1, 0x100 * (p + 1));
    CHECK(xua_out_stream_pop_frame(&s, smp, 2));
    CHECK_EQ(s.trimmed_pkts, 5);                        /* 7 -> 2 */
    CHECK_EQ(smp[0], 0x700 << 8);                       /* Newest two remain */
    CHECK(xua_out_stream_pop_frame(&s, smp, 2));
    CHECK_EQ(smp[0], 0x800 << 8);
    CHECK_EQ(xua_pkt_fifo_count(&f), 0);
}

/* ------------------------------------------------------------ IN */

static void test_in_packet_sizes_follow_speed(void)
{
    xua_pkt_fifo_t f;
    xua_in_stream_t s;
    xua_pkt_fifo_init(&f, storage, sizeof(storage) / 4, MAX_PKT);
    xua_in_stream_init(&s, &f, scratch, 26);
    xua_stream_format_t fmt = {2, 4};
    xua_in_stream_restart(&s, fmt, 8000);

    /* 44.1kHz at HS: 5.5125 samples per microframe */
    const uint32_t speed = (uint32_t)(((uint64_t)44100 << 16) / 8000);
    int32_t smp[2] = {0, 0};
    unsigned frames = 0, pkts = 0, bytes = 0;

    for (int i = 0; i < 44100 / 10; i++) /* 100ms */
    {
        smp[0] = i * 256; smp[1] = -i * 256;
        xua_in_stream_push_frame(&s, smp, speed);
        frames++;
        uint32_t len;
        const uint8_t *p;
        while ((p = xua_pkt_fifo_read_peek(&f, &len)) != NULL)
        {
            CHECK(len == 5 * 8 || len == 6 * 8);
            /* Samples are contiguous and in order */
            unsigned first = bytes / 8;
            CHECK_EQ(xua_sample_read(p, 4), (int32_t)(first << 8));
            CHECK_EQ(xua_sample_read(p + 4, 4), -(int32_t)first * 256);
            bytes += len;
            pkts++;
            xua_pkt_fifo_read_release(&f);
        }
    }
    /* 800 microframes carry ~4410 samples */
    CHECK(pkts >= 799 && pkts <= 801);
    CHECK(bytes / 8 + 6 >= frames);
}

static void test_in_drops_when_full(void)
{
    xua_pkt_fifo_t f;
    xua_in_stream_t s;
    xua_pkt_fifo_init(&f, storage, sizeof(storage) / 4, MAX_PKT);
    xua_in_stream_init(&s, &f, scratch, 26);
    xua_stream_format_t fmt = {8, 4};
    xua_in_stream_restart(&s, fmt, 8000);
    const uint32_t speed = 24u << 16; /* 192k */
    int32_t smp[8] = {0};

    for (int i = 0; i < 24 * 50; i++)
        xua_in_stream_push_frame(&s, smp, speed);

    CHECK(xua_pkt_fifo_count(&f) >= 5);
    CHECK(s.dropped_pkts > 0);
    /* Reader recovers once it drains */
    xua_pkt_fifo_read_flush(&f);
    unsigned before = xua_pkt_fifo_count(&f);
    for (int i = 0; i < 24 * 2; i++)
        xua_in_stream_push_frame(&s, smp, speed);
    CHECK(xua_pkt_fifo_count(&f) > before);
}

static void test_in_zero_and_huge_speed_clamped(void)
{
    xua_pkt_fifo_t f;
    xua_in_stream_t s;
    xua_pkt_fifo_init(&f, storage, sizeof(storage) / 4, MAX_PKT);
    xua_in_stream_init(&s, &f, scratch, 7);
    xua_stream_format_t fmt = {2, 3};
    xua_in_stream_restart(&s, fmt, 8000);
    int32_t smp[2] = {0x11223300, 0x44556600};

    xua_in_stream_push_frame(&s, smp, 0); /* No MCLK: 1 frame packets */
    uint32_t len;
    CHECK(xua_pkt_fifo_read_peek(&f, &len) != NULL);
    CHECK_EQ(len, 6);
    xua_pkt_fifo_read_flush(&f);

    for (int i = 0; i < 7; i++)
        xua_in_stream_push_frame(&s, smp, 100u << 16);
    CHECK(xua_pkt_fifo_read_peek(&f, &len) != NULL);
    CHECK_EQ(len, 7 * 6); /* Clamped to max_frames */
}

static void test_in_restart_abandons_partial(void)
{
    xua_pkt_fifo_t f;
    xua_in_stream_t s;
    xua_pkt_fifo_init(&f, storage, sizeof(storage) / 4, MAX_PKT);
    xua_in_stream_init(&s, &f, scratch, 26);
    xua_stream_format_t fmt = {2, 4};
    xua_in_stream_restart(&s, fmt, 8000);
    int32_t smp[2] = {1, 2};
    xua_in_stream_push_frame(&s, smp, 6u << 16);
    xua_in_stream_push_frame(&s, smp, 6u << 16);
    xua_in_stream_restart(&s, fmt, 8000);
    CHECK(xua_pkt_fifo_is_empty(&f));
    for (int i = 0; i < 6; i++)
        xua_in_stream_push_frame(&s, smp, 6u << 16);
    CHECK_EQ(xua_pkt_fifo_count(&f), 1);
}

void run_stream_tests(void)
{
    RUN(test_codec_roundtrip);
    RUN(test_volume);
    RUN(test_out_prefill_and_order);
    RUN(test_out_formats);
    RUN(test_out_malformed_packets);
    RUN(test_out_restart_discards);
    RUN(test_out_backlog_is_bounded);
    RUN(test_in_packet_sizes_follow_speed);
    RUN(test_in_drops_when_full);
    RUN(test_in_zero_and_huge_speed_clamped);
    RUN(test_in_restart_abandons_partial);
}
