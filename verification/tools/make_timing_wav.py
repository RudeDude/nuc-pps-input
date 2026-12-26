#!/usr/bin/env python3
"""Test signal for jack_timing.sh: left = 1 kHz tone, right = 10 pulses/s.

Both come from one player clock, so the tone measures that clock and the pulses
measure single-edge timing against it.  make_timing_wav.py OUT.wav [minutes]
"""
import sys, wave
import numpy as np

n = np.arange(4800)                                   # 0.1 s at 48 kHz
left = 0.5 * np.sin(2 * np.pi * n / 48)
right = np.where(n < 240, 0.5, 0.0)                   # 5 ms wide
block = (np.stack([left, right], 1) * 32767).round().astype('<i2').tobytes()
minutes = float(sys.argv[2]) if len(sys.argv) > 2 else 8
with wave.open(sys.argv[1], 'wb') as w:
    w.setnchannels(2); w.setsampwidth(2); w.setframerate(48000)
    w.writeframes(block * int(minutes * 600))
