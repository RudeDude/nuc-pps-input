# Digital microphone (DMIC) PPS input

Design for wiring a GNSS 1PPS signal—specifically targeting the **SparkFun GPS Breakout - NEO-M9N, SMA (Qwiic)** ([GPS-17285](https://www.sparkfun.com/sparkfun-gps-breakout-neo-m9n-sma-qwiic.html), u-blox NEO-M9N: 30 ns RMS / 60 ns 99% `TIMEPULSE`, native 3.3 V CMOS `PPS` header pin, USB-C CDC-ACM `1546:01a9`)—into the NUC7i7BNH's internal 4-pin digital microphone array header (`pcm0c`, Realtek ALC283 on Intel Sunrise Point-LP HD Audio `00:1f.3`) and timestamping it in userspace for `chrony`.

Statements follow the repository's provenance convention:

- **Measured here.** Verified on this NUC7i7BNH (`Linux 6.8.0-151-generic`) from `/proc/asound`, `/dev/snd`, and the kernel journal.
- **Published.** Intel TPS J59951-008 (Table 14, Table 18), PDM microphone / Realtek HDA architecture, and Linux 6.8 ALSA/HDA (`sound/pci/hda/hda_controller.c`).
- **Not tried here.** The interface circuit has not been built.

**Status, 2026-12-26: backup route.** The [headset jack](../jack-ppsd/README.md) works and needs no opened case, so this was not built. The timestamps this design depends on were tested on this converter and passed (stage 1 of the [report](../verification/REPORT.md)).

## Why the DMIC header is a strong PPS candidate

1. **No motherboard soldering:** The board exposes a dedicated 4-pin 1.25 mm connector on the bottom side (TPS Table 14 item B). Unplugging the stock front-lid microphone array cable frees the header cleanly.
2. **Already active in ALSA:** On this machine, `/dev/snd/pcmC0D0c` (`hw:0,0`, "ALC283 Analog") is the only capture PCM, connected by default to pin widget `0x12` (`[Fixed] Mic at Int N/A`, `Conn = Digital`) via Audio Input node `0x11` at up to **192 kHz, 24-bit** (5.208 µs per sample). No codec quirk, firmware patch, or custom kernel module is required.
3. **Hardware ART clock correlation:** Unlike an external USB sound card with its own free-running crystal, the ALC283 codec is a clock slave to the Sunrise Point-LP PCH HDA link (`BCLK`, derived from the PCH 24 MHz crystal). Mainline Linux `snd_hda_intel` (`azx_get_crosststamp()` in `sound/pci/hda/hda_controller.c`) implements Skylake/Kaby Lake hardware cross-timestamping of the HDA wallclock (`WALCLK` / `WALFCC` / `GTSCC`) against the CPU **Always Running Timer (`ART`)**, exposed to userspace via ALSA **`SND_PCM_AUDIO_TSTAMP_TYPE_LINK_SYNCHRONIZED`**.
4. **No audio power-save glitches:** The boot journal confirms `snd_hda_intel 0000:00:1f.3: device 8086:2068 is on the power_save denylist, forcing power_save to 0`, so the HDA controller stays awake continuously.
5. **Fixed delay vs. jitter:** The ALC283's PDM-to-PCM decimation filter and HDA link introduce a constant pipeline group delay (typically a few hundred µs to ~1 ms at 192 kHz) that is calibrated out once via `chrony`'s `offset` parameter. Second-to-second **jitter** has not been measured here. The jack uses the same timestamps and sample rate and gave 3–5 ns on the bench. The fixed delay must be measured against an independent reference, not the LAN server.

---

## Connector and wiring

**Published (Intel TPS J59951-008, Table 14 item B and Table 18).** Bottom side of the NUC7i7BNB board, 4-circuit 1.25 mm pitch Aces `50273-0047C-002` header (same 4-pin 1.25 mm housing family as the internal CEC and HDD LED ring headers):

| Pin | Signal | Direction (from NUC) | Notes |
|---|---|---|---|
| 1 | `GND` | Ground | Reference return |
| 2 | `+3V3_DMIC` | Power out (+3.3 V DC) | Supplies the mic array (or the tiny logic circuit below) |
| 3 | `DMIC_CLK` | Clock out | PDM bit clock driven by ALC283 when `pcm0c` is open |
| 4 | `DMIC_DAT` | Data in | 1-bit PDM stream sampled by ALC283 on `DMIC_CLK` edges |

### Pre-wiring bench checks (required before connecting hardware)
1. **Verify Pin 1 and power rail:** With the stock DMIC cable unplugged, confirm `GND` (Pin 1) and `+3.3 V` (Pin 2) with a multimeter so a 1.25 mm pigtail is not plugged in reversed.
2. **Verify `DMIC_CLK` voltage and frequency:** Open `pcm0c` at 192 kHz (`arecord -D hw:0,0 -f S32_LE -r 192000 -c 2 /dev/null` as root or an `audio`-group user) and probe Pin 3 (`DMIC_CLK`) with an oscilloscope:
   - Confirm whether `DMIC_CLK` swings to **3.3 V** or **1.8 V** (some Intel boards run the codec digital I/O rail at 1.8 V even when `+3V3_DMIC` is 3.3 V). Match the interface logic family's VCC / thresholds to the measured `DMIC_CLK` voltage.
   - Note the measured `DMIC_CLK` frequency (typically ~1.536–3.072 MHz, or higher at 192 kHz).
3. **Check mixer gain:** On 2026-12-03, `codec#0` showed Pin `0x12` `Mic Boost` at `[0x03 0x03]` (max) and Node `0x11` `Capture Volume` at `[0x3f 0x3f]` (max). Before testing with a full-scale digital step, lower `Mic Boost` to 0 and set `Capture Volume` moderately via `amixer -c 0` so the codec does not clip the rising edge before sub-sample interpolation.

---

## Hardware needed

### How PDM decodes a step
A digital microphone interface carries **Pulse-Density Modulation (PDM)**: a 1-bit stream sampled on every rising (Left) and falling (Right) edge of `DMIC_CLK`. The ALC283's internal CIC/FIR decimation filter averages this 1-bit density down to 192 kHz PCM and typically applies a DC-blocking high-pass filter (HPF):

- An alternating `0, 1, 0, 1, ...` bitstream at `DMIC_CLK / 2` has **exact 50% density (0.000 DC)** and puts all its switching energy at the PDM Nyquist frequency—far above the 96 kHz audio band, where the decimator attenuates it by >80 dB to dead-silent `0` PCM.
- Switching instantaneously to continuous `1, 1, 1, 1, ...` produces a clean **0.0 → +1.0 full-scale step** on both channels, yielding a sharp, repeatable impulse/step response in the 192 kHz PCM stream.

### Option A: Clocked 2-IC zero-DC PDM injector (Recommended, ~$2–$5)

Uses `DMIC_CLK` directly to generate a guaranteed zero-DC `0101...` idle bitstream (avoiding any risk of a codec stuck-line or DC-fault detector muting an all-zeros input), and snaps `DMIC_DAT` asynchronously HIGH within ~5 ns of the GNSS 1PPS rising edge.

#### Bill of materials
- **Mating plug:** 4-pin 1.25 mm pitch cable assembly (Aces 1.25 mm / Molex PicoBlade-compatible; verify keying/pin-1 order).
- **U1 (÷2 toggle flip-flop):** `74LVC1G74` (SMD) or `74HC74` (DIP, easy to hand-solder on perfboard; runs at 3.3 V).
- **U2 (2-input OR gate):** `74LVC1G32` (5.5 V-tolerant inputs even at 3.3 V VCC) or `74HC32` (DIP; add a voltage divider if GNSS PPS is 5 V).
  - *Single-IC variant:* Omit U2 and pull U1's active-low `PRE#` pin LOW via a `2N7002` N-MOSFET + 10 kΩ pull-up when active-high 1PPS asserts.
- **Passives:** 1× 0.1 µF ceramic decoupling capacitor (across VCC/GND), 1× 220 Ω series resistor on `DMIC_DAT`, 1× 10 kΩ pull-down on the 1PPS input. (No 5 V voltage divider is needed with the SparkFun NEO-M9N, whose `PPS` header pin is native 3.3 V CMOS.)

#### Circuit diagram (SparkFun NEO-M9N 3.3 V `PPS` → 3.3 V DMIC logic)

```text
NUC DMIC Header (Table 18)                         Interface Board (~$2-$5)
--------------------------                         ------------------------
Pin 2 (+3V3_DMIC) ----+----------------------------+-----> U1 VCC, U2 VCC, U1 PRE#, U1 CLR#
                      |                            |
                     [0.1uF]                       |
                      |                            |
Pin 1 (GND) ----------+----+-----------------------+-----> U1 GND, U2 GND, SparkFun GND
                           |
Pin 3 (DMIC_CLK) ----------|-------> U1 CLK        (U1 D tied to U1 Q_bar: divides CLK by 2)
                           |         U1 Q --------> U2 A
                           |
SparkFun NEO-M9N PPS ------+--[10k to GND]--------> U2 B
(3.3V CMOS header pin*)                             U2 Y --[220R]---> Pin 4 (DMIC_DAT)

* SparkFun GPS-17285 PPS is native 3.3 V CMOS (default active-high, 100 ms pulse;
  configurable via UBX-CFG-VALSET CFG-TP-LEN_LOCK_TP1 / CFG-TP-POL_TP1). Its USB-C
  cable plugs into the NUC for power + gpsd NMEA/UBX. If DMIC_CLK measures 1.8 V on
  the scope, power U1/U2 at 1.8 V using 5V/3.3V-tolerant 74LVC/74AUP gates.
```

#### Timing behavior
- **`PPS = 0` (idle, ~900 ms):** `U1` toggles on every rising `DMIC_CLK` edge. Because `CLK→Q` propagation (~4–8 ns) keeps `Q` stable across both the preceding rising-edge sample and the following falling-edge sample, both Left and Right PDM channels see `1, 0, 1, 0, ...` → dead-quiet `0` PCM.
- **`PPS = 1` (pulse, e.g. 10–100 ms):** `U2` forces `DMIC_DAT = 1` asynchronously within ~5 ns. The PDM sampler sees continuous `1`s on the very next clock edge (sampling uncertainty ≤±½ `DMIC_CLK` period, ~±160–325 ns), producing a crisp full-scale step in `pcm0c`.
- **Current draw:** <2 mA total from `+3V3_DMIC`.

### Option B: Minimal 1-resistor direct test (~$0.10)

For an initial bench check before building Option A:
- Wire 3.3 V GNSS 1PPS directly to Pin 4 (`DMIC_DAT`) through a **1 kΩ–4.7 kΩ series resistor**, connect GNSS `GND` to Pin 1 (`GND`), and leave Pins 2 and 3 unconnected.
- During idle (`PPS = 0`), continuous `0`s represent `-1.0` DC, which the ALC283's DC-blocking HPF should settle toward `0` PCM; on the rising edge (`PPS = 1`), the stream jumps to `+1.0` DC.
- **Caveat:** Some PDM decimators mute, clamp, or introduce extra transient distortion on sustained all-zeros/all-ones streams. If Option B shows clean, repeatable pulses on `arecord`, it can be used directly; otherwise use Option A.

---

## Software

Use the daemon written for the headset jack, [jack-ppsd](../jack-ppsd/README.md). It replaces the `dmic-ppsd` design that used to be described here. To try it on this header, select the internal microphone, set the levels, and leave the jack setup out:

```bash
amixer -c 0 cset name='Capture Source' 'Internal Mic'
sudo jack-ppsd/jack-ppsd -n -v -t 120
```

This has not been tested with a DMIC signal.

The original design had four errors, all corrected in `jack-ppsd`:

| Original | Correction |
|---|---|
| Sent chrony `round(T_edge) - T_edge` with `pulse = 1` | Send `T_edge - floor(T_edge)`. chrony negates it, so the original steered the wrong way |
| Counted samples with `avail` or `delay` | These are not latched with the timestamp and vary by hundreds of µs. Use `T_edge = T_sys + (N_edge/fs - T_aud') + constant` |
| Used `T_aud` as reported | The driver mis-scales it above 48 kHz. See finding 1 of the [report](../verification/REPORT.md) for `T_aud'` |
| Interpolated at half height | Matching the whole edge gave 5 ns instead of 35 ns |

Only `actual_type == LINK_SYNCHRONIZED` shows that a timestamp came from hardware. `report.valid` is set for any explicit request. chrony's `lock` option is not needed.

---

## Open items

1. **Measure `DMIC_CLK` voltage (3.3 V or 1.8 V) and frequency** before choosing the logic family.
2. **Measure the fixed delay** with a second PPS input fed by the same receiver. The LAN server cannot provide it: its round trip is about 430 µs, so an error up to about 215 µs would not show.
3. **Set `Mic Boost` to 0** and a capture volume that does not clip, and check that both survive a reboot.
