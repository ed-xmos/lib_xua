// Copyright 2026 XMOS LIMITED.
// This Software is subject to the terms of the XMOS Public Licence: Version 1.
/**
 * @file xua_ep0.c
 * @brief Endpoint 0: descriptors and request dispatch for a device built
 *        from xua_usb_function_t functions.
 */
#include <string.h>
#include "xud_device.h"
#include "xua_ep0.h"
#include "dfu_usb_requests.h"

/* Optional user hooks (weak defaults in src/core/user) */
void UserHostActive(int active);
void XUA_UserSuspendPowerDown(void);
void XUA_UserSuspendPowerUp(void);

#define CONFIG_BUF_BYTES    (1024)
#define MSOS_DESCRIPTOR_INDEX   (7)     /* wIndex of the MS OS 2.0 descriptor request */

/* Bus speed, readable from other threads (feedback/packet sizing) */
static volatile XUD_BusSpeed_t g_speed = XUD_SPEED_HS;

bool xua_ep0_is_high_speed(void)
{
    return g_speed == XUD_SPEED_HS;
}

typedef struct
{
    const xua_ep0_config_t *cfg;
    xua_ep0_t ep0;
    const xua_usb_device_config_t *dev;     /* Device currently presented */
    xua_usb_descriptors_t desc;
    uint8_t config_buf[CONFIG_BUF_BYTES] XUA_USB_ALIGNED;
} ep0_state_t;

static bool dfu_mode_active(const ep0_state_t *s)
{
    return s->cfg->dfu_mode && dfu_is_mode_active();
}

/* (Re)build descriptors for the mode and bus speed now in use */
static void build_descriptors(ep0_state_t *s)
{
    if (dfu_mode_active(s))
    {
        s->dev = s->cfg->dfu_mode;
    }
    else if (!xua_ep0_is_hs(&s->ep0) && s->cfg->runtime_fs)
    {
        s->dev = s->cfg->runtime_fs;
    }
    else
    {
        s->dev = s->cfg->runtime;
    }
    (void)xua_usb_build_descriptors(s->dev, xua_ep0_is_hs(&s->ep0),
                                    s->config_buf, sizeof(s->config_buf), &s->desc);
}

static void notify_bus_reset(ep0_state_t *s)
{
    for (uint8_t i = 0; i < s->dev->n_functions; i++)
    {
        xua_usb_function_t *f = s->dev->functions[i];
        if (f->bus_reset)
        {
            f->bus_reset(f, xua_ep0_is_hs(&s->ep0));
        }
    }
}

/* Offer the request to each function in turn */
static int dispatch_to_functions(ep0_state_t *s, USB_SetupPacket_t *sp)
{
    for (uint8_t i = 0; i < s->dev->n_functions; i++)
    {
        xua_usb_function_t *f = s->dev->functions[i];
        if (f->request)
        {
            const int r = f->request(f, &s->ep0, sp);
            if (r != XUA_REQ_NOT_HANDLED)
            {
                return r;
            }
        }
    }
    return XUA_REQ_NOT_HANDLED;
}

static unsigned bm_request_type(const USB_SetupPacket_t *sp)
{
    return (sp->bmRequestType.Direction << 7) | (sp->bmRequestType.Type << 5) | sp->bmRequestType.Recipient;
}

/* BOS and MS OS 2.0 descriptor requests */
static int msos_requests(ep0_state_t *s, USB_SetupPacket_t *sp)
{
    if (s->desc.bos_len == 0)
    {
        return XUA_REQ_NOT_HANDLED;
    }
    const unsigned type = bm_request_type(sp);

    if (type == USB_BMREQ_D2H_STANDARD_DEV && sp->bRequest == USB_GET_DESCRIPTOR &&
        (sp->wValue >> 8) == XUA_DESC_BOS)
    {
        return xua_ep0_send(&s->ep0, s->desc.bos, s->desc.bos_len, sp->wLength);
    }
    if (type == USB_BMREQ_D2H_VENDOR_DEV && sp->bRequest == s->dev->msos_vendor_code &&
        sp->wIndex == MSOS_DESCRIPTOR_INDEX)
    {
        return xua_ep0_send(&s->ep0, s->desc.msos, s->desc.msos_len, sp->wLength);
    }
    return XUA_REQ_NOT_HANDLED;
}

/* Track configured state for user callbacks and lib_dfu */
static void observe_standard_requests(ep0_state_t *s, const USB_SetupPacket_t *sp)
{
    if (bm_request_type(sp) == USB_BMREQ_H2D_STANDARD_DEV && sp->bRequest == USB_SET_CONFIGURATION)
    {
        const bool configured = (sp->wValue == 1);
        if (configured && !s->ep0.configured)
        {
            dfu_usb_set_configured_state();
            UserHostActive(1);
        }
        s->ep0.configured = configured;
    }
}

static XUD_Result_t handle_setup(ep0_state_t *s, USB_SetupPacket_t *sp)
{
    observe_standard_requests(s, sp);

    int result = dispatch_to_functions(s, sp);
    if (result == XUA_REQ_NOT_HANDLED)
    {
        result = msos_requests(s, sp);
    }
    if (result == XUA_REQ_NOT_HANDLED)
    {
        /* Descriptors, addresses, configuration, interfaces, stalls... */
        result = USB_StandardRequests(s->ep0.ep_out, s->ep0.ep_in,
                                      s->desc.device, sizeof(s->desc.device),
                                      s->desc.config, s->desc.config_len,
                                      0, 0, 0, 0,
                                      (char **)s->desc.strings, s->desc.n_strings,
                                      sp, s->ep0.speed);
    }
    return (XUD_Result_t)result;
}

static void handle_bus_state(ep0_state_t *s)
{
    const XUD_BusState_t state = XUD_GetBusState(s->ep0.ep_out, &s->ep0.ep_in);

    if (state == XUD_BUS_RESET)
    {
        s->ep0.speed = XUD_ResetEndpoint(s->ep0.ep_out, &s->ep0.ep_in);
        g_speed = s->ep0.speed;
        if (s->ep0.configured)
        {
            dfu_usb_clear_configured_state();
            UserHostActive(0);
            s->ep0.configured = false;
        }
        if (s->cfg->dfu_mode)
        {
            dfu_process_reset_state(s->cfg->dfu_interface);
        }
        notify_bus_reset(s);    /* Functions of the device presented until now */
        build_descriptors(s);   /* Speed and/or DFU mode may have changed */
        notify_bus_reset(s);    /* Functions of the device presented from now on */
        return;
    }

    if (state == XUD_BUS_SUSPEND)
    {
        if (s->ep0.configured)
        {
            UserHostActive(0);
        }
        XUA_UserSuspendPowerDown();
    }
    else /* Resume */
    {
        XUA_UserSuspendPowerUp();
        if (s->ep0.configured)
        {
            UserHostActive(1);
        }
    }
    XUD_AckBusState(s->ep0.ep_out, &s->ep0.ep_in);
}

void xua_ep0_task(const xua_ep0_config_t *cfg, chanend c_ep0_out, chanend c_ep0_in)
{
    static ep0_state_t s;
    memset(&s, 0, sizeof(s));
    s.cfg = cfg;
    s.ep0.ep_out = XUD_InitEp(c_ep0_out);
    s.ep0.ep_in = XUD_InitEp(c_ep0_in);
    s.ep0.speed = XUD_SPEED_HS;

    if (cfg->dfu_mode && dfu_check_init_state())
    {
        /* Booted straight into DFU mode */
        dfu_force_dfu_mode_active(cfg->dfu_interface);
    }
    build_descriptors(&s);

    for (;;)
    {
        USB_SetupPacket_t sp;
        XUD_Result_t result = USB_GetSetupPacket(s.ep0.ep_out, s.ep0.ep_in, &sp);

        if (result == XUD_RES_OKAY)
        {
            result = handle_setup(&s, &sp);
        }
        if (result == XUD_RES_UPDATE)
        {
            handle_bus_state(&s);   /* Reset/suspend/resume, possibly mid-request */
        }
    }
}
