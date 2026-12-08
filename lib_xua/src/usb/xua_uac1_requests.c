// Copyright 2026 XMOS LIMITED.
// This Software is subject to the terms of the XMOS Public Licence: Version 1.
/**
 * @file xua_uac1_requests.c
 * @brief Control requests for the UAC1 function: streaming interface
 *        selection, sample rate (endpoint requests) and feature unit
 *        volume/mute. The actions themselves are in xua_uac_common.c.
 */
#include "xud_device.h"
#include "xua_ep0.h"
#include "xua_uac1_function.h"

/* UAC1 request codes and control selectors */
#define UAC1_SET_CUR                (0x01)
#define UAC1_GET_CUR                (0x81)
#define UAC1_GET_MIN                (0x82)
#define UAC1_GET_MAX                (0x83)
#define UAC1_GET_RES                (0x84)
#define UAC1_EP_SAMPLING_FREQ       (0x01)
#define UAC1_FU_MUTE                (0x01)
#define UAC1_FU_VOLUME              (0x02)

static inline void put16(uint8_t *p, uint16_t v) { p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); }

static bool rate_supported(const xua_uac1_function_t *f, uint32_t rate)
{
    uint32_t rates[XUA_UAC1_MAX_RATES];
    const unsigned n = xua_uac1_rate_list(f->cfg, rates);
    for (unsigned i = 0; i < n; i++)
    {
        if (rates[i] == rate)
        {
            return true;
        }
    }
    return false;
}

/* SET/GET_CUR sampling frequency, addressed to a streaming endpoint (3 bytes) */
static int endpoint_request(xua_uac1_function_t *f, xua_ep0_t *ep0, const USB_SetupPacket_t *sp)
{
    uint8_t buf[4] XUA_USB_ALIGNED;
    unsigned len;

    if ((sp->wValue >> 8) != UAC1_EP_SAMPLING_FREQ)
    {
        return XUA_REQ_NOT_HANDLED;
    }
    if (sp->bRequest == UAC1_SET_CUR && !XUA_REQ_DIR_IN(sp))
    {
        XUD_Result_t r = xua_ep0_get_data(ep0, buf, &len);
        if (r != XUD_RES_OKAY)
        {
            return r;
        }
        const uint32_t rate = buf[0] | (buf[1] << 8) | ((uint32_t)buf[2] << 16);
        if (len == 3 && rate_supported(f, rate))
        {
            xua_uac_set_sample_rate(&f->st, rate);
        }
        return xua_ep0_ack(ep0);
    }
    if (sp->bRequest == UAC1_GET_CUR && XUA_REQ_DIR_IN(sp))
    {
        const uint32_t rate = f->st.sample_rate;
        buf[0] = (uint8_t)rate; buf[1] = (uint8_t)(rate >> 8); buf[2] = (uint8_t)(rate >> 16);
        return xua_ep0_send(ep0, buf, 3, sp->wLength);
    }
    return XUA_REQ_NOT_HANDLED;
}

static int feature_unit_request(xua_uac1_function_t *f, xua_ep0_t *ep0, const USB_SetupPacket_t *sp, bool is_out)
{
    const xua_uac_dir_config_t *dir = is_out ? &f->cfg->out : &f->cfg->in;
    const int16_t *vols = is_out ? f->st.vols_out : f->st.vols_in;
    const uint8_t *mutes = is_out ? f->st.mutes_out : f->st.mutes_in;
    const unsigned cs = sp->wValue >> 8;
    const unsigned ch = sp->wValue & 0xff;
    uint8_t buf[4] XUA_USB_ALIGNED;
    unsigned len;

    if (!dir->volume || ch == 0 || ch > dir->chans || (cs != UAC1_FU_MUTE && cs != UAC1_FU_VOLUME))
    {
        return XUA_REQ_NOT_HANDLED;     /* Only per-channel controls are described */
    }

    if (!XUA_REQ_DIR_IN(sp))
    {
        if (sp->bRequest != UAC1_SET_CUR)
        {
            return XUA_REQ_NOT_HANDLED;
        }
        XUD_Result_t r = xua_ep0_get_data(ep0, buf, &len);
        if (r != XUD_RES_OKAY)
        {
            return r;
        }
        if (cs == UAC1_FU_VOLUME && len >= 2)
        {
            xua_uac_set_volume(&f->st, is_out, ch, (int16_t)(buf[0] | (buf[1] << 8)));
        }
        else if (cs == UAC1_FU_MUTE && len >= 1)
        {
            xua_uac_set_mute(&f->st, is_out, ch, buf[0] != 0);
        }
        return xua_ep0_ack(ep0);
    }

    if (cs == UAC1_FU_MUTE)
    {
        if (sp->bRequest != UAC1_GET_CUR)
        {
            return XUA_REQ_NOT_HANDLED;
        }
        buf[0] = mutes[ch];
        return xua_ep0_send(ep0, buf, 1, sp->wLength);
    }

    switch (sp->bRequest)
    {
        case UAC1_GET_CUR: put16(buf, (uint16_t)vols[ch]); break;
        case UAC1_GET_MIN: put16(buf, f->cfg->vol_min); break;
        case UAC1_GET_MAX: put16(buf, f->cfg->vol_max); break;
        case UAC1_GET_RES: put16(buf, f->cfg->vol_res); break;
        default:           return XUA_REQ_NOT_HANDLED;
    }
    return xua_ep0_send(ep0, buf, 2, sp->wLength);
}

XUA_FN_REQUEST int xua_uac1_request(xua_usb_function_t *fn, struct xua_ep0 *ep0, const struct USB_SetupPacket *sp)
{
    xua_uac1_function_t *f = (xua_uac1_function_t *)fn;
    const unsigned intf = XUA_REQ_INTERFACE(sp);

    /* SET_INTERFACE: start/stop streams, then let the standard handler record and ack it */
    if (XUA_REQ_TYPE(sp) == USB_BM_REQTYPE_TYPE_STANDARD &&
        XUA_REQ_RECIPIENT(sp) == USB_BM_REQTYPE_RECIP_INTER &&
        !XUA_REQ_DIR_IN(sp) && sp->bRequest == USB_SET_INTERFACE)
    {
        if (intf == f->if_out)
        {
            xua_uac_set_stream_alt(&f->st, true, (uint8_t)sp->wValue);
        }
        else if (intf == f->if_in)
        {
            xua_uac_set_stream_alt(&f->st, false, (uint8_t)sp->wValue);
        }
        return XUA_REQ_NOT_HANDLED;
    }

    if (XUA_REQ_TYPE(sp) != USB_BM_REQTYPE_TYPE_CLASS)
    {
        return XUA_REQ_NOT_HANDLED;
    }

    /* Sample rate: addressed to our data endpoints */
    if (XUA_REQ_RECIPIENT(sp) == USB_BM_REQTYPE_RECIP_EP)
    {
        const unsigned ep = sp->wIndex & 0xff;
        if ((f->ep_out && ep == f->ep_out) || (f->ep_in && ep == f->ep_in))
        {
            return endpoint_request(f, ep0, sp);
        }
        return XUA_REQ_NOT_HANDLED;
    }

    /* Feature units on our AudioControl interface */
    if (XUA_REQ_RECIPIENT(sp) == USB_BM_REQTYPE_RECIP_INTER && intf == f->if_control)
    {
        switch (XUA_REQ_ENTITY(sp))
        {
            case XUA_UAC1_ID_FU_OUT: return feature_unit_request(f, ep0, sp, true);
            case XUA_UAC1_ID_FU_IN:  return feature_unit_request(f, ep0, sp, false);
            default:                 return XUA_REQ_NOT_HANDLED;
        }
    }
    return XUA_REQ_NOT_HANDLED;
}

XUA_FN_BUS_RESET void xua_uac1_bus_reset(xua_usb_function_t *fn, bool high_speed)
{
    xua_uac1_function_t *f = (xua_uac1_function_t *)fn;
    xua_uac_bus_reset(&f->st, high_speed);
}
