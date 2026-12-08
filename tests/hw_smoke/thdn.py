# Copyright 2026 XMOS LIMITED.
# This Software is subject to the terms of the XMOS Public Licence: Version 1.
# THD+N of a recorded tone: python3 thdn.py rec.wav freq
import sys, wave, numpy as np
w = wave.open(sys.argv[1]); f0 = float(sys.argv[2]); fs = w.getframerate(); ch = w.getnchannels()
x = np.frombuffer(w.readframes(w.getnframes()), dtype='<i4').astype(float).reshape(-1, ch) / 2**31
x = x[fs // 2:]                                   # skip start-up
for c in range(min(ch, int(sys.argv[3])) if len(sys.argv) > 3 else ch):
    y = x[:, c] - x[:, c].mean()
    n = len(y); win = np.blackman(n); Y = np.abs(np.fft.rfft(y * win))**2
    f = np.fft.rfftfreq(n, 1 / fs)
    band = (f > 20) & (f < 20000)
    k = np.argmin(np.abs(f - f0)); fund = Y[k-10:k+11].sum()
    total = Y[band].sum()
    thdn = 10 * np.log10(max(total - fund, 1e-30) / fund)
    lvl = 20 * np.log10(np.sqrt(2 * np.mean(y**2)) + 1e-12)
    # strongest spur
    Ys = Y.copy(); Ys[k-10:k+11] = 0; Ys[~band] = 0; ks = np.argmax(Ys)
    spur = 10 * np.log10(Ys[ks] / fund)
    print("ch%d level %.1f dBFS  THD+N %.1f dB  worst spur %.1f dB @ %.0f Hz" % (c, lvl, thdn, spur, f[ks]))
