#!/usr/bin/env python3
"""Test jack-ppsd on simulated recordings whose true edge times are known.

    python3 test_ppsd.py              all replay tests
    python3 test_ppsd.py live PREFIX  play a live simulation into PREFIX.s32/.ts (FIFOs)
"""
import math, multiprocessing, os, re, subprocess, sys, tempfile, time
import numpy as np

HERE = os.path.dirname(os.path.abspath(__file__))
RATE, PERIOD = 192000, 2048
FS = RATE * (1 - 15e-6)                         # the sample clock is not exact
erf = np.vectorize(math.erf, otypes=[float])

def rise(t, sigma=8e-6, tau=20e-3):
    """Unit step at t=0 after an AC-coupled, band-limited input."""
    y = np.zeros_like(t); m = t > -10 * sigma
    y[m] = np.exp(-np.clip(t[m], 0, None) / tau)
    c = np.abs(t) < 10 * sigma
    y[c] *= 0.5 * (1 + erf(t[c] / (math.sqrt(2) * sigma)))
    return y

def pulses(t, edges, width, amp, shape=rise):
    y = np.zeros_like(t)
    for e in edges:
        for at, s in ((e, amp), (e + width, -amp)):
            m = (t > at - 1e-3) & (t < at + 0.3)
            y[m] += s * shape(t[m] - at)
    return y

def lopsided(t):                                # a minimum-phase RC-like edge
    return 0.7 * rise(t) + 0.3 * rise(t - 30e-6)

def write(prefix, x, stamps):
    s = np.zeros((len(x), 2)); s[:, 0] = x
    (np.clip(s, -1, 1) * (2**31 - 1)).astype('<i4').tofile(prefix + '.s32')
    with open(prefix + '.ts', 'w') as f:
        f.writelines(f"{a} {b} {c:.1f}\n" for a, b, c in stamps)

def case(name, secs=40, amp=0.22, noise=2.5e-4, width=0.1, off=3.7e-6, drop=(), clicks=0,
         invert=False, shape=rise, step=None, silent=False, args=(), check=None):
    rng = np.random.default_rng(1)
    s0 = 1000.3                                 # system time of sample 0
    n = np.arange(secs * RATE // PERIOD * PERIOD); t = n / FS     # since sample 0, in seconds
    true = np.array([k + off - s0 for k in range(1001, 1000 + secs) if k - 1000 not in drop])
    x = np.zeros(len(n)) if silent else pulses(t, true, width, amp, shape)
    for c in rng.uniform(1, secs - 1, clicks):  # both spikes and false steps
        i = int(c * RATE); x[i:i + rng.integers(1, 400)] += rng.choice([-1, 1]) * rng.uniform(.1, .5)
    x += rng.normal(0, noise, len(x))
    if invert: x = -x
    stamps = []
    for i in range(PERIOD, len(n) + 1, PERIOD):
        hw = i + rng.uniform(5, 300)            # the stamp is taken some time after the read
        sysns = (s0 + hw / FS) * 1e9 + (step[1] * 1e9 if step and hw / FS > step[0] else 0)
        stamps.append((i, int(round(sysns)), hw / RATE * 1e9))
    with tempfile.TemporaryDirectory() as d:
        write(d + '/s', x, stamps)
        out = subprocess.run([HERE + '/jack-ppsd', '-v', '-r', d + '/s', *args],
                             capture_output=True, text=True, timeout=60).stdout
    T = np.array([float(m[1]) for m in re.finditer(r'^edge .* sys (\d+\.\d+)', out, re.M)]) * 1e-9
    rej = len(re.findall('^rejected', out, re.M))
    truth = true + s0
    if step: truth = np.where(true > step[0], truth + step[1], truth)
    err = np.array([v - truth[np.argmin(np.abs(truth - v))] for v in T]) * 1e9
    want = len(true)
    s = f"mean {err.mean():+7.1f}  sd {err.std():6.1f}  worst {np.abs(err).max():7.1f} ns" if len(err) else "no edges"
    ok = check(err, len(T), rej, want, out)
    print(f"{'ok  ' if ok else 'FAIL'} {name:34s} {len(T):3d} of {want:2d} edges, {rej:2d} rejected, {s}", flush=True)
    if not ok: print("     " + "\n     ".join(l for l in out.splitlines() if not l.startswith('edge'))[:1500])
    return ok

def good(sd, mean, lost):
    return lambda e, n, r, w, o: n >= w - 21 - lost and abs(e.mean()) < mean and e.std() < sd and np.abs(e).max() < 6 * sd

CASES = [
    # White noise of 2.5e-4 on this edge allows 13.8 ns at best (Cramer-Rao). AC coupling makes
    # the edge look about 10 ns early; that is part of the fixed delay, not an error.
    # About 20 pulses go to the level (3), the shape (16) and the first gap (1).
    dict(name="clean", noise=0, check=good(2, 20, 0)),
    dict(name="noise as measured", check=good(20, 30, 0)),
    dict(name="ten times weaker pulse", amp=.022, check=good(200, 150, 0)),
    dict(name="other sub-sample position", off=1.1e-6, check=good(20, 30, 0)),
    dict(name="lopsided edge", shape=lopsided, noise=0, check=lambda e, n, r, w, o: n >= w - 21 and e.std() < 5),
    dict(name="inverted signal", invert=True, secs=60,
         check=lambda e, n, r, w, o: 'flipping' in o and n >= w - 41 and abs(e.mean()) < 30 and e.std() < 20),
    dict(name="three pulses missing", drop=(25, 26, 31), check=good(20, 30, 0)),
    dict(name="clicks and false steps", clicks=25, secs=60, check=lambda e, n, r, w, o: n >= 15 and np.abs(e).max() < 2000),
    dict(name="clock stepped 50 ms", step=(28.0, .05), check=good(20, 30, 2)),
    dict(name="clock stepped back 2 us", step=(28.0, -2e-6), check=good(20, 30, 2)),
    dict(name="no pulse, only noise", silent=True, check=lambda e, n, r, w, o: n == 0),
    dict(name="random clicks, no pulse", silent=True, clicks=60, check=lambda e, n, r, w, o: n == 0),
]

def run(i): return case(**CASES[i])

def main():
    with multiprocessing.get_context('fork').Pool(3) as p: r = p.map(run, range(len(CASES)), 1)
    print(f"{sum(r)} of {len(r)} passed"); return 0 if all(r) else 1

def live(prefix, secs, off):
    """Pulses 'off' seconds after each second of this machine's clock, in real time."""
    a = open(prefix + '.s32', 'wb', buffering=0); b = open(prefix + '.ts', 'w', buffering=1)
    s0 = time.time_ns(); i = 0; rng = np.random.default_rng()
    base = s0 // 10**9; f0 = (s0 - base * 10**9) * 1e-9
    try:
        while i < secs * RATE:
            i += PERIOD
            while (now := time.time_ns()) - s0 < i / FS * 1e9 + 50000: time.sleep(.0005)
            t = f0 + np.arange(i - PERIOD, i) / FS        # seconds since base
            k = int(t[0])
            x = pulses(t, [k - 1 + off, k + off, k + 1 + off], .1, .22) + rng.normal(0, 2.5e-4, PERIOD)
            s = np.zeros((PERIOD, 2)); s[:, 0] = x
            b.write(f"{i} {now} {(now - s0) * FS / RATE:.1f}\n")
            a.write((s * (2**31 - 1)).astype('<i4').tobytes())
    except BrokenPipeError:
        pass

if __name__ == '__main__':
    if len(sys.argv) > 2 and sys.argv[1] == 'live':
        live(sys.argv[2], float(sys.argv[3]) if len(sys.argv) > 3 else 60, float(sys.argv[4]) if len(sys.argv) > 4 else 37.25e-6)
    else:
        sys.exit(main())
