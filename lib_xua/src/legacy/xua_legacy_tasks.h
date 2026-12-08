// Copyright 2026 XMOS LIMITED.
// This Software is subject to the terms of the XMOS Public Licence: Version 1.
/* C entry points called from the stock main.xc */
#ifndef XUA_LEGACY_TASKS_H
#define XUA_LEGACY_TASKS_H

#include <xccompat.h>

#ifdef __cplusplus
extern "C" {
#endif

/** USB streaming buffer (one or two threads, see usb.single_thread_buffer). */
void xua_legacy_buffer(chanend c_ep_out, chanend c_ep_in, NULLABLE_RESOURCE(chanend, c_ep_fb),
                       chanend c_sof, chanend c_ep0, chanend c_audio);

/** Endpoint 0: UAC2 audio (+ DFU) device built from xua_conf.h. */
#if defined(__XC__)
#include "dfu_interface.h"
void xua_legacy_endpoint0(chanend c_ep0_out, chanend c_ep0_in, chanend c_aud_ctl,
                          client interface i_dfu ?dfu_interface);
#else
void xua_legacy_endpoint0(chanend c_ep0_out, chanend c_ep0_in, chanend c_aud_ctl, unsigned dfu_interface);
#endif

/** I2S/TDM audio hub (one thread). */
void xua_legacy_audiohub(chanend c_audio);

#ifdef __cplusplus
}
#endif

#endif
