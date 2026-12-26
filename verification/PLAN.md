# Host verification plan for Claude Code

Goal: find out which PPS route this NUC can support **before buying parts or soldering**. Stages 0-4 need only a TV remote and a phone headset with a built-in microphone. Read [REVIEW.md](REVIEW.md) first for why each test exists.

| Stage | Question | Needs | Changes made |
|---|---|---|---|
| 0 | What is the current state? | nothing | none |
| 1 | Does the audio controller give hardware timestamps? | nothing | none |
| 2 | How does the IR receiver really behave? | TV remote | IR driver detached briefly |
| 3 | Is the headset jack's microphone wired? | phone headset | codec setting, cleared by reboot |
| 4 | How good can the existing LAN path get? | nothing | chrony polling, cleared by restart |
| 5 | Which route to build? | results above | none |

## How to run it

On the NUC, from the repo root:

```bash
sudo apt install gcc libasound2-dev alsa-utils ethtool
claude "Read verification/REVIEW.md and verification/PLAN.md. Follow the ground rules. Start at stage 0 and stop after each stage to show me the result."
```

Claude Code cannot answer a `sudo` password prompt. For each root command, it should print the exact line for you to run in a second terminal, then read the output file.

### Ground rules for Claude

1. Do one stage at a time. Report pass, fail or unclear, then wait.
2. Never run `sudo`. Give Don the command, writing output to `verification/results/`.
3. Do not edit `/etc`, install modules, blacklist drivers, reboot, or change BIOS settings.
4. Do not write to any I/O port or register except through `cir_probe.sh`.
5. Before any change, record the old value and state the undo command.
6. `verification/results/` is ignored by git because it can hold IP and MAC addresses. Only redacted summaries go in `verification/REPORT.md`.
7. Record measured numbers. If a result contradicts REVIEW.md, say so and trust the hardware.

Build the tools once:

```bash
mkdir -p verification/results
cd verification/tools
gcc -O2 -Wall -o hda_xtstamp hda_xtstamp.c -lasound -lm
gcc -O2 -Wall -o cir_probe cir_probe.c
cd ../..
```

## Stage 0: baseline

```bash
sudo verification/tools/collect.sh > verification/results/00-baseline.txt 2>&1
```

Answer these from the output:

- **Which CPUs share a core?** If CPU 0 and CPU 2 do, correct the IRQ pinning advice in `cir-pps.md`.
- **Has the kernel changed from 6.8.0-151?** If so, recheck the source-based claims.
- **Does `lockdown` show `[none]`?** Stage 2 needs that.
- **Does `chronyc ntpdata` show hardware TX and RX timestamping for the Stratum 1 server?** If either says kernel or daemon, stage 4 starts there.

## Stage 1: audio hardware timestamps

Decides both audio routes (DMIC header and headset jack).

```bash
sudo verification/tools/hda_xtstamp > verification/results/01-hda.txt 2>&1
```

If the device is busy, find the user with `fuser -v /dev/snd/*` and ask Don before stopping anything.

| Result | Meaning |
|---|---|
| `LINK_SYNCHRONIZED: YES`, residual under 1 µs RMS | **Pass.** Timestamps are good enough for a PPS daemon. |
| Residual 1-5 µs RMS | Usable. Look for a cause, such as dropped reads. |
| `NO`, or `actual_type` is anything else | **Fail.** Ordinary timestamps only, so the 2-5 µs estimate no longer holds. |

Also note the last line of each pass. A spread of several µs in `(frames_read+avail)/fs - T_aud` confirms review item 2: `avail` must not be used for timing.

These passes reopen the device but cannot show whether the codec's own delay changes on each open. That needs a real pulse, so list it as an open item for the build.

## Stage 2: IR receiver behavior

First, count interrupts with the normal driver still attached:

```bash
grep ite-cir /proc/interrupts    # press one remote button briefly, wait 1 s
grep ite-cir /proc/interrupts
```

About 100 or more new counts per press means the receiver streams until idled, as the source suggests. Only one or two means it does not, and review item 5 needs correcting.

Then run the probe. It detaches `ite-cir`, reactivates the device, polls it, and reattaches the driver on exit:

```bash
sudo verification/tools/cir_probe.sh 10 2>&1 | tee verification/results/02-cir.txt
```

Press a remote button ten times, slowly. Keep other IR sources away.

| Line | Expected | If not |
|---|---|---|
| threshold bits | `accepted: 1 byte` | The low-latency module design fails. Stop the CIR route. |
| µs per byte | about 69.4 | The sample clock is not 115.2 kHz. Recompute every CIR figure. |
| first sample is already a mark | 10 of 10 | Sampling free-runs. Keep the bit search, using LSB first and mark = 0. |
| kept streaming spaces | 10 of 10 | The handler may not need to idle the receiver. |
| went quiet after idle_rx | 10 of 10 | Interrupt storm risk. Do not build the module yet. |

Finish by confirming the script printed `ite-cir is bound again`. If it printed a warning, a reboot restores it.

This stage cannot measure edge jitter. Only a real pulse can.

## Stage 3: headset jack microphone

Tests whether the jack's microphone contact reaches the codec. Use a four-contact phone headset, not a PPS signal.

Save the current state:

```bash
cat /sys/class/sound/hwC0D0/modelname > verification/results/03-modelname-before.txt
cp /proc/asound/card0/codec#0 verification/results/03-codec-before.txt
arecord -l > verification/results/03-arecord-before.txt
```

Apply the Skull Canyon fix at runtime. It lasts until reboot, and nothing may be using the audio device:

```bash
echo dell-headset-multi | sudo tee /sys/class/sound/hwC0D0/modelname
echo 1 | sudo tee /sys/class/sound/hwC0D0/reconfig
```

Plug in the headset, then:

1. Run `arecord -l` and `amixer -c 0 contents`. Look for a new "Headset Mic" input source and select it.
2. Record 5 s of silence, then 5 s of tapping the headset microphone, at 48 kHz.
3. Compare levels. To rule out the lid microphones, repeat with the headset unplugged.

| Result | Meaning |
|---|---|
| Tapping is clear only when plugged in | **Pass.** The contact is wired. Prefer this over the DMIC header. |
| No signal | Try the "Headphone Mic" source (pin `0x1a`). Then try pins `0x18` and `0x1b` one at a time with `user_pin_configs`. |
| Nothing on any pin | **Fail.** Not wired, or not reachable. Fall back to the DMIC header. |

After a pass, rerun stage 1 on the headset input, using `-D hw:0,N` if it has its own device number.

**Undo:** reboot. **Do not** connect a GNSS pulse to the jack yet. It needs a capacitor and an attenuator, designed after measuring the bias voltage.

## Stage 4: improve the existing LAN path

This is free, and it sets the bar any PPS build has to beat. Use the Stratum 1 server's address from stage 0:

```bash
sudo chronyc minpoll <address> 0
sudo chronyc maxpoll <address> 2
```

Wait 30 minutes, then save `chronyc -n sourcestats`, `tracking` and `ntpdata <address>`. Compare the standard deviation and RMS offset with stage 0.

- Only do this to Don's own server. Never poll public servers this fast.
- **Undo:** `sudo systemctl restart chrony`.
- If the deviation stays above about 20 µs, check the server's side: which Raspberry Pi model it is, whether it has its own PPS, and whether its Ethernet supports hardware timestamps. The Pi may be the limit, not the NUC.
- With hardware timestamps at both ends, propose adding `xleave` to the `server` line. That edits `/etc`, so ask first.

## Stage 5: choose

Write `verification/REPORT.md` with one row per stage: result, key number, and which review items it confirmed or overturned. Then recommend one route:

| Findings | Build next |
|---|---|
| Stage 4 already meets Don's accuracy target | Nothing. Stop here. |
| Stage 1 and stage 3 pass | Headset jack |
| Stage 1 passes, stage 3 fails | DMIC header. Measure the `DMIC_CLK` voltage before ordering logic parts. |
| Stage 1 fails | I210-T1 over Thunderbolt |
| Stage 1 fails, Thunderbolt costs too much, all stage 2 lines as expected | CIR Option B, as a jitter experiment only |

Ask Don for two inputs first: the accuracy he needs, and whether opening the case is acceptable.

### Measuring whatever gets built

Add it to chrony as `noselect` for at least a day and judge **jitter** from `refclocks.log`. Do not calibrate its fixed **offset** against the LAN server alone, which is only good to tens of µs. Better options are a second independent PPS input fed from the same receiver, or a borrowed I210.
