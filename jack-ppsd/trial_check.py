#!/usr/bin/env python3
"""Judge a jack-ppsd trial from chrony's logs, and work out the offset for gpsj-chrony.conf.

    python3 trial_check.py [REFID] [START, as "YYYY-MM-DD HH:MM" local time]

Needs chrony's "log measurements refclocks tracking", and reads rotated logs too.
Only uses times when the best NTP server's replies had hardware receive timestamps,
because kernel timestamps shift the system clock (REPORT.md, finding 7).
"""
import datetime as dt
import glob
import gzip
import sys

import numpy as np

REFID = sys.argv[1] if len(sys.argv) > 1 else "JACK"
START = dt.datetime.fromisoformat(sys.argv[2]).timestamp() if len(sys.argv) > 2 else 0
LOGS = "/var/log/chrony/"
BLOCK = 900         # seconds
SETTLE = 900        # ignored after the first pulse, while chrony settles


def rows(name, keep=None):
    """Data lines of a log and its rotated copies, as (unix time, fields), in time order."""
    out = []
    for path in glob.glob(LOGS + name + ".log*"):
        opener = gzip.open if path.endswith(".gz") else open
        with opener(path, "rt", errors="replace") as f:
            for line in f:
                p = line.split()
                if len(p) > 6 and p[0][:2] == "20" and (keep is None or keep(p)):
                    t = dt.datetime.fromisoformat(f"{p[0]}T{p[1][:15]}+00:00").timestamp()
                    if t >= START:
                        out.append((t, p))
    return sorted(out, key=lambda r: r[0])


def local(t):
    return dt.datetime.fromtimestamp(t).strftime("%m-%d %H:%M")


pulses = [(t, float(p[7]) * 1e6) for t, p in rows("refclocks", lambda p: p[2] == REFID and p[6] != "-")]
if len(pulses) < 2 * SETTLE:
    sys.exit(f"only {len(pulses)} pulses from {REFID}: too few to judge")
t, late = np.array(pulses).T
late = -late        # chrony logs a late pulse as negative

gaps = np.diff(t)
missing = int(np.sum(np.round(gaps) - 1))
print(f"{REFID}: {len(t)} pulses, {local(t[0])} to {local(t[-1])} ({(t[-1] - t[0]) / 3600:.1f} h)")
print(f"missing: {missing}, longest gap {gaps.max():.0f} s")

# Pulse to pulse, leaving out pulses next to a clock update.
updates = np.array([u for u, _ in rows("tracking")])
near = np.searchsorted(updates, t[2:] + 1.05) - np.searchsorted(updates, t[:-2] - 0.05)
calm = (near == 0) & (np.abs(t[2:] - t[:-2] - 2) < 0.1)
if calm.sum() >= 20:
    jitter = np.sqrt(np.mean(np.diff(late, 2)[calm] ** 2) / 6) * 1e3
    print(f"pulse to pulse: {jitter:.0f} ns RMS ({calm.sum()} samples)")

servers = {}
for u, p in rows("measurements"):
    if len(p) > 15 and u >= t[0]:
        servers.setdefault(p[2], []).append((u, float(p[12]) * 1e6, p[-1] == "H"))
servers = {k: np.array(v) for k, v in servers.items() if len(v) > 20}
if not servers:
    sys.exit("no NTP server to compare with")
best = min(servers, key=lambda k: np.median(servers[k][:, 1]))
m = servers[best]

print("\nblock          late us   scatter   round trip us")
good = []
for a in np.arange(t[0] + SETTLE, t[-1] - BLOCK / 2, BLOCK):
    q, s = (t >= a) & (t < a + BLOCK), (m[:, 0] >= a) & (m[:, 0] < a + BLOCK)
    if q.sum() < BLOCK / 2 or s.sum() < 5:
        continue
    hardware = m[s, 2].mean() > 0.8
    print(f"{local(a)}  {np.median(late[q]):8.1f}  {late[q].std():8.1f}  {np.median(m[s, 1]):8.0f}"
          f"{'' if hardware else '   skipped: kernel timestamps'}")
    if hardware:
        good.append(np.median(late[q]))
if not good:
    sys.exit("\nno block had hardware timestamps, so there is no offset to suggest")
good = np.array(good)
print(f"\n{len(good)} usable blocks: median {np.median(good):.1f} us late, "
      f"range {good.min():.1f} to {good.max():.1f}")
print(f"for gpsj-chrony.conf:   offset {np.median(good) * 1e-6:.7f}")
