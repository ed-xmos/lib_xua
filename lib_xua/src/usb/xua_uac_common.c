// Copyright 2026 XMOS LIMITED.
// This Software is subject to the terms of the XMOS Public Licence: Version 1.
/**
 * @file xua_uac_common.c
 * @brief Stream, rate and volume handling shared by the UAC1 and UAC2 functions.
 */
#include <string.h>
#include <xcore/hwtimer.h>
#include "xua_uac_common.h"
#include "xua_stream_ctl.h"
#include "xua_volume.h"

void UserAudioStreamState(int inputActive, int outputActive);

#define UAC_FORMAT_PCM              (0x01)

/* Time for feedback to settle after a rate change before completing the request */
#define FEEDBACK_SETTLE_TICKS_HS    (2000000)   /* 20ms */
#define FEEDBACK_SETTLE_TICKS_FS    (20000000)  /* 200ms */

static void stream_ctl(xua_uac_state_t *st, unsigned cmd, const uint32_t *args, unsigned n)
{
    if (st->c_stream_ctl)
    {
        xua_stream_ctl_send(st->c_stream_ctl, cmd, args, n);
    }
}

void xua_uac_state_init(xua_uac_state_t *st, const xua_uac_dir_config_t *out, const xua_uac_dir_config_t *in,
                        uint32_t default_rate, unsigned c_stream_ctl,
                        volatile uint32_t *vol_out, volatile uint32_t *vol_in)
{
    memset(st, 0, sizeof(*st));
    st->out = out;
    st->in = in;
    st->sample_rate = default_rate;
    st->c_stream_ctl = c_stream_ctl;
    st->vol_out = vol_out;
    st->vol_in = vol_in;
    st->high_speed = true;
}

void xua_uac_set_stream_alt(xua_uac_state_t *st, bool is_out, uint8_t alt)
{
    const xua_uac_dir_config_t *dir = is_out ? st->out : st->in;
    uint8_t *cur = is_out ? &st->alt_out : &st->alt_in;

    if (alt > dir->n_formats || alt == *cur)
    {
        return;
    }
    *cur = alt;

    if (alt)
    {
        const xua_uac_format_t *fmt = &dir->formats[alt - 1];
        const uint32_t args[5] = {UAC_FORMAT_PCM, dir->chans, fmt->subslot_bytes, fmt->resolution_bits,
                                  st->high_speed};
        stream_ctl(st, is_out ? XUA_STREAM_CTL_OUTPUT_START : XUA_STREAM_CTL_INPUT_START, args, 5);
    }
    else
    {
        stream_ctl(st, is_out ? XUA_STREAM_CTL_OUTPUT_STOP : XUA_STREAM_CTL_INPUT_STOP, 0, 0);
    }
    UserAudioStreamState(st->alt_in > 0, st->alt_out > 0);
}

void xua_uac_set_sample_rate(xua_uac_state_t *st, uint32_t rate)
{
    if (rate == st->sample_rate)
    {
        return;
    }
    st->sample_rate = rate;
    stream_ctl(st, XUA_STREAM_CTL_SET_SAMPLE_FREQ, &rate, 1);   /* Returns once clocks are stable */

    /* Let the feedback settle before the host starts streaming */
    hwtimer_t t = hwtimer_alloc();
    hwtimer_delay(t, st->high_speed ? FEEDBACK_SETTLE_TICKS_HS : FEEDBACK_SETTLE_TICKS_FS);
    hwtimer_free(t);
}

/* Recompute linear multipliers after a volume/mute change (master affects all) */
static void apply_volume(xua_uac_state_t *st, bool is_out, unsigned ch)
{
    const xua_uac_dir_config_t *dir = is_out ? st->out : st->in;
    const int16_t *vols = is_out ? st->vols_out : st->vols_in;
    const uint8_t *mutes = is_out ? st->mutes_out : st->mutes_in;
    volatile uint32_t *mult = is_out ? st->vol_out : st->vol_in;

    if (mult == 0)
    {
        return;
    }
    const unsigned first = ch ? ch : 1;
    const unsigned last = ch ? ch : dir->chans;
    for (unsigned c = first; c <= last; c++)
    {
        mult[c - 1] = xua_volume_mult(vols[0], vols[c], mutes[0], mutes[c]);
    }
}

void xua_uac_set_volume(xua_uac_state_t *st, bool is_out, unsigned ch, int16_t vol)
{
    (is_out ? st->vols_out : st->vols_in)[ch] = vol;
    apply_volume(st, is_out, ch);
}

void xua_uac_set_mute(xua_uac_state_t *st, bool is_out, unsigned ch, bool mute)
{
    (is_out ? st->mutes_out : st->mutes_in)[ch] = mute;
    apply_volume(st, is_out, ch);
}

void xua_uac_bus_reset(xua_uac_state_t *st, bool high_speed)
{
    st->high_speed = high_speed;
    xua_uac_set_stream_alt(st, true, 0);
    xua_uac_set_stream_alt(st, false, 0);
}
