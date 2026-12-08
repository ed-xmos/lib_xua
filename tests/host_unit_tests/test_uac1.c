// Copyright 2026 XMOS LIMITED.
// This Software is subject to the terms of the XMOS Public Licence: Version 1.
/* UAC1 descriptors compared field by field with the original XC lib_xua
 * firmware (strings compared by text). */
#include <string.h>
#include <stdint.h>
#include "test_harness.h"
#include "xua_usb_device.h"
#include "xua_uac1_function.h"
#include "xua_dfu_function.h"
#include "ref_desc_1AMi2o2.h"

int xua_uac1_request(xua_usb_function_t *f, struct xua_ep0 *e, const struct USB_SetupPacket *sp)
{ (void)f; (void)e; (void)sp; return XUA_REQ_NOT_HANDLED; }
void xua_uac1_bus_reset(xua_usb_function_t *f, bool hs) { (void)f; (void)hs; }
void xua_uac_state_init(xua_uac_state_t *st, const xua_uac_dir_config_t *out, const xua_uac_dir_config_t *in,
                        uint32_t rate, unsigned c, volatile uint32_t *vo, volatile uint32_t *vi)
{ (void)out; (void)in; (void)rate; (void)c; (void)vo; (void)vi; memset(st, 0, sizeof(*st)); }

#define P1 "XMOS xCORE (UAC1.0)"
static const char *const ref_strings[] = {
    [1] = "XMOS", [3] = P1, [4] = P1, [5] = P1, [6] = P1, [7] = P1, [8] = "XMOS DFU",
    [9] = "Analogue 1", [10] = "Analogue 2", [11] = "Analogue 1", [12] = "Analogue 2",
};

static const xua_uac1_config_t uac1_cfg = {
    .out = {
        .chans = 2, .n_formats = 1, .formats = {{3, 24}},
        .channel_config = 0x3, .terminal_type = 0x0301, .volume = true,
        .interface_name = P1, .terminal_name = P1,
        .channel_names = {"Analogue 1", "Analogue 2"},
    },
    .in = {
        .chans = 2, .n_formats = 1, .formats = {{3, 24}},
        .channel_config = 0x3, .terminal_type = 0x0201, .volume = true,
        .interface_name = P1, .terminal_name = P1,
        .channel_names = {"Analogue 1", "Analogue 2"},
    },
    .min_rate = 44100, .max_rate = 48000, .default_rate = 44100,
    .async = true, .feedback_ep = true,
    .function_name = P1,
};

static xua_uac1_function_t audio1;
static xua_dfu_function_t dfu1;
static xua_usb_function_t *const fns1[] = {&audio1.fn, &dfu1.fn};
static const xua_usb_device_config_t dev_1AMi2o2 = {
    .vid = 0x20B1, .pid = 0x0019, .bcd_device = 0x0920,
    .manufacturer = "XMOS", .product = P1, .max_power_ma = 500,
    .misc_class = false, .msos_vendor_code = 0x20,
    .functions = fns1, .n_functions = 2,
};

/* Number of consecutive string indices at byte @p off (UAC1 layouts) */
static unsigned string_field(const uint8_t *d, unsigned off, uint8_t *subclass)
{
    switch (d[1])
    {
        case 0x01: return (off >= 14 && off <= 16) ? 1 : 0;
        case 0x02: return off == 6;
        case 0x04: *subclass = d[6]; return off == 8;
        case 0x24:
            if (*subclass != 1) return 0;
            switch (d[2])
            {
                case 0x02: return off == 10 ? d[7] : (off == 11);  /* IT: iChannelNames, iTerminal */
                case 0x03: return off == 8;                        /* OT */
                case 0x06: return off == (unsigned)(d[0] - 1);     /* FU */
            }
            return 0;
        default: return 0;
    }
}

static void compare(const uint8_t *ref, unsigned ref_len, const uint8_t *got, unsigned got_len,
                    const xua_usb_descriptors_t *d)
{
    CHECK_EQ(got_len, ref_len);
    unsigned pos = 0;
    uint8_t subclass = 0;
    while (pos < ref_len && pos < got_len)
    {
        const uint8_t *r = &ref[pos], *g = &got[pos];
        CHECK_EQ(g[0], r[0]);
        CHECK_EQ(g[1], r[1]);
        if (g[0] != r[0] || g[1] != r[1]) { printf("    descriptor mismatch at %u\n", pos); return; }
        (void)string_field(r, 0, &subclass);
        for (unsigned i = 2; i < r[0]; i++)
        {
            uint8_t sc = subclass;
            const unsigned n = string_field(r, i, &sc);
            if (n)
            {
                for (unsigned k = 0; k < n; k++)
                {
                    const char *want = r[i] ? ref_strings[r[i] + k] : NULL;
                    const char *have = g[i] ? d->strings[g[i] + k] : NULL;
                    th_checks++;
                    if ((want == NULL) != (have == NULL) || (want && strcmp(want, have)))
                    {
                        th_failures++;
                        printf("  FAIL string @%u+%u: want '%s' have '%s'\n", pos + i, k,
                               want ? want : "-", have ? have : "-");
                    }
                }
            }
            else if ((th_checks++, g[i] != r[i]))
            {
                th_failures++;
                printf("  FAIL byte @%u (type %02x sub %02x field %u): want %02x have %02x\n",
                       pos + i, r[1], r[2], i, r[i], g[i]);
            }
        }
        pos += r[0];
    }
}

static void test_uac1_matches_original_xc_descriptors(void)
{
    static uint8_t buf[1024];
    xua_usb_descriptors_t d;
    xua_uac1_function_init(&audio1, &uac1_cfg, 0, 0, 0);
    xua_dfu_function_init(&dfu1, "XMOS DFU", "{89C14132-D389-4FF7-944E-2E33379BB59D}", 0, 0, false);
    CHECK(xua_usb_build_descriptors(&dev_1AMi2o2, false, buf, sizeof(buf), &d));

    compare(xk_evk_xu316_1AMi2o2_fs_bin, 18, d.device, 18, &d);
    compare(xk_evk_xu316_1AMi2o2_fs_bin + 18, xk_evk_xu316_1AMi2o2_fs_bin_len - 18, d.config, d.config_len, &d);
    CHECK_EQ(audio1.ep_out, 0x01);
    CHECK_EQ(audio1.ep_in, 0x81);
    CHECK_EQ(audio1.ep_fb, 0x82);
    CHECK_EQ(dfu1.interface, 3);
}

static void test_uac1_rate_list(void)
{
    uint32_t r[XUA_UAC1_MAX_RATES];
    xua_uac1_config_t c = uac1_cfg;
    CHECK_EQ(xua_uac1_rate_list(&c, r), 3);             /* 44.1, 48 padded to 3 */
    CHECK_EQ(r[0], 48000); CHECK_EQ(r[1], 44100); CHECK_EQ(r[2], 48000);
    c.min_rate = 8000; c.max_rate = 96000;
    CHECK_EQ(xua_uac1_rate_list(&c, r), 9);
    CHECK_EQ(r[0], 8000); CHECK_EQ(r[8], 96000);
    c.min_rate = c.max_rate = 48000;
    CHECK_EQ(xua_uac1_rate_list(&c, r), 3);
    CHECK_EQ(r[0], 48000); CHECK_EQ(r[2], 48000);
}

void run_uac1_tests(void)
{
    RUN(test_uac1_matches_original_xc_descriptors);
    RUN(test_uac1_rate_list);
}
