// Copyright 2026 XMOS LIMITED.
// This Software is subject to the terms of the XMOS Public Licence: Version 1.
/**
 * @file xua_legacy_ep0.c
 * @brief Builds the USB device from xua_conf.h defines and runs Endpoint 0.
 *        The only place USB descriptor defines are read.
 *
 *   AUDIO_CLASS 2                          UAC2 (+ DFU) at any speed
 *   AUDIO_CLASS 2, XUA_AUDIO_CLASS_FS 1    UAC2 at high-speed, UAC1 at full-speed
 *   AUDIO_CLASS 1                          UAC1 (+ DFU), full-speed
 */
#include <string.h>
#include "xua.h"
#include "packet_sizes.h"
#include "xua_ep0.h"
#include "xua_uac2_function.h"
#include "xua_uac1_function.h"
#include "xua_dfu_function.h"
#include "xua_legacy_tasks.h"

/* Only used by the stock main.xc: not needed when the application has its own */
#ifndef EXCLUDE_USB_AUDIO_MAIN

#define HAS_UAC2    ((XUA_AUDIO_CLASS_HS == 2) || (XUA_AUDIO_CLASS_FS == 2))
#define HAS_UAC1    (XUA_AUDIO_CLASS_FS == 1)

#if !HAS_UAC2 && !HAS_UAC1
#error "No audio class selected"
#endif
#if XUA_OR_STATIC_HID_ENABLED
#error "HID is not yet supported by this version of lib_xua"
#endif
#if (OUTPUT_FORMAT_COUNT > XUA_UAC_MAX_FORMATS) || (INPUT_FORMAT_COUNT > XUA_UAC_MAX_FORMATS)
#error "Too many stream formats"
#endif

#ifndef XUA_DESC_INPUT_TYPE_LINE_IN
#define XUA_DESC_INPUT_TYPE_LINE_IN     (0)
#endif

#define TERMINAL_SPEAKER                (0x0301)
#define TERMINAL_MICROPHONE             (0x0201)
#define TERMINAL_LINE_CONNECTOR         (0x0603)
#define TERMINAL_IN                     (XUA_DESC_INPUT_TYPE_LINE_IN ? TERMINAL_LINE_CONNECTOR : TERMINAL_MICROPHONE)

/* Volume multipliers, applied by the buffer (xua_legacy_tasks.c) */
extern unsigned int multOut[];
extern unsigned int multIn[];

/* "Analogue N" channel names, as previous releases */
static char chan_name_storage[XUA_UAC_MAX_CHANS][16];

static void fill_channel_names(xua_uac_dir_config_t *dir)
{
    for (unsigned i = 0; i < dir->chans && i < XUA_UAC_MAX_CHANS; i++)
    {
        char *p = chan_name_storage[i];
        const unsigned n = i + 1;
        strcpy(p, "Analogue ");
        p += strlen(p);
        if (n >= 10)
        {
            *p++ = (char)('0' + n / 10);
        }
        *p++ = (char)('0' + n % 10);
        *p = '\0';
        dir->channel_names[i] = chan_name_storage[i];
    }
}

#define FMT(speed, n, dir) {speed##_STREAM_FORMAT_##dir##_##n##_SUBSLOT_BYTES, speed##_STREAM_FORMAT_##dir##_##n##_RESOLUTION_BITS}

/* ------------------------------------------------------------ UAC2 */
#if HAS_UAC2
static xua_uac2_config_t uac2_cfg = {
    .out = {
        .chans = NUM_USB_CHAN_OUT,
        .n_formats = OUTPUT_FORMAT_COUNT,
        .formats = {
            FMT(HS, 1, OUTPUT),
#if (OUTPUT_FORMAT_COUNT > 1)
            FMT(HS, 2, OUTPUT),
#endif
#if (OUTPUT_FORMAT_COUNT > 2)
            FMT(HS, 3, OUTPUT),
#endif
        },
        .channel_config = XUA_OUTPUT_AUDIO20_CHANNEL_MASK(NUM_USB_CHAN_OUT),
        .terminal_type = TERMINAL_SPEAKER,
        .volume = (OUTPUT_VOLUME_CONTROL == 1),
        .interface_name = PRODUCT_STR_A2,
        .terminal_name = PRODUCT_STR_A2,
    },
    .in = {
        .chans = NUM_USB_CHAN_IN,
        .n_formats = INPUT_FORMAT_COUNT,
        .formats = {
            FMT(HS, 1, INPUT),
#if (INPUT_FORMAT_COUNT > 1)
            FMT(HS, 2, INPUT),
#endif
#if (INPUT_FORMAT_COUNT > 2)
            FMT(HS, 3, INPUT),
#endif
        },
        .channel_config = 0,
        .terminal_type = TERMINAL_IN,
        .volume = (INPUT_VOLUME_CONTROL == 1),
        .interface_name = PRODUCT_STR_A2,
        .terminal_name = PRODUCT_STR_A2,
    },
    .min_rate = MIN_FREQ,
    .max_rate = MAX_FREQ,
    .max_rate_fs = MAX_FREQ_FS,
    .default_rate = DEFAULT_FREQ,
    .async = (XUA_SYNCMODE == XUA_SYNCMODE_ASYNC),
#if defined(UAC_FORCE_FEEDBACK_EP)
    .feedback_ep = true,
#endif
    .function_name = PRODUCT_STR_A2,
    .clock_selector_name = VENDOR_STR " Clock Selector",
    .clock_source_name = VENDOR_STR " Internal Clock",
    .vol_min = MIN_VOLUME,
    .vol_max = MAX_VOLUME,
    .vol_res = VOLUME_RES,
};
static xua_uac2_function_t audio2;
#endif

/* ------------------------------------------------------------ UAC1 */
#if HAS_UAC1
static xua_uac1_config_t uac1_cfg = {
    .out = {
        .chans = NUM_USB_CHAN_OUT_FS,
        .n_formats = 1,
        .formats = {FMT(FS, 1, OUTPUT)},
        .channel_config = XUA_OUTPUT_AUDIO10_CHANNEL_MASK(NUM_USB_CHAN_OUT_FS),
        .terminal_type = TERMINAL_SPEAKER,
        .volume = (OUTPUT_VOLUME_CONTROL == 1),
        .interface_name = PRODUCT_STR_A1,
        .terminal_name = PRODUCT_STR_A1,
    },
    .in = {
        .chans = NUM_USB_CHAN_IN_FS,
        .n_formats = 1,
        .formats = {FMT(FS, 1, INPUT)},
        .channel_config = (0xFF >> (8 - NUM_USB_CHAN_IN_FS)),
        .terminal_type = TERMINAL_IN,
        .volume = (INPUT_VOLUME_CONTROL == 1),
        .interface_name = PRODUCT_STR_A1,
        .terminal_name = PRODUCT_STR_A1,
    },
    .min_rate = MIN_FREQ,
    .max_rate = MAX_FREQ_FS,
    .default_rate = DEFAULT_FREQ,
    .async = (XUA_SYNCMODE == XUA_SYNCMODE_ASYNC),
    .feedback_ep = (XUA_SYNCMODE == XUA_SYNCMODE_ASYNC),
    .function_name = PRODUCT_STR_A1,
    .vol_min = MIN_VOLUME,
    .vol_max = MAX_VOLUME,
    .vol_res = VOLUME_RES,
};
static xua_uac1_function_t audio1;
#endif

/* ------------------------------------------------------------ devices */

#if (XUA_DFU_EN == 1)
static xua_dfu_function_t dfu_runtime;  /* Shared by the UAC2 and UAC1 devices (only one is active) */
static xua_dfu_function_t dfu_mode;
#define DFU_RUNTIME_FN  , &dfu_runtime.fn
#else
#define DFU_RUNTIME_FN
#endif

#define DEVICE(fns, pid_, product_, misc)                                       \
    {                                                                           \
        .vid = VENDOR_ID, .pid = (pid_), .bcd_device = BCD_DEVICE,              \
        .manufacturer = VENDOR_STR, .product = (product_), .serial = SERIAL_STR,\
        .self_powered = (XUA_POWERMODE == XUA_POWERMODE_SELF),                  \
        .max_power_ma = XUA_BMAX_POWER * 2,                                     \
        .misc_class = (misc),                                                   \
        .msos_vendor_code = XUA_REQUEST_GET_MSOS_DESCRIPTOR,                    \
        .functions = (fns), .n_functions = sizeof(fns) / sizeof((fns)[0]),      \
    }

#if HAS_UAC2
static xua_usb_function_t *const uac2_functions[] = {&audio2.fn DFU_RUNTIME_FN};
static const xua_usb_device_config_t uac2_device = DEVICE(uac2_functions, PID_AUDIO_2, PRODUCT_STR_A2, true);
#endif
#if HAS_UAC1
static xua_usb_function_t *const uac1_functions[] = {&audio1.fn DFU_RUNTIME_FN};
static const xua_usb_device_config_t uac1_device = DEVICE(uac1_functions, PID_AUDIO_1, PRODUCT_STR_A1, false);
#endif
#if (XUA_DFU_EN == 1)
static xua_usb_function_t *const dfu_functions[] = {&dfu_mode.fn};
static const xua_usb_device_config_t dfu_device = DEVICE(dfu_functions, DFU_PID,
                                                         HAS_UAC2 ? PRODUCT_STR_A2 : PRODUCT_STR_A1, false);
#endif

void xua_legacy_endpoint0(chanend c_ep0_out, chanend c_ep0_in, chanend c_aud_ctl, unsigned dfu_interface)
{
    xua_ep0_config_t ep0_cfg = {0};

#if HAS_UAC2
    fill_channel_names(&uac2_cfg.out);
    fill_channel_names(&uac2_cfg.in);
    xua_uac2_function_init(&audio2, &uac2_cfg, c_aud_ctl,
                           (volatile uint32_t *)multOut, (volatile uint32_t *)multIn);
    ep0_cfg.runtime = &uac2_device;
#endif
#if HAS_UAC1
    fill_channel_names(&uac1_cfg.out);
    fill_channel_names(&uac1_cfg.in);
    xua_uac1_function_init(&audio1, &uac1_cfg, c_aud_ctl,
                           (volatile uint32_t *)multOut, (volatile uint32_t *)multIn);
#if HAS_UAC2
    ep0_cfg.runtime_fs = &uac1_device;          /* Full-speed fallback */
#else
    ep0_cfg.runtime = &uac1_device;
#endif
#endif

#if (XUA_DFU_EN == 1)
    xua_dfu_function_init(&dfu_runtime, VENDOR_STR " DFU", XUA_WINUSB_DEVICE_INTERFACE_GUID_DFU,
                          c_aud_ctl, dfu_interface, false);
    xua_dfu_function_init(&dfu_mode, VENDOR_STR " DFU", XUA_WINUSB_DEVICE_INTERFACE_GUID_DFU,
                          0, dfu_interface, true);
    ep0_cfg.dfu_mode = &dfu_device;
    ep0_cfg.dfu_interface = dfu_interface;
#else
    (void)dfu_interface;
#endif

    xua_ep0_task(&ep0_cfg, c_ep0_out, c_ep0_in);
}

#endif /* EXCLUDE_USB_AUDIO_MAIN */
