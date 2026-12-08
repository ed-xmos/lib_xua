// Copyright 2026 XMOS LIMITED.
// This Software is subject to the terms of the XMOS Public Licence: Version 1.
/**
 * @file xua_uac2_desc.c
 * @brief Descriptor generation for the UAC2 function. Pure C (host tested).
 */
#include <string.h>
#include "xua_uac2_function.h"

/* UAC2 constants */
#define UAC2_CLASS_AUDIO            (0x01)
#define UAC2_SUBCLASS_CONTROL       (0x01)
#define UAC2_SUBCLASS_STREAMING     (0x02)
#define UAC2_PROTOCOL_IP_2_0        (0x20)
#define UAC2_AC_HEADER              (0x01)
#define UAC2_AC_INPUT_TERMINAL      (0x02)
#define UAC2_AC_OUTPUT_TERMINAL     (0x03)
#define UAC2_AC_FEATURE_UNIT        (0x06)
#define UAC2_AC_CLOCK_SOURCE        (0x0A)
#define UAC2_AC_CLOCK_SELECTOR      (0x0B)
#define UAC2_AS_GENERAL             (0x01)
#define UAC2_AS_FORMAT_TYPE         (0x02)
#define UAC2_EP_GENERAL             (0x01)
#define UAC2_TERMINAL_USB_STREAMING (0x0101)
#define UAC2_CATEGORY_IO_BOX        (0x08)
#define UAC2_FORMAT_TYPE_I          (0x01)
#define UAC2_FORMAT_PCM             (0x00000001)

/* Provided by xua_uac2_requests.c (or a host test stub) */
XUA_FN_REQUEST int xua_uac2_request(xua_usb_function_t *f, struct xua_ep0 *ep0, const struct USB_SetupPacket *sp);
XUA_FN_BUS_RESET void xua_uac2_bus_reset(xua_usb_function_t *f, bool high_speed);

static inline uint32_t frames_per_sec(bool hs)
{
    return hs ? 8000 : 1000;
}

uint16_t xua_uac2_max_packet(const xua_uac2_config_t *cfg, const xua_uac2_dir_config_t *dir,
                             uint8_t subslot_bytes, bool high_speed)
{
    const uint32_t fps = frames_per_sec(high_speed);
    const uint32_t max_rate = high_speed ? cfg->max_rate : cfg->max_rate_fs;
    /* Up to one extra sample per (micro)frame for rate adaptation */
    const uint32_t samples = (max_rate + fps - 1) / fps + 1;
    return (uint16_t)(samples * dir->chans * subslot_bytes);
}

/* ---------------------------------------------------- AudioControl entities */

static void clock_source(xua_desc_builder_t *b, const xua_uac2_config_t *cfg)
{
    xua_desc_u8(b, 8);
    xua_desc_u8(b, XUA_DESC_CS_INTERFACE);
    xua_desc_u8(b, UAC2_AC_CLOCK_SOURCE);
    xua_desc_u8(b, XUA_UAC2_ID_CLKSRC_INT);
    xua_desc_u8(b, 0x03);               /* Internal programmable clock */
    xua_desc_u8(b, 0x07);               /* Frequency r/w, validity r */
    xua_desc_u8(b, 0);                  /* bAssocTerminal */
    xua_desc_u8(b, xua_desc_string(b, cfg->clock_source_name));
}

static void clock_selector(xua_desc_builder_t *b, const xua_uac2_config_t *cfg)
{
    xua_desc_u8(b, 8);
    xua_desc_u8(b, XUA_DESC_CS_INTERFACE);
    xua_desc_u8(b, UAC2_AC_CLOCK_SELECTOR);
    xua_desc_u8(b, XUA_UAC2_ID_CLKSEL);
    xua_desc_u8(b, 1);                  /* bNrInPins */
    xua_desc_u8(b, XUA_UAC2_ID_CLKSRC_INT);
    xua_desc_u8(b, 0x03);               /* Selector r/w */
    xua_desc_u8(b, xua_desc_string(b, cfg->clock_selector_name));
}

static uint8_t channel_names(xua_desc_builder_t *b, const xua_uac2_dir_config_t *dir)
{
    return xua_desc_string_block(b, dir->channel_names, dir->chans);
}

static void input_terminal(xua_desc_builder_t *b, uint8_t id, uint16_t type,
                           const xua_uac2_dir_config_t *dir, uint32_t channel_config, uint8_t i_terminal)
{
    xua_desc_u8(b, 17);
    xua_desc_u8(b, XUA_DESC_CS_INTERFACE);
    xua_desc_u8(b, UAC2_AC_INPUT_TERMINAL);
    xua_desc_u8(b, id);
    xua_desc_u16(b, type);
    xua_desc_u8(b, 0);                  /* bAssocTerminal */
    xua_desc_u8(b, XUA_UAC2_ID_CLKSEL);
    xua_desc_u8(b, dir->chans);
    xua_desc_u32(b, channel_config);
    xua_desc_u8(b, channel_names(b, dir));
    xua_desc_u16(b, 0);                 /* bmControls */
    xua_desc_u8(b, i_terminal);
}

static void feature_unit(xua_desc_builder_t *b, uint8_t id, uint8_t source, const xua_uac2_dir_config_t *dir)
{
    const uint16_t at = xua_desc_begin(b, XUA_DESC_CS_INTERFACE);
    xua_desc_u8(b, UAC2_AC_FEATURE_UNIT);
    xua_desc_u8(b, id);
    xua_desc_u8(b, source);
    const uint32_t controls = dir->volume ? 0x0000000F : 0;  /* Mute + volume, r/w */
    for (unsigned ch = 0; ch <= dir->chans; ch++)          /* [0] = master */
    {
        xua_desc_u32(b, controls);
    }
    xua_desc_u8(b, 0);                  /* iFeature */
    xua_desc_end(b, at);
}

static void output_terminal(xua_desc_builder_t *b, uint8_t id, uint16_t type, uint8_t source, uint8_t i_terminal)
{
    xua_desc_u8(b, 12);
    xua_desc_u8(b, XUA_DESC_CS_INTERFACE);
    xua_desc_u8(b, UAC2_AC_OUTPUT_TERMINAL);
    xua_desc_u8(b, id);
    xua_desc_u16(b, type);
    xua_desc_u8(b, 0);                  /* bAssocTerminal */
    xua_desc_u8(b, source);
    xua_desc_u8(b, XUA_UAC2_ID_CLKSEL);
    xua_desc_u16(b, 0);                 /* bmControls */
    xua_desc_u8(b, i_terminal);
}

static void audio_control_interface(xua_uac2_function_t *f, xua_desc_builder_t *b)
{
    const xua_uac2_config_t *cfg = f->cfg;

    xua_desc_interface(b, f->if_control, 0, 0, UAC2_CLASS_AUDIO, UAC2_SUBCLASS_CONTROL,
                       UAC2_PROTOCOL_IP_2_0, xua_desc_string(b, cfg->function_name));

    /* Class-specific AC header; wTotalLength patched at the end */
    const uint16_t hdr = b->len;
    xua_desc_u8(b, 9);
    xua_desc_u8(b, XUA_DESC_CS_INTERFACE);
    xua_desc_u8(b, UAC2_AC_HEADER);
    xua_desc_u16(b, 0x0200);            /* bcdADC */
    xua_desc_u8(b, UAC2_CATEGORY_IO_BOX);
    xua_desc_u16(b, 0);                 /* wTotalLength */
    xua_desc_u8(b, 0);                  /* bmControls */

    clock_source(b, cfg);
    clock_selector(b, cfg);

    if (cfg->out.chans)
    {
        input_terminal(b, XUA_UAC2_ID_IT_USB_OUT, UAC2_TERMINAL_USB_STREAMING, &cfg->out,
                       cfg->out.channel_config, xua_desc_string(b, cfg->out.terminal_name));
        feature_unit(b, XUA_UAC2_ID_FU_OUT, XUA_UAC2_ID_IT_USB_OUT, &cfg->out);
        output_terminal(b, XUA_UAC2_ID_OT_OUT, cfg->out.terminal_type, XUA_UAC2_ID_FU_OUT, 0);
    }
    if (cfg->in.chans)
    {
        input_terminal(b, XUA_UAC2_ID_IT_IN, cfg->in.terminal_type, &cfg->in,
                       cfg->in.channel_config, 0);
        feature_unit(b, XUA_UAC2_ID_FU_IN, XUA_UAC2_ID_IT_IN, &cfg->in);
        output_terminal(b, XUA_UAC2_ID_OT_USB_IN, UAC2_TERMINAL_USB_STREAMING, XUA_UAC2_ID_FU_IN,
                        xua_desc_string(b, cfg->in.terminal_name));
    }

    xua_desc_patch_u16(b, hdr + 6, (uint16_t)(b->len - hdr));
}

/* ---------------------------------------------------- AudioStreaming */

static void streaming_interface(xua_uac2_function_t *f, xua_desc_builder_t *b, bool is_out)
{
    const xua_uac2_config_t *cfg = f->cfg;
    const xua_uac2_dir_config_t *dir = is_out ? &cfg->out : &cfg->in;
    const uint8_t iface = is_out ? f->if_out : f->if_in;
    const uint8_t i_name = xua_desc_string(b, dir->interface_name);
    const bool fb = is_out && cfg->feedback_ep && cfg->async;

    /* Alt 0: zero bandwidth */
    xua_desc_interface(b, iface, 0, 0, UAC2_CLASS_AUDIO, UAC2_SUBCLASS_STREAMING, UAC2_PROTOCOL_IP_2_0, i_name);

    for (uint8_t alt = 1; alt <= dir->n_formats; alt++)
    {
        const xua_uac2_format_t *fmt = &dir->formats[alt - 1];

        xua_desc_interface(b, iface, alt, fb ? 2 : 1, UAC2_CLASS_AUDIO, UAC2_SUBCLASS_STREAMING,
                           UAC2_PROTOCOL_IP_2_0, i_name);

        /* AS general */
        xua_desc_u8(b, 16);
        xua_desc_u8(b, XUA_DESC_CS_INTERFACE);
        xua_desc_u8(b, UAC2_AS_GENERAL);
        xua_desc_u8(b, is_out ? XUA_UAC2_ID_IT_USB_OUT : XUA_UAC2_ID_OT_USB_IN);
        xua_desc_u8(b, 0);              /* bmControls */
        xua_desc_u8(b, UAC2_FORMAT_TYPE_I);
        xua_desc_u32(b, UAC2_FORMAT_PCM);
        xua_desc_u8(b, dir->chans);
        xua_desc_u32(b, dir->channel_config);
        xua_desc_u8(b, channel_names(b, dir));

        /* Format type I */
        xua_desc_u8(b, 6);
        xua_desc_u8(b, XUA_DESC_CS_INTERFACE);
        xua_desc_u8(b, UAC2_AS_FORMAT_TYPE);
        xua_desc_u8(b, UAC2_FORMAT_TYPE_I);
        xua_desc_u8(b, fmt->subslot_bytes);
        xua_desc_u8(b, fmt->resolution_bits);

        /* Data endpoint */
        const uint8_t sync = cfg->async ? XUA_EP_SYNC_ASYNC : XUA_EP_SYNC_SYNC;
        xua_desc_endpoint(b, is_out ? f->ep_out : f->ep_in, XUA_EP_ISO | sync,
                          xua_uac2_max_packet(cfg, dir, fmt->subslot_bytes, b->high_speed), 1);

        /* Class-specific endpoint */
        xua_desc_u8(b, 8);
        xua_desc_u8(b, XUA_DESC_CS_ENDPOINT);
        xua_desc_u8(b, UAC2_EP_GENERAL);
        xua_desc_u8(b, 0);              /* bmAttributes */
        xua_desc_u8(b, 0);              /* bmControls */
        xua_desc_u8(b, 0);              /* bLockDelayUnits */
        xua_desc_u16(b, 0);             /* wLockDelay */

        if (fb)
        {
            /* Feedback: 16.16 every 8 microframes at HS, 10.14 every frame at FS */
            xua_desc_endpoint(b, f->ep_fb, XUA_EP_ISO | XUA_EP_USAGE_FEEDBACK,
                              b->high_speed ? 4 : 3, b->high_speed ? 4 : 1);
        }
    }
}

/* ---------------------------------------------------- function hooks */

static XUA_FN_DESCRIBE void uac2_describe(xua_usb_function_t *fn, xua_desc_builder_t *b)
{
    xua_uac2_function_t *f = (xua_uac2_function_t *)fn;
    const xua_uac2_config_t *cfg = f->cfg;

    /* Fixed allocation order: interfaces control, out, in; endpoints
     * OUT data, IN data, IN feedback. */
    f->if_control = xua_desc_alloc_interface(b);
    f->if_out = cfg->out.chans ? xua_desc_alloc_interface(b) : 0xFF;
    f->if_in = cfg->in.chans ? xua_desc_alloc_interface(b) : 0xFF;
    f->ep_out = cfg->out.chans ? xua_desc_alloc_ep_out(b) : 0;
    f->ep_in = cfg->in.chans ? xua_desc_alloc_ep_in(b) : 0;
    f->ep_fb = (cfg->out.chans && cfg->feedback_ep && cfg->async) ? xua_desc_alloc_ep_in(b) : 0;

    const uint8_t n_if = (uint8_t)(1 + (cfg->out.chans ? 1 : 0) + (cfg->in.chans ? 1 : 0));
    xua_desc_iad(b, f->if_control, n_if, UAC2_CLASS_AUDIO, 0, UAC2_PROTOCOL_IP_2_0, 0);

    audio_control_interface(f, b);
    if (cfg->out.chans)
    {
        streaming_interface(f, b, true);
    }
    if (cfg->in.chans)
    {
        streaming_interface(f, b, false);
    }
}

void xua_uac2_function_init(xua_uac2_function_t *f, const xua_uac2_config_t *cfg,
                            unsigned c_stream_ctl, volatile uint32_t *vol_out, volatile uint32_t *vol_in)
{
    memset(f, 0, sizeof(*f));
    f->fn.describe = uac2_describe;
    f->fn.request = xua_uac2_request;
    f->fn.bus_reset = xua_uac2_bus_reset;
    f->cfg = cfg;
    f->c_stream_ctl = c_stream_ctl;
    f->vol_out = vol_out;
    f->vol_in = vol_in;
    f->sample_rate = cfg->default_rate;
    f->high_speed = true;
}
