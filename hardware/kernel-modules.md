# Custom kernel modules for candidate PPS solutions

Overview of which PPS/timing pathways on this NUC7i7BNH work with existing mainline drivers and which require custom or modified out-of-tree kernel modules, along with the intent, hardware interface, kernel API requirements, and host build prerequisites for each.

## Host build and loading environment

Verified directly on this machine on 2026-12-03 (`Linux 6.8.0-151-generic`, Ubuntu):

- **Kernel PPS core:** `CONFIG_PPS=y` (built in; `<linux/pps_kernel.h>` symbols such as `pps_register_source`, `pps_get_ts`, `pps_sub_ts`, `pps_event`, and `pps_unregister_source` are exported directly by `vmlinux`).
- **Toolchain and headers:** `/usr/bin/gcc`, `/usr/bin/make`, and `/usr/src/linux-headers-6.8.0-151-generic` are already installed.
- **DKMS:** Installed and actively managing out-of-tree modules on this host (`ax_usb_nic/4.1.0` installed for `6.8.0-149-generic` and `6.8.0-151-generic`). Any custom PPS module should be packaged with DKMS so it rebuilds automatically across Ubuntu kernel updates.
- **Module signing / Secure Boot:** `mokutil --sb-state` reports `SecureBoot disabled` (`Platform is in Setup Mode`) and `CONFIG_MODULE_SIG_FORCE` is not set. Unsigned out-of-tree modules load without MOK key enrollment (they will set the kernel's out-of-tree/unsigned taint flags).

## Pathways that do NOT need a custom kernel module

| Pathway | Stock / Installed Drivers | Userspace Stack | Notes |
|---|---|---|---|
| **Thunderbolt 3 PCIe enclosure + Intel I210-T1 / I225-T1 / I226-T1 / E810** | `thunderbolt`, `igb`, `igc`, `ice` (all installed on disk) | `boltd`/`boltctl` (for `security: user`), `linuxptp` (`ts2phc`, `phc2sys`), `chrony` | Recommended zero-mod hardware PPS route; see [thunderbolt-ptp-pps.md](thunderbolt-ptp-pps.md). |
| **LAN PTP or hardware-timestamped NTP over `eno1`** | `e1000e` (`CONFIG_E1000E_HWTS=y`, loaded) | `ptp4l`, `phc2sys`, `chrony` (`hwtimestamp *` already active) | Uses existing `ptp0` + ART cross-timestamping; no NUC hardware changes. |
| **USB 2.0 High-Speed serial adapter with DCD (e.g., FT232H)** | `ftdi_sio` (or `cdc_acm`), `pps_ldisc` (loaded) | `ldattach PPS`, `gpsd`, `chrony` | Mainline drivers; limited to ~125 µs USB 2.0 High-Speed microframe jitter (not sub-10 µs). |
| **DS3231 RTC over HDMI DDC (if LSPCON forwards `0x68`)** | `rtc-ds1307` (`CONFIG_RTC_DRV_DS1307=m`, installed) | Sysfs `new_device`, `hwclock` / `chrony` | Provides a ±2 ppm `/dev/rtcN`, not a PPS edge; LSPCON forwarding untested ([hdmi-dp-i2c.md](hdmi-dp-i2c.md)). |

---

## Custom kernel modules that would be needed

### 1. `pps-ite-cir` — Baseband PPS capture on `ITE8708` CIR (IRQ 11)

**Viability:** Highest-value custom module ($1–$5 external hardware; expected ~5–15 µs jitter with direct baseband wiring or ~15–40 µs with a non-invasive shrouded 38 kHz optical emitter). Full wiring diagrams, parts lists, and phased bring-up plan are in [cir-pps.md](cir-pps.md).

#### Intent
Replace the stock `ite-cir` remote-control driver on PNP device `ITE8708` (`00:01`, I/O `0x3e0–0x3e7`, IRQ 11) with a dedicated Linux PPS client driver that exposes `/dev/ppsN` directly to `chrony` (`refclock PPS /dev/pps0`) without the stock driver's 17-byte (~1.18 ms) RX FIFO buffering or userspace `/dev/lirc0` scheduling delay.

#### Hardware prerequisites
- Physically disconnect or isolate the onboard 3-pin filtered IR receiver on the bottom front edge of the board (eliminating ambient false IR triggers and preventing bus contention).
- Verify pinout, rail voltage (expected 3.3 V), and idle logic polarity (expected idle-high, active-low) with a multimeter/oscilloscope before wiring.
- Condition the GNSS 1PPS output to match the `ITE8708` CIR input voltage and polarity (series current-limiting resistor + level shifter/inverter as needed).

#### Kernel module requirements
1. **Driver binding and exclusion:**
   - Blacklist `ite_cir` in `/etc/modprobe.d/` (or unbind `00:01` via sysfs) so the custom module owns PNP device `"ITE8708"` (`pnp_driver` with `pnp_device_id` `"ITE8708"`).
   - Claim the PNP I/O region (`0x3e0–0x3e7`) with `request_region()` and IRQ 11 with `request_irq()`.
2. **Hardware register setup (IT8512/IT8708 register map from mainline `drivers/media/rc/ite-cir.h`):**
   - Put the CIR receiver in baseband (demodulated input) mode matching the board's existing `ITE8708` configuration.
   - Set the **RX FIFO trigger level (`RXFTL`) to 1 byte** (instead of stock `ite-cir`'s 17 bytes) so IRQ 11 fires as soon as the first 8-sample byte completes.
   - Configure the CIR baud-rate divisor (`sample_period`, module parameter defaulting to `8680` ns = 115.2 kHz, optionally tunable to a smaller divisor if the EC CIR clock supports faster sampling reliably).
   - Enable only the RX FIFO threshold (and overrun-clear) interrupt; disable TX and idle-timeout interrupts if unneeded.
3. **Top-half ISR and bit-position timestamp compensation:**
   - Register a non-threaded hard-IRQ top-half handler (`IRQF_NO_THREAD` or fast top-half `irqreturn_t`).
   - First action in the ISR: capture monotonic/realtime kernel time with `pps_get_ts(&ts)`.
   - Read the first byte from the RX FIFO (and clear/drain any additional bytes to prevent FIFO overrun).
   - Locate the first active bit `k` (0–7) where the pulse started inside that 8-bit sample byte, and subtract `(8 - k) * sample_period` nanoseconds from `ts` via `pps_sub_ts()` so the timestamp reflects the actual edge time rather than the end of the 8-sample byte.
   - Apply a holdoff/blanking window (e.g., ignore subsequent FIFO bytes for `pulse_width_ms`, typically 50–300 ms, using `ktime_get_ns()` or jiffies) so a 100 ms PPS pulse generates exactly **one** `PPS_CAPTUREASSERT` event per second while continuing to drain the FIFO cleanly.
   - Emit the event with `pps_event(pps_dev, &ts, PPS_CAPTUREASSERT, NULL)`.
4. **Linux PPS registration:**
   - Register via `pps_register_source(&info, PPS_CAPTUREASSERT | PPS_OFFSETASSERT)` with `mode = PPS_CAPTUREASSERT | PPS_OFFSETASSERT | PPS_CANWAIT | PPS_TSFMT_TSPEC`.
   - Clean up IRQ, I/O region, and `pps_unregister_source()` on `remove()` / module unload.
5. **Recommended host tuning (runtime, outside the module):**
   - Pin IRQ 11 affinity (`/proc/irq/11/smp_affinity_list`) to a single CPU core.
   - Optionally cap deep C-states (`intel_idle.max_cstate=1`) to minimize x86 wake latency jitter.
   - Packaging via DKMS (`/usr/src/pps-ite-cir-*/dkms.conf`).

#### Alternative: Minimal patch to `ite-cir`
Instead of a standalone driver, mainline `drivers/media/rc/ite-cir.c` can be forked/patched via DKMS to add a `pps_mode=1` module parameter that sets `RXFTL = 1` and invokes `pps_get_ts()` + bit-offset subtraction + `pps_event()` inside `ite_cir_isr()`. This reuses all existing `IT8708` register initialization tables in `ite-cir.c`/`ite-cir.h` and minimizes hardware bring-up risk.

---

### 2. `snd-hda-alc283-pps` — Realtek ALC283 Audio Capture or Codec GPIO Hook (IRQ 141)

**Viability:** Low / experimental. Only relevant if attempting to inject a PPS edge into the front 3.5 mm jack (if its mic sleeve is physically wired) or an internal ALC283 GPIO pad.

#### Intent
Two distinct sub-options exist on `00:1f.3` (ALC283 `codec#0`, IRQ 141):
1. **Codec GPIO unsolicited-event PPS (`IO[0..2]`):** Enable one of the ALC283's three disabled codec GPIOs (`IO[0]`–`IO[2]`) with unsolicited response enabled (`unsol=1`), intercept the HDA unsolicited event inside `snd_hda_codec_realtek`, and call `pps_event()`.
2. **Analog capture PCM enablement (no full custom module strictly required):** Unmute and expose ALC283 input converters `0x08`/`0x09` and analog pin widgets (if the front 3.5 mm jack's microphone ring is physically routed to one of pins `0x18`–`0x1b`). That pin-retasking can normally be done with an `snd-hda-intel` early firmware `patch=` file (`hda-verb` / `hdajackretask`) rather than a custom kernel module, paired with a userspace ALSA capture daemon feeding `chrony`'s `SOCK` refclock. A custom kernel module is only needed if doing in-kernel DMA buffer edge scanning or HDA unsolicited-event PPS.

#### Requirements and limitations
- **HDA codec GPIO hook:** Requires patching/replacing `snd_hda_codec_realtek` (via DKMS) to enable `AC_VERB_SET_GPIO_MASK` / `AC_VERB_SET_GPIO_DIRECTION` / `AC_VERB_SET_GPIO_UNSOLICITED_RSP_MASK`, registering a `pps_device` via `pps_register_source()`, and calling `pps_get_ts()` + `pps_event()` from the HDA unsolicited-event handler (`snd_hda_jack_unsol_event` path).
- **Hardware blockers:** None of `IO[0..2]` is routed to a documented header (no J31145-310 schematic), and the front 3.5 mm jack's physical wiring to analog input pins is unverified.
- **Timing limitations:** Unsolicited HDA responses ride the HDA serial link on shared IRQ 141 with variable bus framing latency; audio capture PCMs run on the HDA codec clock (not ART) at max 192 kHz (5.208 µs/sample) and deliver interrupts once per DMA period.

---

### 3. `pps-pch-gpio` + ACPI Override — Sunrise Point-LP PCH GPIO (`INT344B`)

**Viability:** Blocked without board-level reverse engineering; **a kernel module alone is insufficient.**

#### Intent
Bind mainline `pinctrl-sunrisepoint` (`CONFIG_PINCTRL_SUNRISEPOINT=m`, already installed) and mainline `pps-gpio` (`CONFIG_PPS_CLIENT_GPIO=m`, already installed) to a Sunrise Point-LP PCH GPIO pad.

#### Why a custom module alone cannot solve this
1. **Firmware disables the controller:** ACPI device `\_SB_.PCI0.GPI0` (`INT344B`) has `_STA = 0`. Simply loading `pinctrl-sunrisepoint` does nothing until ACPI exposes the device.
2. **ACPI SSDT override (or P2SB direct-mapping module) required:** Enabling `INT344B` requires either an initramfs ACPI table override (`CONFIG_ACPI_TABLE_UPGRADE`) setting `_STA` to `0x0F` and defining a `pps-gpio` ACPI child node, **or** a custom out-of-tree platform module that unhides/maps the Sunrise Point-LP P2SB GPIO community MMIO directly (risky without a schematic, because misconfiguring live PCH pads can hang the board or disrupt power/PCIe rails).
3. **No documented physical pin:** The TPS documents no GPIO header and no test-point map for J31145-310, so there is no known safe PCH GPIO pad to wire a pulse into.

---

### 4. Pathways where a custom kernel module is NOT worthwhile

Documented here to rule them out explicitly:

- **`i915` vblank / HDMI HPD / CEC PPS hook (`00:02.0`, IRQ 140):**
  - *Why not:* Display vblank is driven by the GPU's own free-running PLL (no external time source). HDMI Hot-Plug Detect (pin 19) traverses the onboard MegaChips MCDP2800 LSPCON (which filters/debounces HPD for display presence) and triggers DRM hotplug handling. HDMI CEC (pin 13) is a ~2.4 ms/bit control bus. Patching `i915` (a large core graphics driver) to emit `pps_event()` from any of these would have high maintenance cost and poor or non-external timing.
- **HDMI DDC / I2C polling PPS module (`i2c-4` / `i2c-2`):**
  - *Why not:* A 100 kHz I2C transfer (bridged via DP I2C-over-AUX through the MCDP2800 LSPCON) has no edge-triggered interrupt line for a DS3231's `INT#/SQW` pin. A kernel polling loop over I2C cannot recover microsecond-class edge timestamps, and mainline `rtc-ds1307` already handles standard RTC reads.
- **SMBus (`i2c-0`, `00:1f.4`, IRQ 16):**
  - *Why not:* Wired only to the populated DDR4 SO-DIMM SPD sockets with `SPD Write Disable` set and no `SMBALERT` header; IRQ 16 signals SMBus transaction completion, not an external PPS edge.

---

## Summary decision matrix

| Candidate Solution | Custom Kernel Module Needed? | Module / Scope | Key Prerequisites |
|---|---|---|---|
| **Thunderbolt 3 + Intel I210-T1** | **No** | Uses stock `thunderbolt` + `igb` | TB3 PCIe enclosure, I210-T1, `boltctl` auth (`security: user`), 3.3 V GNSS PPS |
| **LAN PTP over `eno1`** | **No** | Uses stock `e1000e` (`ptp0`) | PTP-capable grandmaster on LAN (e.g., Pi 5 / CM4 / PTP NIC) |
| **USB 2.0 HS serial DCD** | **No** | Uses stock `ftdi_sio` + `pps_ldisc` | High-Speed (480 Mbps) USB-UART with DCD pin wired to GNSS PPS |
| **Disconnected IR sensor → `ITE8708` CIR (IRQ 11)** | **Yes** | **`pps-ite-cir`** (standalone PNP PPS driver or patched `ite-cir` via DKMS, ~150–250 LOC) | SMD rework to disconnect IR module, verify 3.3 V polarity, `RXFTL = 1` + bit-position compensation |
| **ALC283 codec GPIO / analog jack** | **Yes** (for GPIO unsol PPS) or **Firmware patch** (for ALSA PCM) | Patched `snd_hda_codec_realtek` (DKMS) or `snd-hda-intel` `patch=` | Undocumented board wiring; codec clock / HDA link jitter |
| **PCH GPIO (`INT344B`)** | **ACPI override + stock `pps-gpio`** (or unsafe P2SB module) | Initramfs ACPI SSDT override | No documented GPIO header or pad map on J31145-310 |
