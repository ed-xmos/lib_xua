// Copyright 2026 XMOS LIMITED.
// This Software is subject to the terms of the XMOS Public Licence: Version 1.
/**
 * @file xua_uac1_desc.c
 * @brief Descriptor generation for the UAC1 function. Pure C (host tested).
 */
#include <string.h>
#include "xua_uac1_function.h"

#define UAC1_CLASS_AUDIO            (0x01)
#define UAC1_SUBCLASS_CONTROL       (0x01)
#define UAC1_SUBCLASS_STREAMING     (0x02)
#define UAC1_AC_HEADER              (0x01)
#define UAC1_AC_INPUT_TERMINAL      (0x02)
#define UAC1_AC_OUTPUT_TERMINAL     (0x03)
#define UAC1_AC_FEATURE_UNIT        (0x06)
#define UAC1_AS_GENERAL             (0x01)
#define UAC1_AS_FORMAT_TYPE         (0x02)
#define UAC1_EP_GENERAL             (0x01)
#define UAC1_TERMINAL_USB_STREAMING (0x0101)
#define UAC1_FORMAT_TYPE_I          (0x01)
#define UAC1_FORMAT_PCM             (0x0001)
#define UAC1_FU_MUTE_VOLUME         (0x03)
#define UAC1_EP_SAMPLING_FREQ_CTL   (0x01)
#define UAC1_FEEDBACK_REFRESH_LOG2  (4)         /* Feedback every 2^4 = 16 ms */

XUA_FN_REQUEST int xua_uac1_request(xua_usb_function_t *f, struct xua_ep0 *ep0, const struct USB_SetupPacket *sp);
XUA_FN_BUS_RESET void xua_uac1_bus_reset(xua_usb_function_t *f, bool high_speed);

unsigned xua_uac1_rate_list(const xua_uac1_config_t *cfg, uint32_t rates[XUA_UAC1_MAX_RATES])
{
    static const uint32_t standard[] = {8000, 11025, 12000, 16000, 32000, 44100, 48000, 88200, 96000};
    uint32_t found[XUA_UAC1_MAX_RATES];
    unsigned n = 0;

    for (unsigned i = 0; i < sizeof(standard) / sizeof(standard[0]); i++)
    {
        if (standard[i] >= cfg->min_rate && standard[i] <= cfg->max_rate)
        {
            found[n++] = standard[i];
        }
    }

    /* Windows mis-enumerates with fewer than 3 discrete rates: repeat the max first */
    unsigned out = 0;
    for (unsigned pad = n; pad < 3; pad++)
    {
        rates[out++] = cfg->max_rate;
    }
    for (unsigned i = 0; i < n; i++)
    {
        rates[out++] = found[i];
    }
    return out;
}

uint16_t xua_uac1_max_packet(const xua_uac1_config_t *cfg, const xua_uac_dir_config_t *dir, uint8_t subslot_bytes)
{
    /* Full-speed: 1ms frames, one extra sample of headroom */
    const uint32_t samples = (cfg->max_rate + 999) / 1000 + 1;
    return (uint16_t)(samples * dir->chans * subslot_bytes);
}

/* 9-byte audio endpoint descriptor (standard + bRefresh, bSynchAddress) */
static void audio_endpoint(xua_desc_builder_t *b, uint8_t address, uint8_t attributes, uint16_t max_packet,
                           uint8_t refresh, uint8_t synch_address)
{
    xua_desc_u8(b, 9);
    xua_desc_u8(b, XUA_DESC_ENDPOINT);
    xua_desc_u8(b, address);
    xua_desc_u8(b, attributes);
    xua_desc_u16(b, max_packet);
    xua_desc_u8(b, 1);                  /* bInterval: every frame */
    xua_desc_u8(b, refresh);
    xua_desc_u8(b, synch_address);
}

/* ---------------------------------------------------- AudioControl entities */

static void input_terminal(xua_desc_builder_t *b, uint8_t id, uint16_t type, const xua_uac_dir_config_t *dir)
{
    xua_desc_u8(b, 12);
    xua_desc_u8(b, XUA_DESC_CS_INTERFACE);
    xua_desc_u8(b, UAC1_AC_INPUT_TERMINAL);
    xua_desc_u8(b, id);
    xua_desc_u16(b, type);
    xua_desc_u8(b, 0);                  /* bAssocTerminal */
    xua_desc_u8(b, dir->chans);
    xua_desc_u16(b, (uint16_t)dir->channel_config);
    xua_desc_u8(b, xua_desc_string_block(b, dir->channel_names, dir->chans));
    xua_desc_u8(b, xua_desc_string(b, dir->terminal_name));
}

static void output_terminal(xua_desc_builder_t *b, uint8_t id, uint16_t type, uint8_t assoc, uint8_t source)
{
    xua_desc_u8(b, 9);
    xua_desc_u8(b, XUA_DESC_CS_INTERFACE);
    xua_desc_u8(b, UAC1_AC_OUTPUT_TERMINAL);
    xua_desc_u8(b, id);
    xua_desc_u16(b, type);
    xua_desc_u8(b, assoc);
    xua_desc_u8(b, source);
    xua_desc_u8(b, 0);                  /* iTerminal */
}

static void feature_unit(xua_desc_builder_t *b, uint8_t id, uint8_t source, const xua_uac_dir_config_t *dir)
{
    const uint16_t at = xua_desc_begin(b, XUA_DESC_CS_INTERFACE);
    xua_desc_u8(b, UAC1_AC_FEATURE_UNIT);
    xua_desc_u8(b, id);
    xua_desc_u8(b, source);
    xua_desc_u8(b, 1);                  /* bControlSize */
    xua_desc_u8(b, 0);                  /* Master: no controls */
    for (unsigned ch = 1; ch <= dir->chans; ch++)
    {
        xua_desc_u8(b, dir->volume ? UAC1_FU_MUTE_VOLUME : 0);
    }
    xua_desc_u8(b, 0);                  /* iFeature */
    xua_desc_end(b, at);
}

static void audio_control_interface(xua_uac1_function_t *f, xua_desc_builder_t *b)
{
    const xua_uac1_config_t *cfg = f->cfg;
    const uint8_t n_streaming = (uint8_t)((cfg->out.chans ? 1 : 0) + (cfg->in.chans ? 1 : 0));

    xua_desc_interface(b, f->if_control, 0, 0, UAC1_CLASS_AUDIO, UAC1_SUBCLASS_CONTROL, 0,
                       xua_desc_string(b, cfg->function_name));

    /* Class-specific AC header: lists the streaming interfaces */
    const uint16_t hdr = b->len;
    xua_desc_u8(b, (uint8_t)(8 + n_streaming));
    xua_desc_u8(b, XUA_DESC_CS_INTERFACE);
    xua_desc_u8(b, UAC1_AC_HEADER);
    xua_desc_u16(b, 0x0100);            /* bcdADC */
    xua_desc_u16(b, 0);                 /* wTotalLength - patched */
    xua_desc_u8(b, n_streaming);
    if (cfg->out.chans)
    {
        xua_desc_u8(b, f->if_out);
    }
    if (cfg->in.chans)
    {
        xua_desc_u8(b, f->if_in);
    }

    if (cfg->out.chans)
    {
        input_terminal(b, XUA_UAC1_ID_IT_USB_OUT, UAC1_TERMINAL_USB_STREAMING, &cfg->out);
        feature_unit(b, XUA_UAC1_ID_FU_OUT, XUA_UAC1_ID_IT_USB_OUT, &cfg->out);
        output_terminal(b, XUA_UAC1_ID_OT_OUT, cfg->out.terminal_type, 0, XUA_UAC1_ID_FU_OUT);
    }
    if (cfg->in.chans)
    {
        input_terminal(b, XUA_UAC1_ID_IT_IN, cfg->in.terminal_type, &cfg->in);
        output_terminal(b, XUA_UAC1_ID_OT_USB_IN, UAC1_TERMINAL_USB_STREAMING,
                        XUA_UAC1_ID_IT_USB_OUT, XUA_UAC1_ID_FU_IN);
        feature_unit(b, XUA_UAC1_ID_FU_IN, XUA_UAC1_ID_IT_IN, &cfg->in);
    }

    xua_desc_patch_u16(b, hdr + 5, (uint16_t)(b->len - hdr));
}

/* ---------------------------------------------------- AudioStreaming */

static void streaming_interface(xua_uac1_function_t *f, xua_desc_builder_t *b, bool is_out)
{
    const xua_uac1_config_t *cfg = f->cfg;
    const xua_uac_dir_config_t *dir = is_out ? &cfg->out : &cfg->in;
    const uint8_t iface = is_out ? f->if_out : f->if_in;
    const uint8_t i_name = xua_desc_string(b, dir->interface_name);
    const bool fb = is_out && cfg->feedback_ep && cfg->async;
    uint32_t rates[XUA_UAC1_MAX_RATES];
    const unsigned n_rates = xua_uac1_rate_list(cfg, rates);

    xua_desc_interface(b, iface, 0, 0, UAC1_CLASS_AUDIO, UAC1_SUBCLASS_STREAMING, 0, i_name);

    for (uint8_t alt = 1; alt <= dir->n_formats; alt++)
    {
        const xua_uac_format_t *fmt = &dir->formats[alt - 1];

        xua_desc_interface(b, iface, alt, fb ? 2 : 1, UAC1_CLASS_AUDIO, UAC1_SUBCLASS_STREAMING, 0, i_name);

        /* AS general */
        xua_desc_u8(b, 7);
        xua_desc_u8(b, XUA_DESC_CS_INTERFACE);
        xua_desc_u8(b, UAC1_AS_GENERAL);
        xua_desc_u8(b, is_out ? XUA_UAC1_ID_IT_USB_OUT : XUA_UAC1_ID_OT_USB_IN);
        xua_desc_u8(b, 1);              /* bDelay */
        xua_desc_u16(b, UAC1_FORMAT_PCM);

        /* Format type I with discrete rates */
        xua_desc_u8(b, (uint8_t)(8 + 3 * n_rates));
        xua_desc_u8(b, XUA_DESC_CS_INTERFACE);
        xua_desc_u8(b, UAC1_AS_FORMAT_TYPE);
        xua_desc_u8(b, UAC1_FORMAT_TYPE_I);
        xua_desc_u8(b, dir->chans);
        xua_desc_u8(b, fmt->subslot_bytes);
        xua_desc_u8(b, fmt->resolution_bits);
        xua_desc_u8(b, (uint8_t)n_rates);
        for (unsigned i = 0; i < n_rates; i++)
        {
            xua_desc_u24(b, rates[i]);
        }

        /* Data endpoint (+ class-specific endpoint with sampling frequency control) */
        const uint8_t sync = cfg->async ? XUA_EP_SYNC_ASYNC : XUA_EP_SYNC_SYNC;
        audio_endpoint(b, is_out ? f->ep_out : f->ep_in, XUA_EP_ISO | sync,
                       xua_uac1_max_packet(cfg, dir, fmt->subslot_bytes), 0, fb ? f->ep_fb : 0);

        xua_desc_u8(b, 7);
        xua_desc_u8(b, XUA_DESC_CS_ENDPOINT);
        xua_desc_u8(b, UAC1_EP_GENERAL);
        xua_desc_u8(b, UAC1_EP_SAMPLING_FREQ_CTL);
        xua_desc_u8(b, 0);              /* bLockDelayUnits */
        xua_desc_u16(b, 0);             /* wLockDelay */

        if (fb)
        {
            /* Feedback: 10.14 in 3 bytes */
            audio_endpoint(b, f->ep_fb, XUA_EP_ISO, 3, UAC1_FEEDBACK_REFRESH_LOG2, 0);
        }
    }
}

/* ---------------------------------------------------- function hooks */

static XUA_FN_DESCRIBE void uac1_describe(xua_usb_function_t *fn, xua_desc_builder_t *b)
{
    xua_uac1_function_t *f = (xua_uac1_function_t *)fn;
    const xua_uac1_config_t *cfg = f->cfg;

    /* Same allocation order as UAC2: interfaces control, out, in;
     * endpoints OUT data, IN data, IN feedback */
    f->if_control = xua_desc_alloc_interface(b);
    f->if_out = cfg->out.chans ? xua_desc_alloc_interface(b) : 0xFF;
    f->if_in = cfg->in.chans ? xua_desc_alloc_interface(b) : 0xFF;
    f->ep_out = cfg->out.chans ? xua_desc_alloc_ep_out(b) : 0;
    f->ep_in = cfg->in.chans ? xua_desc_alloc_ep_in(b) : 0;
    f->ep_fb = (cfg->out.chans && cfg->feedback_ep && cfg->async) ? xua_desc_alloc_ep_in(b) : 0;

    /* No IAD: UAC1 predates it */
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

void xua_uac1_function_init(xua_uac1_function_t *f, const xua_uac1_config_t *cfg,
                            unsigned c_stream_ctl, volatile uint32_t *vol_out, volatile uint32_t *vol_in)
{
    memset(f, 0, sizeof(*f));
    f->fn.describe = uac1_describe;
    f->fn.request = xua_uac1_request;
    f->fn.bus_reset = xua_uac1_bus_reset;
    f->cfg = cfg;
    xua_uac_state_init(&f->st, &cfg->out, &cfg->in, cfg->default_rate, c_stream_ctl, vol_out, vol_in);
    f->st.high_speed = false;
}
