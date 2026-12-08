// Copyright 2026 XMOS LIMITED.
// This Software is subject to the terms of the XMOS Public Licence: Version 1.
/**
 * @file xua_dfu_requests.c
 * @brief Control requests for the DFU function, delegated to lib_dfu.
 */
#include "xud_device.h"
#include "xua_ep0.h"
#include "xua_dfu_function.h"
#include "xua_stream_ctl.h"
#include "dfu_usb_requests.h"

XUA_FN_REQUEST int xua_dfu_request(xua_usb_function_t *fn, struct xua_ep0 *ep0, const struct USB_SetupPacket *csp)
{
    xua_dfu_function_t *f = (xua_dfu_function_t *)fn;
    USB_SetupPacket_t *sp = (USB_SetupPacket_t *)csp;   /* lib_dfu API is not const-correct */
    int r = XUD_RES_ERR;

    if (XUA_REQ_TYPE(sp) == USB_BM_REQTYPE_TYPE_CLASS &&
        XUA_REQ_RECIPIENT(sp) == USB_BM_REQTYPE_RECIP_INTER &&
        XUA_REQ_INTERFACE(sp) == f->interface)
    {
        if (!f->dfu_mode && !f->audio_stopped && f->c_stream_ctl)
        {
            /* Stop audio for good before DFU starts (frees flash and threads) */
            const uint32_t stop = XUA_AUDIO_STOP_FOR_DFU;
            xua_stream_ctl_send(f->c_stream_ctl, XUA_STREAM_CTL_SET_SAMPLE_FREQ, &stop, 1);
            f->audio_stopped = true;
        }
        r = dfu_usb_class_int_requests(ep0->ep_out, ep0->ep_in, sp, f->dfu_interface);
    }
    else if (!f->dfu_mode)
    {
        /* Vendor requests, e.g. "reboot into DFU mode" */
        r = dfu_usb_vendor_requests(ep0->ep_out, ep0->ep_in, sp, f->dfu_interface, f->interface);
    }

    return (r == XUD_RES_ERR) ? XUA_REQ_NOT_HANDLED : r;
}
