#!/bin/bash
# Copyright 2026 XMOS LIMITED.
# This Software is subject to the terms of the XMOS Public Licence: Version 1.
#
# Linux host smoke test for a lib_xua UAC2 device.
#
#   run_smoke.sh [card] [chans] [--loopback]     e.g.  run_smoke.sh 1 2 --loopback
#
# With --loopback (analog output wired to analog input) each capture is also
# analysed for THD+N (needs numpy), which catches corrupted/misframed audio
# that the other checks cannot see.
#
# For each rate and playback format: plays a tone and records simultaneously
# on hw:<card>,0, then checks for ALSA errors, the captured frame count and
# that capture contains data. Also exercises the volume controls and reports
# the host's view of the feedback rate. If PipeWire owns the card it is asked
# to release it for the duration of the test (pw-reserve) and gets it back
# afterwards.
#
# RATES="44100 48000" limits the rates tested.
# FORMATS="S32_LE" sets the playback formats tested.
# DEV=plughw:1,0 overrides the ALSA device (e.g. to convert to 3-byte UAC1 formats).
# ACTIVE=n: only the first n channels reach real audio hardware (e.g. a
# 10-channel USB device on a stereo codec). Each other USB channel then
# carries a different tone, so channel misordering shows up in the loopback
# THD+N, and capture channels beyond n must be exactly silent.
#
# Needs: alsa-utils, sox, python3 (and pw-reserve if PipeWire is running).
set -u
CARD=${1:-1}
CHANS=${2:-2}
ACTIVE=${ACTIVE:-$CHANS}
LOOPBACK=0; [ "${3:-}" = "--loopback" ] && LOOPBACK=1
HERE=$(cd "$(dirname "$0")" && pwd)
THDN_LIMIT=-60
PY=python3
if [ $LOOPBACK = 1 ]; then
    for cand in ${PYTHON:-} python3 /usr/bin/python3; do
        if $cand -I -c 'import numpy' 2>/dev/null; then PY=$cand; break; fi
    done
    $PY -I -c 'import numpy' 2>/dev/null || { echo "--loopback needs numpy (set PYTHON=...)"; exit 2; }
fi
DEV=${DEV:-hw:${CARD},0}
SECS=3
WORK=$(mktemp -d)
trap 'rm -rf "$WORK"; [ -n "${RP:-}" ] && kill $RP 2>/dev/null' EXIT

if command -v pw-reserve >/dev/null; then
    pw-reserve -n Audio${CARD} -r -p 10 >"$WORK/reserve.log" 2>&1 &
    RP=$!
    sleep 2
fi

fail=0
check_wav() {   # file rate -> prints stats, returns non-zero on problem
    python3 -I "$HERE/check_wav.py" "$1" "$2" "$SECS" "$ACTIVE"
}

# One tone per channel: 997 Hz on the active ones, distinct tones elsewhere
synth_args() {
    for ((c = 0; c < CHANS; c++)); do
        if [ $c -lt $ACTIVE ]; then echo -n "sine 997 "; else echo -n "sine $((1500 + 600 * c)) "; fi
    done
}

printf "%-8s %7s  %-6s %-6s %s\n" format rate play rec capture
for fmt in ${FORMATS:-S32_LE S16_LE}; do
    for rate in ${RATES:-44100 48000 88200 96000 176400 192000}; do
        sox -n -r $rate -b 32 -c $CHANS "$WORK/tone.wav" synth $SECS $(synth_args) vol 0.5 2>/dev/null
        timeout $((SECS + 10)) arecord -q -D $DEV -f S32_LE -c $CHANS -r $rate -d $SECS "$WORK/rec.wav" 2>"$WORK/arec.log" &
        AP=$!
        timeout $((SECS + 10)) aplay -q -D $DEV -f $fmt "$WORK/tone.wav" 2>"$WORK/aplay.log"
        wait $AP
        pe=$(grep -ci 'err\|xrun\|underrun' "$WORK/aplay.log")
        re=$(grep -ci 'err\|xrun\|overrun' "$WORK/arec.log")
        printf "%-8s %7d  %-6s %-6s " $fmt $rate $pe $re
        if [ -f "$WORK/rec.wav" ]; then check_wav "$WORK/rec.wav" $rate || fail=1; else echo "no capture"; fail=1; fi
        if [ $LOOPBACK = 1 ] && [ -f "$WORK/rec.wav" ]; then
            $PY -I "$HERE/thdn.py" "$WORK/rec.wav" 997 $ACTIVE > "$WORK/thdn.txt"
            while read -r thdn; do
                echo "                            $thdn"
                v=$(echo "$thdn" | sed -n 's/.*THD+N \(-\?[0-9.]*\) dB.*/\1/p')
                awk -v v="$v" -v l=$THDN_LIMIT 'BEGIN{exit !(v != "" && v < l)}' || fail=1
            done < "$WORK/thdn.txt"
        fi
        [ "$pe" = 0 ] && [ "$re" = 0 ] || fail=1
        rm -f "$WORK/rec.wav"
    done
done

echo
echo "Volume controls:"
timeout 5 amixer -c $CARD scontrols 2>/dev/null | sed 's/^/  /'
for ctl in $(timeout 5 amixer -c $CARD scontrols 2>/dev/null | sed -n "s/.*'\(.*\)'.*/\1/p" | tr ' ' '#'); do
    c=${ctl//#/ }
    timeout 5 amixer -q -c $CARD sset "$c" 50% 2>/dev/null && timeout 5 amixer -q -c $CARD sset "$c" 100% 2>/dev/null \
        && echo "  set '$c' OK" || { echo "  set '$c' FAILED"; fail=1; }
done

echo
echo "Feedback (host view) during playback:"
sox -n -r 48000 -b 32 -c $CHANS "$WORK/tone.wav" synth 4 $(synth_args) vol 0.5 2>/dev/null
timeout 15 aplay -q -D $DEV "$WORK/tone.wav" &
FP=$!
sleep 3
grep -A6 'Playback:' /proc/asound/card${CARD}/stream0 | grep -i 'momentary\|feedback' | sed 's/^/  /'
wait $FP

echo
[ $fail = 0 ] && echo "PASS" || echo "FAIL"
exit $fail
