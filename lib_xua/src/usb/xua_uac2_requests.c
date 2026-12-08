// Copyright 2026 XMOS LIMITED.
// This Software is subject to the terms of the XMOS Public Licence: Version 1.
/**
 * @file xua_uac2_requests.c
 * @brief Control requests for the UAC2 function: streaming interface
 *        selection, clock source/selector and feature unit (volume/mute).
 */
#include <string.h>
#include <xcore/hwtimer.h>
#include "xud_device.h"
#include "xua_ep0.h"
#include "xua_uac2_function.h"
#include "xua_stream_ctl.h"
#include "xua_volume.h"

void UserAudioStreamState(int inputActive, int outputActive);

/* UAC2 request codes and control selectors */
#define UAC2_CUR                    (0x01)
#define UAC2_RANGE                  (0x02)
#define UAC2_CS_SAM_FREQ            (0x01)
#define UAC2_CS_CLOCK_VALID         (0x02)
#define UAC2_CX_CLOCK_SELECTOR      (0x01)
#define UAC2_FU_MUTE                (0x01)
#define UAC2_FU_VOLUME              (0x02)
#define UAC2_FORMAT_TYPE_I_PCM      (0x01)

/* Time for feedback to settle after a rate change before completing the request */
#define FEEDBACK_SETTLE_TICKS_HS    (2000000)   /* 20ms */
#define FEEDBACK_SETTLE_TICKS_FS    (20000000)  /* 200ms */

static inline void put16(uint8_t *p, uint16_t v) { p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); }
static inline void put32(uint8_t *p, uint32_t v) { put16(p, (uint16_t)v); put16(p + 2, (uint16_t)(v >> 16)); }
static inline uint32_t get32(const uint8_t *p) { return p[0] | (p[1] << 8) | (p[2] << 16) | ((uint32_t)p[3] << 24); }

/* ------------------------------------------------------------ helpers */

static void stream_ctl(xua_uac2_function_t *f, unsigned cmd, const uint32_t *args, unsigned n)
{
    if (f->c_stream_ctl)
    {
        xua_stream_ctl_send(f->c_stream_ctl, cmd, args, n);
    }
}

static void notify_user_stream_state(const xua_uac2_function_t *f)
{
    UserAudioStreamState(f->alt_in > 0, f->alt_out > 0);
}

/* Host selected an alternate setting on one of our streaming interfaces */
static void set_stream_alt(xua_uac2_function_t *f, bool is_out, uint8_t alt)
{
    const xua_uac2_dir_config_t *dir = is_out ? &f->cfg->out : &f->cfg->in;
    uint8_t *cur = is_out ? &f->alt_out : &f->alt_in;

    if (alt > dir->n_formats || alt == *cur)
    {
        return;
    }
    *cur = alt;

    if (alt)
    {
        const xua_uac2_format_t *fmt = &dir->formats[alt - 1];
        const uint32_t args[4] = {UAC2_FORMAT_TYPE_I_PCM, dir->chans, fmt->subslot_bytes, fmt->resolution_bits};
        stream_ctl(f, is_out ? XUA_STREAM_CTL_OUTPUT_START : XUA_STREAM_CTL_INPUT_START, args, 4);
    }
    else
    {
        stream_ctl(f, is_out ? XUA_STREAM_CTL_OUTPUT_STOP : XUA_STREAM_CTL_INPUT_STOP, 0, 0);
    }
    notify_user_stream_state(f);
}

static bool rate_supported(const xua_uac2_function_t *f, uint32_t rate)
{
    const uint32_t max = f->high_speed ? f->cfg->max_rate : f->cfg->max_rate_fs;
    return rate >= f->cfg->min_rate && rate <= max;
}

static void set_sample_rate(xua_uac2_function_t *f, uint32_t rate)
{
    if (rate == f->sample_rate || !rate_supported(f, rate))
    {
        return;
    }
    f->sample_rate = rate;
    stream_ctl(f, XUA_STREAM_CTL_SET_SAMPLE_FREQ, &rate, 1);     /* Returns once clocks are stable */

    /* Let the feedback settle before the host starts streaming */
    hwtimer_t t = hwtimer_alloc();
    hwtimer_delay(t, f->high_speed ? FEEDBACK_SETTLE_TICKS_HS : FEEDBACK_SETTLE_TICKS_FS);
    hwtimer_free(t);
}

/* Supported rates as a UAC2 RANGE block: low rates, then 44.1k/48k families */
static unsigned rate_ranges(const xua_uac2_function_t *f, uint8_t *buf)
{
    static const uint32_t low_rates[] = {8000, 11025, 12000, 16000, 32000};
    unsigned n = 0;
    uint8_t *p = buf + 2;

    for (unsigned i = 0; i < sizeof(low_rates) / sizeof(low_rates[0]); i++)
    {
        if (rate_supported(f, low_rates[i]))
        {
            put32(p, low_rates[i]); put32(p + 4, low_rates[i]); put32(p + 8, 0);
            p += 12; n++;
        }
    }
    for (uint32_t r44 = 44100, r48 = 48000; r44 <= 768000; r44 *= 2, r48 *= 2)
    {
        if (rate_supported(f, r44)) { put32(p, r44); put32(p + 4, r44); put32(p + 8, 0); p += 12; n++; }
        if (rate_supported(f, r48)) { put32(p, r48); put32(p + 4, r48); put32(p + 8, 0); p += 12; n++; }
    }
    put16(buf, (uint16_t)n);
    return (unsigned)(p - buf);
}

/* Recompute the linear multipliers after a volume/mute change */
static void update_volume(xua_uac2_function_t *f, bool is_out, unsigned chan)
{
    const xua_uac2_dir_config_t *dir = is_out ? &f->cfg->out : &f->cfg->in;
    const int16_t *vols = is_out ? f->vols_out : f->vols_in;
    const uint8_t *mutes = is_out ? f->mutes_out : f->mutes_in;
    volatile uint32_t *mult = is_out ? f->vol_out : f->vol_in;

    if (mult == 0)
    {
        return;
    }
    const unsigned first = chan ? chan : 1;              /* Master (0) affects all channels */
    const unsigned last = chan ? chan : dir->chans;
    for (unsigned ch = first; ch <= last; ch++)
    {
        mult[ch - 1] = xua_volume_mult(vols[0], vols[ch], mutes[0], mutes[ch]);
    }
}

/* ------------------------------------------------------------ entities */

static int clock_source_request(xua_uac2_function_t *f, xua_ep0_t *ep0, const USB_SetupPacket_t *sp)
{
    const unsigned cs = sp->wValue >> 8;
    uint8_t buf[256] XUA_USB_ALIGNED;
    unsigned len;

    if (sp->bRequest == UAC2_CUR && cs == UAC2_CS_SAM_FREQ)
    {
        if (!XUA_REQ_DIR_IN(sp))
        {
            XUD_Result_t r = xua_ep0_get_data(ep0, buf, &len);
            if (r != XUD_RES_OKAY)
            {
                return r;
            }
            if (len == 4)
            {
                set_sample_rate(f, get32(buf));
            }
            return xua_ep0_ack(ep0);
        }
        put32(buf, f->sample_rate);
        return xua_ep0_send(ep0, buf, 4, sp->wLength);
    }
    if (sp->bRequest == UAC2_CUR && cs == UAC2_CS_CLOCK_VALID && XUA_REQ_DIR_IN(sp))
    {
        buf[0] = 1;                                     /* Internal clock: always valid */
        return xua_ep0_send(ep0, buf, 1, sp->wLength);
    }
    if (sp->bRequest == UAC2_RANGE && cs == UAC2_CS_SAM_FREQ && XUA_REQ_DIR_IN(sp))
    {
        return xua_ep0_send(ep0, buf, rate_ranges(f, buf), sp->wLength);
    }
    return XUA_REQ_NOT_HANDLED;
}

static int clock_selector_request(xua_uac2_function_t *f, xua_ep0_t *ep0, const USB_SetupPacket_t *sp)
{
    (void)f;
    uint8_t buf[4] XUA_USB_ALIGNED;
    unsigned len;

    if (sp->bRequest != UAC2_CUR || (sp->wValue >> 8) != UAC2_CX_CLOCK_SELECTOR)
    {
        return XUA_REQ_NOT_HANDLED;
    }
    if (XUA_REQ_DIR_IN(sp))
    {
        buf[0] = 1;                                     /* Only one clock source */
        return xua_ep0_send(ep0, buf, 1, sp->wLength);
    }
    XUD_Result_t r = xua_ep0_get_data(ep0, buf, &len);
    if (r != XUD_RES_OKAY)
    {
        return r;
    }
    return (len == 1 && buf[0] == 1) ? xua_ep0_ack(ep0) : XUA_REQ_NOT_HANDLED;
}

static int feature_unit_request(xua_uac2_function_t *f, xua_ep0_t *ep0, const USB_SetupPacket_t *sp, bool is_out)
{
    const xua_uac2_dir_config_t *dir = is_out ? &f->cfg->out : &f->cfg->in;
    int16_t *vols = is_out ? f->vols_out : f->vols_in;
    uint8_t *mutes = is_out ? f->mutes_out : f->mutes_in;
    const unsigned cs = sp->wValue >> 8;
    const unsigned ch = sp->wValue & 0xff;
    uint8_t buf[8] XUA_USB_ALIGNED;
    unsigned len;

    if (!dir->volume || ch > dir->chans)
    {
        return XUA_REQ_NOT_HANDLED;
    }

    if (sp->bRequest == UAC2_RANGE && cs == UAC2_FU_VOLUME && XUA_REQ_DIR_IN(sp))
    {
        put16(buf, 1);                                  /* One sub-range */
        put16(buf + 2, f->cfg->vol_min);
        put16(buf + 4, f->cfg->vol_max);
        put16(buf + 6, f->cfg->vol_res);
        return xua_ep0_send(ep0, buf, 8, sp->wLength);
    }
    if (sp->bRequest != UAC2_CUR || (cs != UAC2_FU_VOLUME && cs != UAC2_FU_MUTE))
    {
        return XUA_REQ_NOT_HANDLED;
    }

    if (XUA_REQ_DIR_IN(sp))
    {
        if (cs == UAC2_FU_VOLUME)
        {
            put16(buf, (uint16_t)vols[ch]);
            return xua_ep0_send(ep0, buf, 2, sp->wLength);
        }
        buf[0] = mutes[ch];
        return xua_ep0_send(ep0, buf, 1, sp->wLength);
    }

    XUD_Result_t r = xua_ep0_get_data(ep0, buf, &len);
    if (r != XUD_RES_OKAY)
    {
        return r;
    }
    if (cs == UAC2_FU_VOLUME && len >= 2)
    {
        vols[ch] = (int16_t)(buf[0] | (buf[1] << 8));
    }
    else if (cs == UAC2_FU_MUTE && len >= 1)
    {
        mutes[ch] = buf[0];
    }
    update_volume(f, is_out, ch);
    return xua_ep0_ack(ep0);
}

/* ------------------------------------------------------------ hooks */

XUA_FN_REQUEST int xua_uac2_request(xua_usb_function_t *fn, struct xua_ep0 *ep0, const struct USB_SetupPacket *sp)
{
    xua_uac2_function_t *f = (xua_uac2_function_t *)fn;
    const unsigned intf = XUA_REQ_INTERFACE(sp);

    /* SET_INTERFACE: start/stop streams, then let the standard handler record and ack it */
    if (XUA_REQ_TYPE(sp) == USB_BM_REQTYPE_TYPE_STANDARD &&
        XUA_REQ_RECIPIENT(sp) == USB_BM_REQTYPE_RECIP_INTER &&
        !XUA_REQ_DIR_IN(sp) && sp->bRequest == USB_SET_INTERFACE)
    {
        if (intf == f->if_out)
        {
            set_stream_alt(f, true, (uint8_t)sp->wValue);
        }
        else if (intf == f->if_in)
        {
            set_stream_alt(f, false, (uint8_t)sp->wValue);
        }
        return XUA_REQ_NOT_HANDLED;
    }

    /* Class requests to entities on our AudioControl interface */
    if (XUA_REQ_TYPE(sp) != USB_BM_REQTYPE_TYPE_CLASS ||
        XUA_REQ_RECIPIENT(sp) != USB_BM_REQTYPE_RECIP_INTER ||
        intf != f->if_control)
    {
        return XUA_REQ_NOT_HANDLED;
    }

    switch (XUA_REQ_ENTITY(sp))
    {
        case XUA_UAC2_ID_CLKSRC_INT: return clock_source_request(f, ep0, sp);
        case XUA_UAC2_ID_CLKSEL:     return clock_selector_request(f, ep0, sp);
        case XUA_UAC2_ID_FU_OUT:     return feature_unit_request(f, ep0, sp, true);
        case XUA_UAC2_ID_FU_IN:      return feature_unit_request(f, ep0, sp, false);
        default:                     return XUA_REQ_NOT_HANDLED;
    }
}

XUA_FN_BUS_RESET void xua_uac2_bus_reset(xua_usb_function_t *fn, bool high_speed)
{
    xua_uac2_function_t *f = (xua_uac2_function_t *)fn;
    f->high_speed = high_speed;

    /* A reset deselects all alternate settings: stop any running streams */
    set_stream_alt(f, true, 0);
    set_stream_alt(f, false, 0);
}
