# Copyright 2026 XMOS LIMITED.
# This Software is subject to the terms of the XMOS Public Licence: Version 1.
# check_wav.py rec.wav rate secs active: frame count, active channels carry
# data, channels beyond 'active' are exactly silent.
import sys, wave, struct
f, rate, secs, active = sys.argv[1], int(sys.argv[2]), int(sys.argv[3]), int(sys.argv[4])
w = wave.open(f); n = w.getnframes(); ch = w.getnchannels(); d = w.readframes(n)
s = struct.unpack('<%di' % (len(d) // 4), d)
act = [x for i, x in enumerate(s) if i % ch < active]
idle = [x for i, x in enumerate(s) if i % ch >= active]
nz = sum(1 for x in act if x != 0)
idle_nz = sum(1 for x in idle if x != 0)
ok = w.getframerate() == rate and n == rate * secs and nz > len(act) * 0.9 and idle_nz == 0
extra = (" idle-chan nonzero %d" % idle_nz) if idle else ""
print("frames %d nonzero %.1f%%%s %s" % (n, 100.0 * nz / max(len(act), 1), extra, "OK" if ok else "BAD"))
sys.exit(0 if ok else 1)
