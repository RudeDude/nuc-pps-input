#!/usr/bin/env python3
"""Analyse cir_jitter.sh: how late interrupts are, and how sampling locks to an edge.

The receiver sends a byte every 69.43 us from the edge that woke it, so its byte
count is a ruler. Lateness is measured against the earliest arrivals of each train.
The ruler itself wanders by several us within a train, so lateness below about 10 us
is not meaningful. The whole-chain test at the end does not depend on it.
"""
import os, re, sys
import numpy as np
R = sys.argv[1] if len(sys.argv) > 1 else os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', 'results')
SAMPLE = 8.68; FIFO = 17
STATES = ['POLL', 'C1', 'C1E', 'C3', 'C6', 'C7s', 'C8', 'C9', 'C10']

def fit_byte(groups):
    """Byte time (us) that makes the arrivals of every press hug a straight line."""
    lo, hi = 69.38, 69.48
    cost = lambda s: sum(np.sum(np.minimum((y := t - s * n) - y.min(), 40)) for t, n in groups)
    for _ in range(4):
        g = np.linspace(lo, hi, 41); k = g[np.argmin([cost(s) for s in g])]; w = (hi - lo) / 20; lo, hi = k - w, k + w
    return k

def show(name, v):
    v = np.asarray(v)
    if len(v): print(f"  {name:38s} n={len(v):5d}  median {np.median(v):6.1f}  sd {v.std():6.1f}  95% {np.percentile(v,95):6.1f}  worst {v.max():6.1f} us")

def irq(name):
    f = os.path.join(R, f'02-cir-irq-{name}.txt')
    if not os.path.exists(f): return
    a = np.array([[int(x) for x in l.split()] for l in open(f) if re.fullmatch(r'\d+ \d+ \d+ \d+ \d+\s*', l)])
    print(f"\nInterrupts, {name}: ", end='')
    if len(a) < 20: print("too few"); return
    a = a[a[:, 4] > 0]
    # The driver idles the receiver in long pauses, also between the remote's repeats. Every
    # restart is a new edge with a new byte count.
    dt = np.diff(a[:, 0]) / 1e3; cut = np.where(dt - 69.44 * a[1:, 4] > 500)[0] + 1
    wait = np.r_[1e9, dt[cut - 1]]; g = np.split(a, cut)
    wait = [w for w, x in zip(wait, g) if len(x) >= 10]; g = [x for x in g if len(x) >= 10]
    G = [((x[:, 0] - x[0, 0]) / 1e3, np.cumsum(x[:, 4]) - x[:, 4] + FIFO) for x in g]
    s = fit_byte(G); print(f"{len(g)} pulse trains, byte time {s:.4f} us, on CPU {sorted(set(a[:,1]))}")
    late = [t - s*n - np.min(t - s*n) for t, n in G]
    first = np.array([x[0] for x in late]); long = np.array(wait) > 5e5
    show("first interrupt, idle for seconds", first[long]); show("first interrupt, idle for 10 ms", first[~long])
    allv = np.concatenate(late); st = np.concatenate([x[:, 2] for x in g]); aw = np.concatenate([x[:, 3] for x in g])
    show("all interrupts", allv)
    for k in sorted(set(st)):
        m = (st == k) & (aw < 50e3)
        if m.sum() > 4: show(f"  woke the CPU from {STATES[k] if k < 9 else k}", allv[m])
    m = aw >= 50e3
    if m.sum() > 4: show("  CPU already awake", allv[m])

def bits():
    f = os.path.join(R, '02-cir-bits.txt')
    if not os.path.exists(f): return
    rows = [l.split() for l in open(f)]; P = {}
    for p, i, b, t, g in rows: P.setdefault(int(p), []).append((int(b, 16), int(t), int(g)))
    P = [np.array(v) for v in P.values() if len(v) > 1000]
    print(f"\nPolled samples: {len(P)} presses")
    if len(P) < 5: print("  too few"); return
    G = [((x[:, 1] - x[0, 1]) / 1e3, np.arange(1, len(x) + 1.)) for x in P]
    s = fit_byte(G); late = [t - s*n - np.min(t - s*n) for t, n in G]
    print(f"  byte time {s:.4f} us; typical polling gap {np.median(np.concatenate([x[:,2] for x in P]))/1e3:.1f} us")
    show("first byte of a press", [x[0] for x in late]); show("all bytes", np.concatenate(late))
    d = [np.min((t - s*n)[:len(t)//2]) - np.min((t - s*n)[len(t)//2:]) for t, n in G]
    print(f"  the chip's byte clock wanders: {np.std(d):.1f} us sd between the two halves of a train")
    E = []
    for x in P:
        b = np.unpackbits(x[:, 0].astype(np.uint8), bitorder='little').astype(int)
        E.append(np.where(np.diff(b))[0] + 1)
    K = np.bincount([len(e) for e in E]).argmax(); E = [e for e in E if len(e) == K]
    if K < 10 or len(E) < 5: print(f"  not enough identical presses ({len(E)}, {K} edges)"); return
    M = np.array(E, float); M = M[np.abs(M - np.median(M, 0)).max(1) < 12]
    m = M.mean(0); phi = np.zeros(len(M))
    for _ in range(20):                                  # position = shift + (1 + rate) * pattern
        A = np.stack([np.ones(K), m - m.mean()], 1)
        c = np.linalg.lstsq(A, (M - m).T, rcond=None)[0]
        m = m + ((M - m) - (A @ c).T).mean(0)
    phi = c[0] - c[1] * m.mean(); res = (M - m) - (A @ c).T
    unc = res.std() * 2 / K**.5
    print(f"  {len(M)} identical presses with {K} edges; {100*np.mean(M == np.median(M,0)):.0f}% of edges on the very same sample")
    print(f"  start of sampling against the remote's pattern: {phi.std()*SAMPLE:.2f} us sd (measurable to about {unc*SAMPLE:.2f};"
          f" a free-running sampler alone would give {SAMPLE/12**.5:.2f})")
    lv = np.arange(K) % 2                                # the train starts in a mark, so edge 0 ends it
    sd = res.std(0) * SAMPLE
    print(f"  pulse starts scatter {res[:, lv == 1].std()*SAMPLE:.2f} us sd, pulse ends {res[:, lv == 0].std()*SAMPLE:.2f}; steadiest edge {sd.min():.2f}, worst {sd.max():.2f}")
    print(f"  scatter of the later edges: {res.std()*SAMPLE:.2f} us sd (sampling steps plus the IR receiver)")

irq('normal'); irq('awake'); bits()

def repeats(name):
    """The remote repeats its code at a fixed interval and every repeat restarts the receiver,
    so the regularity of the restarts is the whole chain's jitter for one pulse."""
    f = os.path.join(R, f'02-cir-irq-{name}.txt')
    if not os.path.exists(f): return
    a = np.array([[int(x) for x in l.split()] for l in open(f) if re.fullmatch(r'\d+ \d+ \d+ \d+ \d+\s*', l)])
    if len(a) < 20: return
    dt = np.diff(a[:, 0]) / 1e3; g = np.split(a, np.where(dt - 69.44 * a[1:, 4] > 500)[0] + 1)
    s = 69.4438; T = []                                  # byte time from the polled test
    for x in g:
        t = (x[:, 0] - a[0, 0]) / 1e3; n = np.cumsum(x[:, 4]) - x[:, 4] + FIFO; k = n < 700
        T.append((t[0] - s*FIFO, np.min(t[k] - s*n[k]), len(x)))
    T = np.array([v[:2] for v in T if v[2] >= 10]); press = np.split(T, np.where(np.diff(T[:, 1]) > 5e5)[0] + 1)
    out = []
    for c in (0, 1):
        r = []
        for q in press:
            if len(q) < 4: continue
            i = np.arange(len(q)); r += [np.sum((q[:, c] - np.polyval(np.polyfit(i, q[:, c], 1), i))**2) / (len(q) - 2)]
        out.append((np.mean(r)**.5, len(r)))
    print(f"\nWhole chain, remote to timestamp, {name}: {out[0][1]} presses of 4 repeats")
    print(f"  using the first interrupt only: {out[0][0]:6.1f} us sd per pulse\n  using the whole burst:          {out[1][0]:6.1f} us sd per pulse")

repeats('normal'); repeats('awake')
