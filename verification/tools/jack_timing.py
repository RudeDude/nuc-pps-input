#!/usr/bin/env python3
"""Analyse jack_rec output of the make_timing_wav.py signal.

  jack_timing.py LONG_PREFIX REOPEN_PREFIX

Reports: tone phase stability, single-edge jitter against the tone, and the
change in delay between opens. The long recording is cut into the same pattern
as a control, which shows how much of that is just the player's clock wandering.
"""
import glob, sys
import numpy as np

FS, F0, BLK = 192000, 1000.0, 19200                   # 0.1 s blocks
TP = 0.1                                              # pulse spacing, player time

def load(base):
    x = np.fromfile(base + '.s32', '<i4').reshape(-1, 2) / 2**31
    ts = np.loadtxt(base + '.ts')[20:]
    s0 = ts[0, 1]
    b, a = np.polyfit(ts[:, 2] * 1e-9, (ts[:, 1] - s0) * 1e-9, 1)
    return x, s0 * 1e-9, a, b                         # t(N) = s0 + a + b*N/FS

def tone(x, off, b):
    """Block centre times and tone time error (s), modulo one tone period."""
    k = len(x) // BLK
    w = np.hanning(BLK); T = []; E = []
    for i in range(3, k):                             # skip start-up transient
        n = np.arange(i * BLK, (i + 1) * BLK)
        t = off + b * n / FS
        z = np.sum(x[n, 0] * w * np.exp(-2j * np.pi * F0 * (t - np.floor(t))))
        T.append(t.mean()); E.append(-np.angle(z) / (2 * np.pi * F0))
    return np.array(T), np.unwrap(np.array(E), period=1 / F0)

def edges(x, off, b):
    """Edge times by half-height crossing and by matched phase slope."""
    y = x[:, 1]; k = int(TP * FS)
    p0 = 3 * k + int(np.argmax(np.diff(y[3 * k:4 * k])))
    lo, hi = -64, 192; w = np.hanning(hi - lo); seg = []; pos = []; cross = []
    p = p0
    while p + 400 < len(y):
        s = y[p - 200:p + 200]; j = p - 200 + int(np.argmax(np.diff(s)))
        base = np.median(y[j - 150:j - 40]); top = np.median(y[j + 20:j + 60]); h = (base + top) / 2
        c = j - 12 + int(np.argmax(y[j - 12:j + 13] > h))
        cross.append(c - 1 + (h - y[c - 1]) / (y[c] - y[c - 1]))
        seg.append(np.diff(y[j + lo:j + hi + 1]) * w); pos.append(j); p = j + k
    X = np.fft.rfft(np.array(seg), axis=1); om = 2 * np.pi * np.fft.rfftfreq(hi - lo)
    use = (om > 0) & (om < 2 * np.pi * 18000 / FS)    # what a 48 kHz player can produce
    tau = np.array(cross) - np.array(pos); tau -= tau.mean()
    for _ in range(8):
        R = (X * np.exp(1j * om * tau[:, None])).mean(0)
        C = X * np.exp(1j * om * tau[:, None]) * np.conj(R)
        W = np.abs(R)**2 * use
        tau = tau - (np.angle(C) * om * W).sum(1) / (om**2 * W).sum()
        tau -= tau.mean()
    f = lambda n: off + b * np.asarray(n) / FS
    return f(cross), f(np.array(pos) + tau)

def jumps(T, E, fit=1.5):
    """Step in delay across each gap: straight lines fitted either side, met mid-gap."""
    out = []
    for i in range(len(T) - 1):
        m = (T[i][-1] + T[i + 1][0]) / 2
        l = T[i] > T[i][-1] - fit; r = T[i + 1] < T[i + 1][0] + fit
        a = np.polyval(np.polyfit(T[i][l] - m, E[i][l], 1), 0)
        b = np.polyval(np.polyfit(T[i + 1][r] - m, E[i + 1][r], 1), 0)
        out.append((b - a + .5 / F0) % (1 / F0) - .5 / F0)
    return np.array(out) * 1e9

def opens_scatter(T, E):
    """Per-open mean time error, with a smooth player-clock model removed."""
    t = np.array([v.mean() for v in T]); e = np.unwrap([v.mean() for v in E], period=1 / F0)
    r = e - np.polyval(np.polyfit(t - t[0], e, 2), t - t[0])
    return r * 1e9

def main(longp, reop):
    x, s0, a, b = load(longp + '-00'); ref = s0
    T, E = tone(x, a, b); pk = np.abs(x[FS:]).max(0)
    print(f"levels: left peak {20*np.log10(pk[0]):.1f} dBFS, right peak {20*np.log10(pk[1]):.1f} dBFS"
          + ("  CLIPPING" if pk.max() > 0.98 else ""))
    slope = np.polyfit(T, E, 1)[0]
    print(f"player clock is {-slope*1e6:+.3f} ppm from this machine's raw clock")
    r = E - np.polyval(np.polyfit(T, E, 3), T)
    print(f"tone, {len(T)} blocks of 0.1 s: residual {r.std()*1e9:.1f} ns rms, worst {np.abs(r).max()*1e9:.1f} ns"
          f"; block-to-block {np.diff(E, 2).std()/np.sqrt(6)*1e9:.1f} ns")
    for name, t in zip(("half-height crossing", "matched edge"), edges(x, a, b)):
        ok = (t > T[0]) & (t < T[-1]); t = t[ok]
        src = t - np.interp(t, T, E)                  # to player time, via the tone beside each edge
        n = np.round((src - src[0]) / TP); e = src - src[0] - n * TP; e -= e.mean()
        print(f"single edges, {name}: {len(e)} edges, jitter {e.std()*1e9:.1f} ns rms, worst {np.abs(e).max()*1e9:.1f} ns")

    files = sorted(glob.glob(reop + '-*.s32')); Ts, Es = [], []; ph = []
    for f in files:
        x2, s, a2, b2 = load(f[:-4]); frac = (s - ref) % 1.0
        t, e = tone(x2, frac + a2, b2)                # whole seconds removed keeps the 1 kHz phase
        Ts.append(t + (s - ref) - frac); Es.append(e)
        c = edges(x2, frac + a2, b2)[1] + (s - ref) - frac
        ph.append(np.median((c * (1 - slope) + TP / 2) % TP))
    # take out the average player frequency before comparing opens
    for i in range(len(Ts)): Es[i] = Es[i] - slope * Ts[i]
    ph = (np.array(ph) - ph[0] + TP / 2) % TP - TP / 2
    print(f"reopen test, {len(files)} opens: pulse phase agrees within {np.abs(ph).max()*1e6:.1f} us (rules out whole tone cycles)")
    g = np.mean([Ts[i+1][0] - Ts[i][-1] for i in range(len(Ts) - 1)])
    q = jumps(Ts, Es)
    print("  delay step at each reopen: " + " ".join(f"{v:+.0f}" for v in q) + " ns")
    print(f"  steps {q.std():.1f} ns sd, mean {q.mean():+.1f}, largest {np.abs(q).max():.1f} ns   (one sample = 5208 ns)")
    L = len(Ts[0]); G = max(int(round(g / 0.1)), 1); cut = range(0, len(T) - L + 1, L + G - 1)
    qc = jumps([T[i:i+L] for i in cut], [(E - slope*T)[i:i+L] for i in cut])
    print(f"  control, same {g:.1f} s gaps cut from the unbroken recording: " + " ".join(f"{v:+.0f}" for v in qc)
          + f" ns, sd {qc.std():.1f}, largest {np.abs(qc).max():.1f}")
    r = opens_scatter(Ts, Es)
    print(f"  slow wander over the whole test (both clocks): {r.std():.0f} ns rms, largest {np.abs(r).max():.0f} ns")

if __name__ == '__main__':
    main(sys.argv[1], sys.argv[2])
