// Copyright 2026 XMOS LIMITED.
// This Software is subject to the terms of the XMOS Public Licence: Version 1.
/**
 * @file xua_config_from_defines.c
 * @brief The ONLY place the C implementation reads xua_conf.h feature defines.
 *
 * Translates the historical compile-time configuration into an xua_config_t
 * so that existing applications build unchanged.
 */
#include "xua.h"
#include "xua_config.h"
#include "packet_sizes.h"
#include "audiohw.h"

/* Features not (yet) carried over to the C implementation */
#if (XUA_MIXER_EN)
#error "Mixer is not supported by this version of lib_xua"
#endif
#if defined(MIDI) && (MIDI)
#error "MIDI is not supported by this version of lib_xua"
#endif
#if (XUA_SPDIF_TX_EN || XUA_SPDIF_RX_EN || XUA_ADAT_TX_EN || XUA_ADAT_RX_EN)
#error "S/PDIF and ADAT are not supported by this version of lib_xua"
#endif
#if (XUA_NUM_PDM_MICS > 0)
#error "PDM microphones are not supported by this version of lib_xua"
#endif
#if (DSD_CHANS_DAC > 0)
#error "DSD is not supported by this version of lib_xua"
#endif
#if (AUD_TO_USB_RATIO != 1)
#error "AUD_TO_USB_RATIO other than 1 is not supported by this version of lib_xua"
#endif
#if (XUA_SYNCMODE != XUA_SYNCMODE_ASYNC)
#error "Only asynchronous mode is currently supported by this version of lib_xua"
#endif
#if (XUA_I2S_N_BITS != 32)
#error "Only 32-bit I2S slots are currently supported by this version of lib_xua"
#endif

/* Default to frame timing: it needs no MCLK wiring to the USB tile (which,
 * e.g., the XK-EVK-XU316 does not have) */
#ifndef XUA_FEEDBACK_SOURCE
#define XUA_FEEDBACK_SOURCE         XUA_FEEDBACK_FRAME_TIMING
#endif

#ifndef XUA_BUFFER_SINGLE_THREAD
#define XUA_BUFFER_SINGLE_THREAD    (0)
#endif

/* Wrappers binding the legacy hook functions (weak defaults in audiohw.c,
 * normally overridden by the application) to the config callbacks */
XUA_HW_HOOK static void hw_init(void)     { AudioHwInit(); }
XUA_HW_HOOK static void hw_mute(void)     { AudioHwConfig_Mute(); }
XUA_HW_HOOK static void hw_unmute(void)   { AudioHwConfig_UnMute(); }
XUA_HW_HOOK static void hw_shutdown(void) { AudioHwShutdown(); }
XUA_UBM_INIT_HOOK static void ubm_init(unsigned rate) { UserBufferManagementInit(rate); }

XUA_HW_CONFIG_HOOK static void hw_config(unsigned sample_rate, unsigned mclk_hz, unsigned dsd_mode,
                      unsigned dac_res_bits, unsigned adc_res_bits)
{
    AudioHwConfig(sample_rate, mclk_hz, dsd_mode, dac_res_bits, adc_res_bits);
}

XUA_UBM_HOOK static void ubm(unsigned *from_usb, unsigned *to_usb)
{
    UserBufferManagement(from_usb, to_usb);
}

void xua_config_from_defines(xua_config_t *cfg)
{
    /* USB audio function */
    cfg->usb.chans_out          = NUM_USB_CHAN_OUT;
    cfg->usb.chans_in           = NUM_USB_CHAN_IN;
    cfg->usb.sync_mode          = (xua_sync_mode_t)XUA_SYNCMODE;
    cfg->usb.feedback_source    = XUA_FEEDBACK_SOURCE;
    cfg->usb.high_speed         = (XUA_USB_BUS_SPEED == 2);
    cfg->usb.uac1               = (AUDIO_CLASS == 1);
    cfg->usb.out_prefill_pkts   = 2;
    cfg->usb.out_max_pkts       = 6;
    cfg->usb.in_start_pkts      = 2;
    cfg->usb.in_max_pkts        = 4;
    cfg->usb.max_pkt_bytes_out  = XUA_MAX(MAX_PACKETSIZE_OUT_HS, MAX_PACKETSIZE_OUT_FS);
    cfg->usb.max_pkt_bytes_in   = XUA_MAX(MAX_PACKETSIZE_IN_HS, MAX_PACKETSIZE_IN_FS);
    cfg->usb.volume_out         = (OUTPUT_VOLUME_CONTROL == 1);
    cfg->usb.volume_in          = (INPUT_VOLUME_CONTROL == 1);
    cfg->usb.single_thread_buffer = XUA_BUFFER_SINGLE_THREAD;

    /* Clocking */
    cfg->clock.default_rate     = DEFAULT_FREQ;
    cfg->clock.min_rate         = MIN_FREQ;
    cfg->clock.max_rate         = MAX_FREQ;
    cfg->clock.mclk_44k1        = MCLK_441;
    cfg->clock.mclk_48k         = MCLK_48;
#if defined(__XS3A__) && XUA_USE_SW_PLL && !ADJUSTABLE_MCLK_REQUIRED
    cfg->clock.mclk_from_app_pll = true;
#else
    cfg->clock.mclk_from_app_pll = false;
#endif

    /* Audio hub */
    cfg->i2s.master             = !CODEC_MASTER;
    cfg->i2s.format             = (XUA_PCM_FORMAT == XUA_PCM_FORMAT_TDM) ? XUA_PCM_TDM : XUA_PCM_I2S;
    cfg->i2s.slot_bits          = XUA_I2S_N_BITS;
    cfg->i2s.slots_per_frame    = I2S_CHANS_PER_FRAME;
    cfg->i2s.dac_chans          = I2S_CHANS_DAC;
    cfg->i2s.adc_chans          = I2S_CHANS_ADC;
    cfg->i2s.low_power_idle     = XUA_LOW_POWER_NON_STREAMING;

    /* Board hooks (weak defaults in audiohw.c) */
    cfg->hw.init                = hw_init;
    cfg->hw.mute                = hw_mute;
    cfg->hw.config              = hw_config;
    cfg->hw.unmute              = hw_unmute;
    cfg->hw.shutdown            = hw_shutdown;

    cfg->user_buffer_management = ubm;
    cfg->user_buffer_management_init = ubm_init;
}

__attribute__((weak)) void xua_user_config(xua_config_t *cfg)
{
    (void)cfg;
}

const xua_config_t *xua_config_get(void)
{
    static xua_config_t cfg;
    static int done = 0;
    if (!done)
    {
        xua_config_from_defines(&cfg);
        xua_user_config(&cfg);
        done = 1;
    }
    return &cfg;
}
