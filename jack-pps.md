# jack-ppsd: PPS through a headset jack

Times a GNSS pulse-per-second signal on the front headset jack of an Intel NUC7i7BNH and passes it to chrony. The program itself is [jack-ppsd](jack-ppsd/README.md), a separate repository. All measurements are in the [verification report](verification/REPORT.md).

**Status, 2026-12-26:** works with real GNSS pulses at 19.5 ns RMS pulse to pulse, receiver included. In the first 69 minutes under chrony it timed 4,103 of 4,103 pulses. Starting after a reboot has not been tested. The jack's fixed delay is not known, so chrony measures the pulse but does not follow it yet.

## Wiring

```text
PPS 3.3 V ── 5.1 kΩ ──┬────── tip (end of the plug)
                      1 kΩ
GND ──────────────────┴────── sleeve (contact nearest the cable)
```

- **Do not connect a PPS pin directly to the jack.** 3.3 V is twice the input's full scale of about 1.6 V.
- Use an ordinary three-contact plug and leave the middle ring unconnected.
- Put the resistors at the receiver end of the cable.
- The circuit draws about 0.5 mA, so one PPS output can also feed another device. Here it still feeds a Raspberry Pi.
- The pulse must be shorter than half a second. Tested at 100 ms.
- The jack cannot play sound while it is used this way.

This gave a pulse of 28.7% of full scale. Bench signals of 22% and 42% also worked.

## Build and test

```bash
sudo apt install gcc libasound2-dev python3-numpy
gcc -O2 -Wall -Wextra -o jack-ppsd jack-ppsd.c -lasound -lm
python3 test_ppsd.py
```

The tests use simulated pulses with known times: noise, clicks, missing pulses, an inverted signal and clock steps. All 12 should pass.

**Set the codec model.** The jack only works as an input with the `dell-headset-multi` setting. Install the setting file and reboot:

```bash
sudo install -m 644 jack-ppsd-modprobe.conf /etc/modprobe.d/jack-ppsd.conf
```

**Try it without chrony.** Wire the circuit, then:

```bash
sudo ./jack-ppsd -v -t 120
```

After about 25 seconds it should report that it learnt the pulse shape, then print a line for each pulse. Look for a step between about 0.1 and 0.5 of full scale and no `CLIPPING`.

### Desktop sound programs

Only one program at a time can record from `hw:0,0`. `jack-ppsd` also closes the device for several seconds while it sets up the jack, so another program could take it then.

- **While running:** WirePlumber and PipeWire ran beside `jack-ppsd` for the first hours of the trial, and no pulse was lost.
- **At boot:** not tested yet.
- **If the device is taken,** the log says `cannot open hw:0,0: Device or resource busy, still trying`, and the daemon retries every 5 seconds. The copy installed for the trial is older: it waits without logging anything.

To see who has it, and to free it from your own desktop session:

```bash
sudo fuser -v /dev/snd/pcmC0D0c
systemctl --user stop wireplumber
```

## Install

```bash
sudo install -m 755 jack-ppsd /usr/local/sbin/
sudo install -m 644 jack-ppsd.service /etc/systemd/system/
sudo install -m 644 jack-ppsd-chrony.conf /etc/chrony/conf.d/jack-ppsd.conf
sudo systemctl daemon-reload
sudo systemctl restart chrony
sudo systemctl enable --now jack-ppsd
```

Check it with `journalctl -u jack-ppsd` and `chronyc sources`. `JACK` appears with a `?`, because the supplied setting is `noselect`: chrony logs the pulse but ignores it.

To judge jitter, use the "Cooked offset" column of chrony's `refclocks.log`, away from clock updates. The raw offset includes chrony's own corrections.

### Undo

```bash
sudo systemctl disable --now jack-ppsd
sudo rm /usr/local/sbin/jack-ppsd /etc/systemd/system/jack-ppsd.service
sudo rm /etc/modprobe.d/jack-ppsd.conf /etc/chrony/conf.d/jack-ppsd.conf
sudo systemctl daemon-reload
```

Then reboot.

## Before chrony follows it

The steps are in [ptp/README.md](ptp/README.md). It uses `jack-ppsd/trial_check.py` to judge the trial and [ptp/gpsj-chrony.conf](ptp/gpsj-chrony.conf) as the final chrony setting. The reasons:

1. **Set the fixed delay.** chrony's `offset` option cancels it: if pulses read 156 µs late, use `offset 0.000156`. Matching another clock over the LAN also copies that path's error. A second PPS input fed by the same receiver, such as an Intel I210, would measure it properly.
2. **Remove `noselect`.** Keep at least one NTP server, because the pulse does not say which second it marks. Do not use chrony's `lock` option for this: `lock` only pairs with another local refclock, not an NTP server.
3. **Leave out the antenna cable** if the receiver already corrects for it. This one does (`CFG-TP-ANT_CABLEDELAY` = 40 ns).

## How it works

1. **Connects the jack.** It records briefly from the internal microphone to clear a stale stream number, waits for a plug, selects *Headset Mic*, then *Headphone Mic*. The order matters.
2. **Timestamps the samples.** ALSA's `LINK_SYNCHRONIZED` timestamps pair the audio clock with the system clock in hardware. The daemon corrects a [driver scaling error](verification/REPORT.md#finding-1-the-driver-mis-scales-hardware-audio-timestamps-above-48-khz) that affects rates above 48 kHz.
3. **Learns the pulse.** It averages 16 pulses, and works out from the pulse width whether the signal is inverted.
4. **Times each edge** by comparing its phase with the average, which gives far better resolution than one 5.2 µs sample. It rejects edges with the wrong shape or spacing.
5. **Sends chrony** how far past the second the system clock read.

It sets the jack up again if the plug is pulled, another program changes the input, or no good pulse arrives for 60 seconds.

## Options

| Option | Meaning | Default |
|---|---|---|
| `-s PATH` | chrony SOCK refclock to feed | none |
| `-c left\|right` | tip or ring | left (tip) |
| `-i SECONDS` | time between pulses | 1 |
| `-p auto\|pos\|neg` | polarity | auto |
| `-l N` | pulses to learn from, 4 to 64 | 16 |
| `-t SECONDS` | stop after this many seconds of capture (excludes plug wait and setup) | run on |
| `-n` | leave the mixer and jack alone | set them up |
| `-D`, `-C` | ALSA capture and control devices | `hw:0,0`, `hw:0` |
| `-r PREFIX` | replay a recording made with `jack_rec` | |
| `-v` | print every pulse | off |

## Other machines

Untested. The audio controller must support hardware cross-timestamps: `verification/tools/hda_xtstamp` reports `LINK_SYNCHRONIZED: YES` if it does. The jack setup is specific to this codec and board. A machine with a real line input could use `-n` and skip it.
