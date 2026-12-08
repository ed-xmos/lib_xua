// Copyright 2026 XMOS LIMITED.
// This Software is subject to the terms of the XMOS Public Licence: Version 1.
/* Descriptor builder tests, including a field-by-field comparison with the
 * descriptors produced by the original XC lib_xua for the same configuration.
 * String indices may differ (allocation order), so for string fields the
 * referenced text is compared instead. */
#include <string.h>
#include <stdint.h>
#include "test_harness.h"
#include "xua_usb_device.h"
#include "xua_uac2_function.h"
#include "xua_dfu_function.h"
#include "ref_desc_2AMi2o2.h"

/* Requests are not exercised on the host */
int xua_uac2_request(xua_usb_function_t *f, struct xua_ep0 *e, const struct USB_SetupPacket *sp)
{ (void)f; (void)e; (void)sp; return XUA_REQ_NOT_HANDLED; }
void xua_uac2_bus_reset(xua_usb_function_t *f, bool hs) { (void)f; (void)hs; }
void xua_uac_state_init(xua_uac_state_t *st, const xua_uac_dir_config_t *out, const xua_uac_dir_config_t *in,
                        uint32_t rate, unsigned c, volatile uint32_t *vo, volatile uint32_t *vi);
int xua_dfu_request(xua_usb_function_t *f, struct xua_ep0 *e, const struct USB_SetupPacket *sp)
{ (void)f; (void)e; (void)sp; return XUA_REQ_NOT_HANDLED; }

/* String table of the original firmware, by index */
static const char *const ref_strings[] = {
    [1] = "XMOS",
    [3] = "XMOS xCORE (UAC2.0)", [4] = "XMOS xCORE (UAC2.0)", [5] = "XMOS xCORE (UAC2.0)",
    [6] = "XMOS xCORE (UAC2.0)", [7] = "XMOS xCORE (UAC2.0)",
    [8] = "XMOS Clock Selector", [9] = "XMOS Internal Clock", [10] = "XMOS DFU",
    [11] = "Analogue 1", [12] = "Analogue 2", [13] = "Analogue 1", [14] = "Analogue 2",
};

/* The 2AMi2o2 configuration of app_usb_aud_xk_evk_xu316 */
static const xua_uac2_config_t uac2_cfg_2AMi2o2 = {
    .out = {
        .chans = 2, .n_formats = 2, .formats = {{4, 24}, {2, 16}},
        .channel_config = 0x3, .terminal_type = 0x0301, .volume = true,
        .interface_name = "XMOS xCORE (UAC2.0)", .terminal_name = "XMOS xCORE (UAC2.0)",
        .channel_names = {"Analogue 1", "Analogue 2"},
    },
    .in = {
        .chans = 2, .n_formats = 1, .formats = {{4, 24}},
        .channel_config = 0x0, .terminal_type = 0x0201, .volume = true,
        .interface_name = "XMOS xCORE (UAC2.0)", .terminal_name = "XMOS xCORE (UAC2.0)",
        .channel_names = {"Analogue 1", "Analogue 2"},
    },
    .min_rate = 44100, .max_rate = 192000, .max_rate_fs = 48000, .default_rate = 44100,
    .async = true, .feedback_ep = true,
    .function_name = "XMOS xCORE (UAC2.0)",
    .clock_selector_name = "XMOS Clock Selector",
    .clock_source_name = "XMOS Internal Clock",
};

static xua_uac2_function_t audio;
static xua_dfu_function_t dfu;
static xua_usb_function_t *const fns[] = {&audio.fn, &dfu.fn};

static const xua_usb_device_config_t dev_2AMi2o2 = {
    .vid = 0x20B1, .pid = 0x0018, .bcd_device = 0x0920,
    .manufacturer = "XMOS", .product = "XMOS xCORE (UAC2.0)", .serial = "",
    .self_powered = false, .max_power_ma = 500, .misc_class = true, .msos_vendor_code = 0x20,
    .functions = fns, .n_functions = 2,
};

/* Return the number of consecutive string indices at byte @p off of descriptor
 * @p d (0 if not a string field). Tracks the interface subclass in *subclass. */
static unsigned string_field(const uint8_t *d, unsigned off, uint8_t *subclass)
{
    const uint8_t len = d[0], type = d[1];
    switch (type)
    {
        case 0x01: return (off >= 14 && off <= 16) ? 1 : 0;
        case 0x02: return off == 6;
        case 0x04: *subclass = d[6]; return off == 8;
        case 0x0B: return off == 7;
        case 0x24:
            if (*subclass == 1) /* AudioControl */
            {
                switch (d[2])
                {
                    case 0x02: return off == 13 ? d[8] : (off == 16);  /* IT: iChannelNames, iTerminal */
                    case 0x03: return off == 11;                       /* OT */
                    case 0x06: return off == (unsigned)(len - 1);      /* FU */
                    case 0x0A: return off == 7;                        /* Clock source */
                    case 0x0B: return off == (unsigned)(len - 1);      /* Clock selector */
                }
            }
            else if (*subclass == 2 && d[2] == 0x01) /* AS general */
            {
                return off == 15 ? d[10] : 0;
            }
            return 0;
        default:
            return 0;
    }
}

/* Compare two descriptor blobs descriptor by descriptor */
static void compare_blobs(const uint8_t *ref, unsigned ref_len,
                          const uint8_t *got, unsigned got_len, const xua_usb_descriptors_t *d)
{
    CHECK_EQ(got_len, ref_len);
    unsigned pos = 0;
    uint8_t subclass = 0, subclass_dummy = 0;
    while (pos < ref_len && pos < got_len)
    {
        const uint8_t *r = &ref[pos], *g = &got[pos];
        CHECK_EQ(g[0], r[0]);
        CHECK_EQ(g[1], r[1]);
        if (g[0] != r[0] || g[1] != r[1])
        {
            printf("    descriptor mismatch at offset %u\n", pos);
            return;
        }
        for (unsigned i = 2; i < r[0]; i++)
        {
            uint8_t sc = subclass;
            const unsigned n = string_field(r, i, &sc);
            (void)string_field(g, i, &subclass_dummy);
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
                        printf("  FAIL string @%u+%u (type %02x/%02x): want '%s' have '%s'\n",
                               pos + i, k, r[1], r[2], want ? want : "(none)", have ? have : "(none)");
                    }
                }
            }
            else if ((th_checks++, g[i] != r[i]))
            {
                th_failures++;
                printf("  FAIL byte @%u (desc type %02x sub %02x, field %u): want %02x have %02x\n",
                       pos + i, r[1], r[2], i, r[i], g[i]);
            }
        }
        (void)string_field(r, 0, &subclass);   /* Update interface subclass tracking */
        pos += r[0];
    }
}

static void build_2AMi2o2(bool hs, uint8_t *buf, uint16_t cap, xua_usb_descriptors_t *d)
{
    xua_uac2_function_init(&audio, &uac2_cfg_2AMi2o2, 0, 0, 0);
    xua_dfu_function_init(&dfu, "XMOS DFU", "{89C14132-D389-4FF7-944E-2E33379BB59D}", 0, 0, false);
    CHECK(xua_usb_build_descriptors(&dev_2AMi2o2, hs, buf, cap, d));
}

static void test_matches_original_xc_descriptors(void)
{
    static uint8_t buf[1024];
    xua_usb_descriptors_t d;
    build_2AMi2o2(true, buf, sizeof(buf), &d);

    compare_blobs(xk_evk_xu316_2AMi2o2_hs_bin, 18, d.device, 18, &d);
    compare_blobs(xk_evk_xu316_2AMi2o2_hs_bin + 18, xk_evk_xu316_2AMi2o2_hs_bin_len - 18,
                  d.config, d.config_len, &d);

    /* Resources allocated as the stock main.xc expects */
    CHECK_EQ(audio.if_control, 0);
    CHECK_EQ(audio.if_out, 1);
    CHECK_EQ(audio.if_in, 2);
    CHECK_EQ(dfu.interface, 3);
    CHECK_EQ(audio.ep_out, 0x01);
    CHECK_EQ(audio.ep_in, 0x81);
    CHECK_EQ(audio.ep_fb, 0x82);
    CHECK_EQ(audio.fn.first_interface, 0);
    CHECK_EQ(audio.fn.n_interfaces, 3);
    CHECK_EQ(dfu.fn.first_interface, 3);
}

static void test_full_speed_variant(void)
{
    static uint8_t buf[1024];
    xua_usb_descriptors_t d;
    build_2AMi2o2(false, buf, sizeof(buf), &d);

    /* Walk to the endpoints and check FS packet sizes / feedback format */
    unsigned pos = 0, n_ep = 0;
    while (pos < d.config_len)
    {
        const uint8_t *p = &d.config[pos];
        if (p[1] == XUA_DESC_ENDPOINT)
        {
            const uint16_t mps = (uint16_t)(p[4] | (p[5] << 8));
            if (p[2] == 0x82)
            {
                CHECK_EQ(mps, 3);       /* 10.14 */
                CHECK_EQ(p[6], 1);
            }
            else
            {
                /* (48 + 1) samples x 2 chans x subslot */
                CHECK(mps == 49 * 2 * 4 || mps == 49 * 2 * 2);
            }
            n_ep++;
        }
        pos += p[0];
    }
    CHECK_EQ(n_ep, 5);
}

/* Composite: an extra function appended after audio + DFU just works */
static XUA_FN_DESCRIBE void vendor_describe(xua_usb_function_t *f, xua_desc_builder_t *b)
{
    (void)f;
    const uint8_t intf = xua_desc_alloc_interface(b);
    xua_desc_interface(b, intf, 0, 2, 0xFF, 0, 0, xua_desc_string(b, "Vendor control"));
    xua_desc_endpoint(b, xua_desc_alloc_ep_out(b), XUA_EP_BULK, 512, 0);
    xua_desc_endpoint(b, xua_desc_alloc_ep_in(b), XUA_EP_BULK, 512, 0);
}

static void test_composite_extension(void)
{
    static uint8_t buf[1024];
    static xua_usb_function_t vendor = {.describe = vendor_describe};
    static xua_usb_function_t *const fns3[] = {&audio.fn, &dfu.fn, &vendor};
    xua_usb_device_config_t dev = dev_2AMi2o2;
    dev.functions = fns3;
    dev.n_functions = 3;

    xua_usb_descriptors_t d;
    xua_uac2_function_init(&audio, &uac2_cfg_2AMi2o2, 0, 0, 0);
    xua_dfu_function_init(&dfu, "XMOS DFU", "{89C14132-D389-4FF7-944E-2E33379BB59D}", 0, 0, false);
    CHECK(xua_usb_build_descriptors(&dev, true, buf, sizeof(buf), &d));

    CHECK_EQ(d.config[4], 5);                                   /* bNumInterfaces */
    CHECK_EQ(d.config[2] | (d.config[3] << 8), d.config_len);    /* wTotalLength */
    CHECK_EQ(vendor.first_interface, 4);
    CHECK_EQ(d.config[d.config_len - 14 + 2], 0x02);            /* Vendor OUT ep after audio's */
    CHECK_EQ(d.config[d.config_len - 7 + 2], 0x83);             /* Vendor IN ep after feedback */
}

static void test_overflow_detected(void)
{
    uint8_t buf[64];
    xua_usb_descriptors_t d;
    xua_uac2_function_init(&audio, &uac2_cfg_2AMi2o2, 0, 0, 0);
    xua_dfu_function_init(&dfu, "XMOS DFU", "{89C14132-D389-4FF7-944E-2E33379BB59D}", 0, 0, false);
    CHECK(!xua_usb_build_descriptors(&dev_2AMi2o2, true, buf, sizeof(buf), &d));
}

static void test_msos(void)
{
    static uint8_t buf[1024];
    xua_usb_descriptors_t d;
    build_2AMi2o2(true, buf, sizeof(buf), &d);

    /* Composite: set header + config subset + one function subset (DFU, interface 3) */
    CHECK_EQ(d.msos_len, 10 + 8 + 8 + 20 + 132);
    CHECK_EQ(d.msos[8] | (d.msos[9] << 8), d.msos_len);
    CHECK_EQ(d.msos[10 + 2], 0x01);                     /* Config subset */
    CHECK_EQ(d.msos[18 + 2], 0x02);                     /* Function subset */
    CHECK_EQ(d.msos[18 + 4], 3);                        /* bFirstInterface = DFU */
    CHECK(memcmp(&d.msos[26 + 4], "WINUSB\0\0", 8) == 0);
    CHECK_EQ(d.msos[46 + 4], 7);                        /* REG_MULTI_SZ */
    CHECK_EQ(d.msos[46 + 8], 'D');
    CHECK_EQ(d.msos[46 + 50], 80);                      /* wPropertyDataLength */
    CHECK_EQ(d.msos[46 + 52], (int)'{');
    CHECK_EQ(d.msos[46 + 52 + 2 * 37], (int)'}');

    CHECK_EQ(d.bos_len, 33);
    CHECK_EQ(d.bos[5 + 24] | (d.bos[5 + 25] << 8), d.msos_len);
    CHECK_EQ(d.bos[5 + 26], 0x20);
    CHECK_EQ(d.device[2], 0x01);                        /* bcdUSB 2.01 */
    CHECK_EQ(d.device[3], 0x02);

    /* DFU mode: single interface -> simple (no subsets) form, class 0 */
    static xua_dfu_function_t dfu_mode;
    static xua_usb_function_t *const fns_dfu[] = {&dfu_mode.fn};
    xua_dfu_function_init(&dfu_mode, "XMOS DFU", "{89C14132-D389-4FF7-944E-2E33379BB59D}", 0, 0, true);
    xua_usb_device_config_t dev = dev_2AMi2o2;
    dev.functions = fns_dfu;
    dev.n_functions = 1;
    dev.misc_class = false;
    CHECK(xua_usb_build_descriptors(&dev, true, buf, sizeof(buf), &d));
    CHECK_EQ(d.msos_len, 10 + 20 + 132);
    CHECK_EQ(d.device[4], 0);
    CHECK_EQ(d.config[9 + 7], 0x02);                    /* DFU-mode protocol */
}

void run_descriptor_tests(void)
{
    RUN(test_msos);
    RUN(test_matches_original_xc_descriptors);
    RUN(test_full_speed_variant);
    RUN(test_composite_extension);
    RUN(test_overflow_detected);
}

/* XUD sends control data with word loads: every buffer we hand it must be aligned */
static void test_buffers_word_aligned(void)
{
    static xua_usb_descriptors_t d;
    CHECK(((uintptr_t)d.device & 3) == 0);
    CHECK(((uintptr_t)d.bos & 3) == 0);
    CHECK(((uintptr_t)d.msos & 3) == 0);
}

void run_descriptor_tests2(void)
{
    RUN(test_buffers_word_aligned);
}
