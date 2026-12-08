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
#
# Needs: alsa-utils, sox, python3 (and pw-reserve if PipeWire is running).
set -u
CARD=${1:-1}
CHANS=${2:-2}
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
DEV=hw:${CARD},0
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
    python3 -I - "$1" "$2" "$SECS" <<'EOF'
import sys, wave, struct
f, rate, secs = sys.argv[1], int(sys.argv[2]), int(sys.argv[3])
w = wave.open(f); n = w.getnframes(); d = w.readframes(n)
s = struct.unpack('<%di' % (len(d) // 4), d)
nz = sum(1 for x in s if x != 0)
ok = w.getframerate() == rate and n == rate * secs and nz > len(s) * 0.9
print("frames %d nonzero %.1f%% %s" % (n, 100.0 * nz / max(len(s), 1), "OK" if ok else "BAD"))
sys.exit(0 if ok else 1)
EOF
}

printf "%-8s %7s  %-6s %-6s %s\n" format rate play rec capture
for fmt in S32_LE S16_LE; do
    for rate in ${RATES:-44100 48000 88200 96000 176400 192000}; do
        vol=0.5
        sox -n -r $rate -b 32 -c $CHANS "$WORK/tone.wav" synth $SECS sine 997 vol $vol 2>/dev/null
        timeout $((SECS + 10)) arecord -q -D $DEV -f S32_LE -c $CHANS -r $rate -d $SECS "$WORK/rec.wav" 2>"$WORK/arec.log" &
        AP=$!
        timeout $((SECS + 10)) aplay -q -D $DEV -f $fmt "$WORK/tone.wav" 2>"$WORK/aplay.log"
        wait $AP
        pe=$(grep -ci 'err\|xrun\|underrun' "$WORK/aplay.log")
        re=$(grep -ci 'err\|xrun\|overrun' "$WORK/arec.log")
        printf "%-8s %7d  %-6s %-6s " $fmt $rate $pe $re
        if [ -f "$WORK/rec.wav" ]; then check_wav "$WORK/rec.wav" $rate || fail=1; else echo "no capture"; fail=1; fi
        if [ $LOOPBACK = 1 ] && [ -f "$WORK/rec.wav" ]; then
            thdn=$($PY -I "$HERE/thdn.py" "$WORK/rec.wav" 997 | head -1)
            echo "                            $thdn"
            v=$(echo "$thdn" | sed -n 's/.*THD+N \(-\?[0-9.]*\) dB.*/\1/p')
            awk -v v="$v" -v l=$THDN_LIMIT 'BEGIN{exit !(v != "" && v < l)}' || fail=1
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
sox -n -r 48000 -b 32 -c $CHANS "$WORK/tone.wav" synth 4 sine 997 vol 0.5 2>/dev/null
timeout 15 aplay -q -D $DEV "$WORK/tone.wav" &
FP=$!
sleep 3
grep -A6 'Playback:' /proc/asound/card${CARD}/stream0 | grep -i 'momentary\|feedback' | sed 's/^/  /'
wait $FP

echo
[ $fail = 0 ] && echo "PASS" || echo "FAIL"
exit $fail
