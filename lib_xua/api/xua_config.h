// Copyright 2026 XMOS LIMITED.
// This Software is subject to the terms of the XMOS Public Licence: Version 1.
/**
 * @file xua_config.h
 * @brief Run-time configuration for lib_xua.
 *
 * Every feature switch that the C implementation needs lives in
 * xua_config_t. It is filled in once at start-up and passed (by pointer) to
 * each task. Nothing inside the C implementation reads build-time feature
 * defines - those are only translated into an xua_config_t by
 * xua_config_from_defines() for compatibility with existing xua_conf.h based
 * applications.
 *
 * To customise an application without defines, either:
 *   - write your own main and pass your own xua_config_t to the tasks, or
 *   - keep the stock main and implement xua_user_config() to tweak the
 *     defaults derived from xua_conf.h.
 *
 * Callback functions must be tagged with the matching group, e.g.
 *   XUA_HW_HOOK void my_codec_init(void) { ... }
 */
#ifndef XUA_CONFIG_H
#define XUA_CONFIG_H

#if !defined(__XC__)   /* C/C++ only */

#include <stdint.h>
#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

/* xcc needs to know which functions a function pointer may call so that it
 * can compute stack sizes. Callbacks in xua_config_t use these groups. */
#if defined(__xcore__)
#define XUA_FPTRGROUP(name) __attribute__((fptrgroup(name)))
#else
#define XUA_FPTRGROUP(name)
#endif
#define XUA_HW_HOOK         XUA_FPTRGROUP("xua_hw_hook")
#define XUA_HW_CONFIG_HOOK  XUA_FPTRGROUP("xua_hw_config_hook")
#define XUA_UBM_HOOK        XUA_FPTRGROUP("xua_ubm_hook")
#define XUA_UBM_INIT_HOOK   XUA_FPTRGROUP("xua_ubm_init_hook")

/** USB synchronisation mode of the audio streaming endpoints. */
typedef enum
{
    XUA_SYNC_ASYNC    = 1,  /**< Device clock is master; explicit feedback to host */
    XUA_SYNC_ADAPTIVE = 2,  /**< Device follows the host's data rate */
    XUA_SYNC_SYNC     = 3,  /**< Device clock locked to USB SOF */
} xua_sync_mode_t;

/** How the device sample rate is measured for asynchronous feedback. */
typedef enum
{
    /** Time the audio client's frame exchanges against the 100MHz reference
     *  clock. Needs no extra hardware; works with any audio client. */
    XUA_FEEDBACK_FRAME_TIMING = 0,
    /** Count MCLK edges on a port on the USB tile (xua_buffer_conn_t::p_mclk_count).
     *  Requires MCLK to be wired to the USB tile. */
    XUA_FEEDBACK_MCLK_COUNT   = 1,
} xua_feedback_source_t;

/** Frame format of the audio hub serial interface. */
typedef enum
{
    XUA_PCM_I2S = 0,        /**< I2S (2 slots per frame, LRCLK low = left) */
    XUA_PCM_TDM = 1,        /**< TDM (N slots per frame, 1 bit frame sync pulse) */
} xua_pcm_format_t;

/** Callbacks into the board specific audio hardware (codec, clocks...). */
typedef struct
{
    /** Called once before audio starts. */
    XUA_HW_HOOK void (*init)(void);
    /** Called before (re)configuring for a new rate. Optional. */
    XUA_HW_HOOK void (*mute)(void);
    /** Configure hardware for sample rate / MCLK. */
    XUA_HW_CONFIG_HOOK void (*config)(unsigned sample_rate, unsigned mclk_hz, unsigned dsd_mode,
                   unsigned dac_res_bits, unsigned adc_res_bits);
    /** Called after configuration. Optional. */
    XUA_HW_HOOK void (*unmute)(void);
    /** Called when audio is shut down (low power idle). Optional. */
    XUA_HW_HOOK void (*shutdown)(void);
} xua_audio_hw_ops_t;

/** USB side of the audio function. */
typedef struct
{
    uint8_t  chans_out;             /**< Max channels host -> device */
    uint8_t  chans_in;              /**< Max channels device -> host */
    xua_sync_mode_t sync_mode;
    xua_feedback_source_t feedback_source;  /**< Async mode only */
    bool     high_speed;            /**< Device supports USB high-speed */
    bool     uac1;                  /**< Audio class 1.0 (always full-speed, no stream start events) */

    /* Buffering */
    uint8_t  out_prefill_pkts;      /**< OUT packets buffered before playback starts */
    uint8_t  in_start_pkts;         /**< IN packets buffered before data is sent to the host */
    uint8_t  in_max_pkts;           /**< IN backlog above which the oldest packets are dropped */
    uint16_t max_pkt_bytes_out;     /**< Largest OUT packet (bytes) */
    uint16_t max_pkt_bytes_in;      /**< Largest IN packet (bytes) */

    bool     volume_out;            /**< Apply host volume to OUT stream */
    bool     volume_in;             /**< Apply host volume to IN stream */

    /** Run the USB buffering and decoupling in one hardware thread instead of
     *  two. Saves a thread; suitable for low channel counts / rates. */
    bool     single_thread_buffer;
} xua_usb_audio_config_t;

/** Sample clock configuration. */
typedef struct
{
    uint32_t default_rate;          /**< Rate used at boot */
    uint32_t min_rate;
    uint32_t max_rate;
    uint32_t mclk_44k1;             /**< MCLK for 44.1kHz family rates (Hz) */
    uint32_t mclk_48k;              /**< MCLK for 48kHz family rates (Hz) */
    bool     mclk_from_app_pll;     /**< Generate MCLK from the xcore.ai application PLL */
} xua_clock_config_t;

/** Audio hub (I2S/TDM) configuration. */
typedef struct
{
    bool     master;                /**< xcore drives BCLK/LRCLK */
    xua_pcm_format_t format;
    uint8_t  slot_bits;             /**< Bits per slot: 16 or 32 */
    uint8_t  slots_per_frame;       /**< 2 for I2S, 4/8/16 for TDM */
    uint8_t  dac_chans;             /**< Total output channels (across all data lines) */
    uint8_t  adc_chans;             /**< Total input channels (across all data lines) */
    bool     low_power_idle;        /**< Stop I2S and MCLK when no stream is active */
} xua_i2s_config_t;

/** Complete lib_xua configuration. */
typedef struct
{
    xua_usb_audio_config_t usb;
    xua_clock_config_t     clock;
    xua_i2s_config_t       i2s;
    xua_audio_hw_ops_t     hw;

    /** Optional per-sample-frame hook on the audio tile (may modify samples in place). */
    XUA_UBM_HOOK void (*user_buffer_management)(unsigned *from_usb, unsigned *to_usb);
    /** Optional hook called on (re)start with the new sample rate. */
    XUA_UBM_INIT_HOOK void (*user_buffer_management_init)(unsigned sample_rate);
} xua_config_t;

/** MCLK for a given sample rate (selects the 44.1k or 48k family). */
static inline uint32_t xua_config_mclk_for_rate(const xua_config_t *cfg, uint32_t rate)
{
    if (rate && (cfg->clock.mclk_44k1 % rate) == 0)
    {
        return cfg->clock.mclk_44k1;
    }
    return cfg->clock.mclk_48k;
}

/**
 * Configuration built from the legacy xua_conf.h defines, after
 * xua_user_config() has been applied. The same values are produced on every
 * tile.
 */
const xua_config_t *xua_config_get(void);

/** Translate the build-time xua_conf.h defines into @p cfg. */
void xua_config_from_defines(xua_config_t *cfg);

/** Weak hook: modify the define-derived configuration before use. */
void xua_user_config(xua_config_t *cfg);

#ifdef __cplusplus
}
#endif

#endif /* !__XC__ */

#endif /* XUA_CONFIG_H */
