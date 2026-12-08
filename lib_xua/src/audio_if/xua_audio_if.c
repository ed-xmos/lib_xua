// Copyright 2026 XMOS LIMITED.
// This Software is subject to the terms of the XMOS Public Licence: Version 1.
#include <xcore/chanend.h>
#include "xua_audio_if.h"

#define XUA_AUDIO_REQ   (0u)

void xua_audio_request(chanend_t c)
{
    chanend_out_word(c, XUA_AUDIO_REQ);
}

bool xua_audio_receive(chanend_t c, int32_t *from_host, unsigned n_from_host, xua_audio_event_t *evt)
{
    if (chanend_test_control_token_next_byte(c))
    {
        evt->type = (xua_audio_evt_type_t)chanend_in_control_token(c);
        evt->arg0 = chanend_in_word(c);
        evt->arg1 = chanend_in_word(c);
        return false;
    }

    for (unsigned i = 0; i < n_from_host; i++)
    {
        from_host[i] = (int32_t)chanend_in_word(c);
    }
    return true;
}

void xua_audio_send(chanend_t c, const int32_t *to_host, unsigned n_to_host)
{
    for (unsigned i = 0; i < n_to_host; i++)
    {
        chanend_out_word(c, (uint32_t)to_host[i]);
    }
}

bool xua_audio_exchange(chanend_t c,
                        const int32_t *to_host, unsigned n_to_host,
                        int32_t *from_host, unsigned n_from_host,
                        xua_audio_event_t *evt)
{
    xua_audio_request(c);
    if (!xua_audio_receive(c, from_host, n_from_host, evt))
    {
        return false;
    }
    xua_audio_send(c, to_host, n_to_host);
    return true;
}

void xua_audio_event_done(chanend_t c)
{
    chanend_out_end_token(c);
}
