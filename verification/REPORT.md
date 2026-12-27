# Verification report, 2026-12-26

**The front headset jack works as a PPS input, and it is the recommended route.** It needs no custom kernel module, no soldering inside the case and no opened case. A test edge played by another computer was timed to 5 ns RMS, and reopening the audio device did not change the delay by a measurable amount. Real GNSS pulses were then timed to about 20 ns RMS, including the receiver's own jitter. The fixed delay is still unknown.

Host: Intel NUC7i7BNH, Realtek ALC283 (subsystem `8086:2068`), Ubuntu 6.8.0-163-generic, chrony 4.5. The plan is in [PLAN.md](PLAN.md) and the claims under test are in [REVIEW.md](REVIEW.md). Raw outputs stay in `verification/results/`, which git ignores.

## Goal

A GNSS-fed Stratum 1 server that can also serve PTP, ideally as steady as the current Raspberry Pi 3 (std-dev 100-138 ns from its status page, see finding 8). The acceptable limit is 10 µs accuracy and 100 µs std-dev. Opening the case is allowed. The headset jack is preferred because others could repeat it.

The plan says to stop if stage 4 is accurate enough. That does not apply, because a network source cannot make this a Stratum 1 server.

## Results

| Stage | Result | Key number | Review items |
|---|---|---|---|
| 0 Baseline | Done | CPUs 0+2 and 1+3 share cores | CPU 2 is not a spare core: confirmed. Item 7 is out of date: `GPS0` is no longer configured, so chrony would log "Invalid lock refid" and run the PPS unlocked. |
| 1 Audio timestamps | **Pass** | 2 ns RMS after correction, 4.2 µs before | Item 2 confirmed: `avail` varies by 650-830 µs. New: a driver scaling bug, below. |
| 2 IR receiver | **Pass** | 69.43 µs per byte; 10 of 10 on every check | Items 4, 5 and 6 supported |
| 3 Headset jack | **Pass** | 5 ns RMS edge jitter | Jack usable: confirmed. Microphone contact wired: **not confirmed**. The earpiece contacts work instead. |
| 4 LAN path | **Pass** | std-dev 14.7 to 10.6 µs; 95th percentile 59.5 to 12.7 µs | Its fixed offset cannot be checked, as the review said |

Items 1, 3, 8, 9 and 10 were not tested on this host.

## Finding 1: the driver mis-scales hardware audio timestamps above 48 kHz

`azx_get_sync_time()` adds the position inside the current link frame as `wallclk_cycles / (500 * runtime->rate)`. The cycles are 24 MHz and a link frame always lasts 1/48000 s, so the divisor should use 48000, not the stream rate. At 192 kHz, up to 20.8 µs is recorded as 5.2 µs.

| Rate | Driver, RMS | Predicted from the bug | Corrected, RMS |
|---|---|---|---|
| 48 kHz | 0 ns | 0 ns | 0 ns |
| 96 kHz | 2836 ns | 2854 ns | 1 ns |
| 192 kHz | 4258 ns | 4272 ns | 2 ns |

Software can undo it without a kernel change:

```text
frames = floor(T_aud * rate)
T_aud' = frames/rate + (T_aud - frames/rate) * rate/48000
```

The same line was in mainline (`sound/hda/common/controller.c`) on 2026-12-26. It is reported on [linux-sound](https://lore.kernel.org/linux-sound/CAKuZNtMOTsmBXOJ4RJp8vLwoPo8qyU3jTs+-AA+7DUahSM8srA@mail.gmail.com/T/#u).

The 2 ns figure shows that the audio and system timestamps agree, probably because both come from one crystal. It is not PPS accuracy.

## Finding 2: how to turn the jack into a stereo input

1. Set the codec model to `dell-headset-multi` and reconfigure. No program may hold the sound controls open; here `wireplumber` had to be stopped.
2. Record briefly from the internal microphone. Otherwise its converter (`0x11`) keeps a stale stream number, and capture from the jack's converter (`0x08`) fails with an I/O error.
3. Plug in, and select **Headset Mic** for about 3 seconds.
4. Select **Headphone Mic**. The jack is now a two-channel input and cannot play sound.

Step 3 matters. Selecting Headphone Mic directly gave -87 dBFS, the same as unplugged. The likely reason, from the source, is that coefficients `0x1b` and `0x32` are set only by the earlier modes.

| Test | Left | Right |
|---|---|---|
| Voice into left earpiece | -20 dBFS | -43 dBFS |
| Voice into right earpiece | -43 dBFS | -20 dBFS |
| Voice at the headset microphone | -49 dBFS | -50 dBFS |

So tip and ring are independent inputs, and an ordinary three-contact plug works. Both carry **1.885 V DC**, measured with nothing connected.

## Finding 3: edge timing through the jack

A Windows computer played a 1 kHz tone on one channel and 10 pulses per second on the other. Each edge was compared with the tone from the same player. Test edges were 0.22 of full scale with a 15.6 µs rise.

| Measurement | Result |
|---|---|
| Edge jitter, matching the whole edge shape | **5.0 ns RMS**, worst 21 ns (596 edges) |
| Edge jitter, half-height crossing | 34.9 ns RMS, mostly sub-sample position error |
| Delay step at each of 11 reopens | 6.4 ns sd, largest 14 ns |
| Same analysis with no reopen | 6.4 ns sd, largest 16 ns |
| Slow wander of both computers' clocks over 60 s, cubic drift removed | 24.5 ns RMS |
| Same, over the 12 recordings of the reopen test, quadratic drift removed | 55 ns RMS |

The analysis was checked on simulated recordings and recovered known delay steps of 42 ns and 5208 ns.

What this does not show:

- the fixed delay through the codec
- whether that delay changes after a reboot, a replug or a temperature change
- behaviour over more than a few minutes
- total clock error, which adds receiver jitter and the NUC's own drift between pulses

## Finding 4: the daemon works on the live jack

`jack-ppsd/jack-ppsd` sets up the jack, times each pulse and can feed chrony. In a 60 s live run, with the same Windows computer at full volume, it timed 578 of 578 pulses.

| Measurement | Result |
|---|---|
| Pulse to pulse, on the audio clock | 2.6 ns RMS |
| Pulse to pulse, on the system clock | 13.8 ns RMS |
| Drift over 60 s, on the system clock | 3.6 µs RMS |

The system clock figures are worse because chrony was steering that clock from the LAN. Its rate changed about every 4 s, the polling interval, once by about 7 ppm. This is the wander a local PPS should remove.

**Input level:** a tone measured at 0.572 V AC (0.81 V peak) read -5.9 dBFS, so full scale is about **1.6 V peak** at 0 dB gain. It depends on the multimeter being accurate at 1 kHz.

The daemon also passed 12 simulated tests with known answers (`jack-ppsd/test_ppsd.py`). Pulses sent to a private chrony 37.250 µs late were logged at -37.230 µs, which confirms the sign.

## Finding 5: IR port jitter is a few µs, if the CPU is kept out of deep sleep

A TV remote repeats its code every 45.1 ms, and each repeat restarts the receiver. The regularity of those restarts tests the whole chain: remote, IR receiver, sampling and interrupt. The normal `ite-cir` driver was traced, not changed.

| CPU sleep states | Jitter per pulse, whole chain | First interrupt late by, worst |
|---|---|---|
| Normal | 83 µs RMS (10 presses) | 296 µs |
| Limited to C1 | **3.3 µs RMS** (17 presses, 95% range 2.4 to 4.2) | 33 µs (36 µs after 10 ms idle) |

- A free-running 8.68 µs sampler alone would give 2.5 µs, so sampling could account for most of it. Whether sampling locks to the edge is still unknown.
- The chip's byte clock wanders by 6 to 8 µs within one burst. Averaging over a burst therefore made the result worse (8.0 µs), and lateness figures below about 10 µs are not reliable.
- The original estimates in `hardware/cir-pps.md` (5-15 µs wired, 15-40 µs optical) were too low with normal sleep states and, through the IR window, too high with sleep limited.
- The jack is still several hundred times steadier, and its hardware timestamps do not depend on CPU sleep.

The fixed delay through the IR receiver is unknown. Reproduce with `cir_jitter.sh` and `cir_jitter.py`.

## Finding 6: real GNSS pulses work through the jack

The NEO-M9N's PPS drove the jack through 5.1 kΩ and 1 kΩ, with no capacitor, while staying connected to the Pi.

| Measurement, 100 s | Result |
|---|---|
| Pulses timed | 100 of 100 |
| Polarity and width found | not inverted, 100.0 ms |
| Step | 28.7% of full scale (24 to 34% predicted) |
| Pulse to pulse, on the audio clock | **19.5 ns RMS** |
| Same, over 100 s with smooth drift removed | 21.8 ns RMS, worst 71 ns |
| Pulse against the LAN-steered system clock | 156.4 µs late on average, wandering 154.6 to 158.4 µs |

The jitter includes the GNSS receiver's own. The jack alone gave 3 to 5 ns on the bench. The step size implies an input resistance of about 4.7 kΩ.

**The 156 µs is not the jack's delay.** It is that delay plus the system clock's own error from the LAN, and the two cannot be separated with this setup.

## Finding 7: the jack exposed a clock error that NTP could not see

A trial started on 2026-12-26 at 13:58, with chrony logging the pulse as `noselect`. In the first 69 minutes it logged 4,103 of 4,103 pulses, at 23 ns RMS from pulse to pulse.

At 14:30:47, `ptp4l -i eno1 -m -s -A` was run on the NUC. By default it sets the network card to timestamp PTP packets only, and it does not restore the setting when it exits. From 14:30:48 every NTP reply had a kernel receive timestamp instead of a hardware one. Those come about 105 µs later, all in one direction, so NTP places the clock wrong by half of that.

| | 14:05 to 14:29 | 14:29 to 14:33 | 14:33 to 14:40 |
|---|---|---|---|
| Round trip to the Pi, as measured | about 430 µs | 487 µs | 536 µs |
| Pulse against the system clock, average | 156 µs late | 128 µs late | 105 µs late |
| Same, scatter | 3.4 µs | 31 µs, over a range of 120 µs | 12 µs |

The clock's shift matched half of the extra round trip in each 5-minute block:

| From | Clock shift | Half the extra round trip |
|---|---|---|
| 14:30 | 43 µs | 45 µs |
| 14:35 | 49 µs | 53 µs |
| 14:40 | 44 µs | 46 µs |
| 14:45 | 60 µs | 52 µs |
| 14:50 | 61 µs | 51 µs |

**The clock moved, not the jack.** The Pi's own clock stayed within 0.2 µs of its GNSS pulse, and between chrony's updates the NUC clock's rate followed the frequency chrony had set (correlation 0.99). An earlier version of this report blamed a slow network. That was wrong.

**Restoring the setting reversed the shift.** `hwstamp_ctl -i eno1 -t 1 -r 1` was run at 15:36:35, and hardware timestamps returned within a second. The pulse had read 102 µs late. From 15:37:35 to 15:44 it read 148 to 160 µs late (one-minute medians), against 156 µs before the fault. No pulses were missed.

- `hwstamp_ctl -i eno1` shows the setting: `rx_filter 1` is right for chrony, `12` is PTP only.
- `ptp4l` must use `hwts_filter full` on this machine. See `ptp/`.
- `trial_check.py` ignores periods without hardware timestamps.

To repeat the jitter figure, use the "Cooked offset" column of `refclocks.log` and skip pulses next to a clock update. The raw column includes chrony's own corrections.

## Finding 8: a month of history, and what it can show

Both machines record their clock offset every minute, from 2026-11-30.

| Clock offset, standard deviation | Pi | NUC |
|---|---|---|
| 30 days to 2026-12-26 | 138 ns | 39.5 µs |
| Typical day | 128 ns (last 24 hours) | 28 µs (14 to 108 µs) |
| After fast polling, 11:45 to 13:58 on 2026-12-26 | | 2.7 µs |

**These figures are chrony's estimate of its own error, not the true error.** From 14:33 to 14:40 the NUC's recorded average was 0.7 µs, while the pulses showed that its clock had moved by about 50 µs. The figures are fair for the Pi, which follows a pulse. On the NUC they miss any constant error in the network or its timestamps. Part of the gain from fast polling may also be the estimate shrinking, not the clock improving.

**The path to the Pi was steady.** From 11-27 to 12-25 the daily median round trip was 389 to 438 µs.

**The NUC's crystal looks good enough to follow the jack.** With chrony's corrections undone for a quiet 24 minutes, the clock drifted from a steady rate by about 114 ns over 16 s, which is the refclock's polling interval. That suggests a standard deviation near 100 ns, similar to the Pi. It is an estimate from one short window. The same method did not work on the disturbed period.

## Build plan

**1. Input circuit.** Do not connect the PPS pin directly. The version without a capacitor, below, is built and works. This one is calculated only:

```text
PPS 3.3 V ── 4.7 kΩ ──┬── 1 µF film ── tip
                      1 kΩ
GND ──────────────────┴─────────────── sleeve
```

The step would be about 0.49 V, or 31% of full scale, for the input resistance of 4.7 kΩ found in finding 6. Bench edges of 22% and 42% both worked. It draws about 0.6 mA from the PPS pin. Leave the ring unconnected, and put the resistors at the receiver end of the cable.

**Without a capacitor:** 5.1 kΩ in place of 4.7 kΩ, 1 kΩ, and a direct wire to the tip works, see finding 6. The bench tests used a plain cable with no capacitor. The NUC probably has its own, because the same contacts also drive headphones, but that has not been confirmed. The daemon handled simulated droop time constants from 1 ms to 1 s; the bench recordings showed about 19 ms.

**2. PPS source.** Use the NEO-M9N. One pulse output should be able to drive both the Pi's GPIO and this light load, which keeps the Pi running as an independent check. The u-blox 7 stick would need soldering and has more jitter.

The receiver already corrects for its antenna cable: `CFG-TP-ANT_CABLEDELAY` is 40 ns. The pulse reaching the jack and the Pi includes that correction, so do not add it again in chrony or the daemon. Change it if the antenna cable changes. Do not put the jack's delay in the receiver's user delay setting, because that would also shift the Pi's pulse.

**3. Daemon.** Built and running as a service, see `jack-ppsd/`. Starting after a reboot is not tested yet. A desktop sound program could take the device during startup. The daemon now logs that and retries; before, it waited silently.

**4. Trial.** In progress, see finding 7. Let it run for at least a day, then check for missed pulses, slow drift and the effect of temperature.

**5. Fixed delay.** This decides real accuracy. The Pi over the LAN cannot provide it: the round trip is 430 µs, so a constant error could reach about 215 µs. Use a second input fed from the same receiver, such as a borrowed I210, or an oscilloscope method.

**6. PTP.** chrony steers the system clock, `phc2sys` copies it to a virtual clock on `eno1`, and `ptp4l` serves that. The files and steps are in `ptp/`. chrony's manual says it assumes the card's own clock runs free, and that a PTP daemon should use a virtual clock instead. An earlier version of the files steered the card's own clock.

The chain was rehearsed with a simulated pulse and software timestamps. chrony followed `GPSJ`, `ptp4l` became grandmaster, and both fell back correctly when the pulse stopped. The announcement also changed to "unknown" when the served clock was made wrong or unreadable. The virtual clock, `phc2sys` and hardware timestamps shared with chrony are still untested, because they need root.

**If the jack fails:** use the DMIC header, whose converter passed stage 1. After that, an I210-T1 over Thunderbolt.

## Before publishing

- **Earlier work exists.** `ntpd` has long had [audio reference clock drivers](https://www.eecis.udel.edu/~mills/ntp/html/audio.html). A search summary also described a 2009 time-nuts thread that suggests feeding 1PPS to a sound card channel and interpolating to under 1 µs. The original posts could not be opened, so find and read them before citing.
- **What may be new** is combining this with hardware cross-timestamps, so that the edge time does not depend on software delays. A few searches found no example, which is not proof.
- **One machine only.** Repeat on another NUC, and on another codec if possible.
- **Tools:** `hda_xtstamp.c`, `jack_test.sh`, `jack_rec.c`, `jack_timing.py` and `make_timing_wav.py` in `verification/tools/`, and the daemon in `jack-ppsd/`.

## Repository corrections

The errors listed in [REVIEW.md](REVIEW.md) and the findings above were applied to the README and `hardware/` on 2026-12-26. Items 3, 8, 9 and 10 were corrected from the sources, not from tests on this host. REVIEW.md and PLAN.md are kept as written.

## Changes made to the NUC

| Change | How to undo |
|---|---|
| `jack-ppsd` service, chrony refclock and codec model setting | See `jack-ppsd/README.md` |
| Mixer levels | After undoing the above: `sudo alsactl -f verification/results/03-mixer-before.state restore 0` |
| Fast polling of the LAN server (`minpoll 0 maxpoll 2` in `chrony.conf`) | Remove those two options and restart chrony. Before, the server was listed twice, once with `minpoll 5` and once with the defaults |
