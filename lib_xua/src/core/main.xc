// Copyright 2012-2026 XMOS LIMITED.
// This Software is subject to the terms of the XMOS Public Licence: Version 1.
/**
 * @file    main.xc
 * @brief   Default top level for lib_xua applications.
 *
 * This file is only the system topology: which task runs on which tile and
 * which channels connect them. All of the work happens in C:
 *
 *   USB tile:    XUD_Main | XUA_Endpoint0 | xua_buffer_task (1 or 2 threads)
 *   Audio tile:  xua_audiohub_task
 *
 * Multi-tile topology has to be expressed in XC; applications that do not
 * want the stock topology can define EXCLUDE_USB_AUDIO_MAIN and write their
 * own main that calls the C tasks directly.
 */
#include "xua.h"
#ifndef EXCLUDE_USB_AUDIO_MAIN

#include <platform.h>
#include <xs1.h>
#ifdef XSCOPE
#include <xscope.h>
#endif

#include "xud_device.h"
#include "xua_endpoint0.h"
#include "xua_legacy_tasks.h"
#if (XUA_DFU_EN == 1)
#include "dfu_usb_server.h"
#endif

#if !XUA_USB_EN
#error "XUA_USB_EN=0 is not supported by this version of lib_xua"
#endif

#if (NUM_USB_CHAN_IN == 0) || (NUM_USB_CHAN_OUT == 0)
#error "Both USB IN and OUT channels are currently required"
#endif

/* Endpoint type tables for XUD */
static XUD_EpType epTypeTableOut[ENDPOINT_COUNT_OUT];
static XUD_EpType epTypeTableIn[ENDPOINT_COUNT_IN];

static void init_ep_type_tables(void)
{
    epTypeTableOut[ENDPOINT_NUMBER_OUT_CONTROL] = XUD_EPTYPE_CTL | XUD_STATUS_ENABLE;
    epTypeTableOut[ENDPOINT_NUMBER_OUT_AUDIO]   = XUD_EPTYPE_ISO;

    epTypeTableIn[ENDPOINT_NUMBER_IN_CONTROL]   = XUD_EPTYPE_CTL | XUD_STATUS_ENABLE;
    epTypeTableIn[ENDPOINT_NUMBER_IN_AUDIO]     = XUD_EPTYPE_ISO;
#if defined(UAC_FORCE_FEEDBACK_EP)
    epTypeTableIn[ENDPOINT_NUMBER_IN_FEEDBACK]  = XUD_EPTYPE_ISO;
#endif
#if XUA_OR_STATIC_HID_ENABLED
    epTypeTableIn[ENDPOINT_NUMBER_IN_HID]       = XUD_EPTYPE_INT;
#endif
#ifdef __xua_user_endpoint_init_h_exists__
    #include "xua_user_endpoint_init.h"
#endif
}

#ifdef XSCOPE
void xscope_user_init()
{
    xscope_register(0, 0, "", 0, "");
    xscope_config_io(XSCOPE_IO_BASIC);
}
#endif

/* Application hooks: globals, declarations and extra tasks */
#ifdef __xua_conf_globals_h_exists__
    #include "xua_conf_globals.h"
#endif
#ifndef USER_MAIN_GLOBALS
#define USER_MAIN_GLOBALS
#endif
#ifndef USER_MAIN_DECLARATIONS
#define USER_MAIN_DECLARATIONS
#endif
#ifndef USER_MAIN_CORES
#define USER_MAIN_CORES
#endif
#ifndef USER_MAIN_TASKS
#define USER_MAIN_TASKS
#endif

USER_MAIN_GLOBALS

int main()
{
    chan c_sof;
    chan c_xud_out[ENDPOINT_COUNT_OUT];
    chan c_xud_in[ENDPOINT_COUNT_IN];
    chan c_aud_ctl;     /* Stream control: Endpoint 0 -> buffer */
    chan c_audio;       /* Samples: buffer <-> audio hub */
#if (XUA_DFU_EN == 1)
    interface i_dfu dfuInterface;
#else
    #define dfuInterface null
#endif

#ifdef __xua_conf_declarations_h_exists__
    #include "xua_conf_declarations.h"
#endif
    USER_MAIN_DECLARATIONS

    par
    {
#ifdef __xua_conf_cores_h_exists__
        #include "xua_conf_cores.h"
#endif
#ifdef __xua_conf_tasks_h_exists__
        #include "xua_conf_tasks.h"
#endif
        USER_MAIN_CORES
        USER_MAIN_TASKS

        on tile[XUA_XUD_TILE_NUM]:
        par
        {
#if (XUA_DFU_EN == 1) && (XUA_XUD_TILE_NUM == 0)
            [[distribute]]
            dfu_usb_server(dfuInterface);
#endif
            {
                init_ep_type_tables();
                XUD_Main(c_xud_out, ENDPOINT_COUNT_OUT, c_xud_in, ENDPOINT_COUNT_IN,
                         c_sof, epTypeTableOut, epTypeTableIn, XUA_USB_BUS_SPEED,
                         (XUA_POWERMODE == XUA_POWERMODE_SELF) ? XUD_PWR_SELF : XUD_PWR_BUS);
            }

            xua_legacy_buffer(c_xud_out[ENDPOINT_NUMBER_OUT_AUDIO],
                              c_xud_in[ENDPOINT_NUMBER_IN_AUDIO],
#if defined(UAC_FORCE_FEEDBACK_EP)
                              c_xud_in[ENDPOINT_NUMBER_IN_FEEDBACK],
#else
                              null,
#endif
                              c_sof, c_aud_ctl, c_audio);

            XUA_Endpoint0(c_xud_out[0], c_xud_in[0], c_aud_ctl, null, null, dfuInterface VENDOR_REQUESTS_PARAMS_);
        }

#if (XUA_DFU_EN == 1) && (XUA_XUD_TILE_NUM != 0)
        on tile[0]: dfu_usb_server(dfuInterface);
#endif

        on tile[XUA_AUDIO_IO_TILE_NUM]: xua_legacy_audiohub(c_audio);
    }

    return 0;
}

#endif /* EXCLUDE_USB_AUDIO_MAIN */
