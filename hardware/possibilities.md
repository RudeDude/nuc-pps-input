# Pathways that are not on this board

This document covers external routes that could add a wired PPS input to this NUC7i7BNH, as well as onboard events that software could timestamp and feed into the Linux PPS subsystem. Statements are labeled by provenance:

- **Measured here.** Verified directly on this machine (2026-12-03, with earlier dates from the same boot noted where relevant). Raw readings live in [machine.md](machine.md), [interfaces.md](interfaces.md), and [timekeeping.md](timekeeping.md).
- **Published.** Datasheet, technical product specification, or kernel source.
- **Not tried here.** Product, wiring, or software path not physically tested on this host.

## Thunderbolt 3 PCIe, measured on this host

The rear USB Type-C port is Thunderbolt 3 (40 Gb/s, PCIe Gen3 x4, USB 3.1 Gen 2, DisplayPort 1.2 per the Intel NUC7i7BNH product brief and board TPS).

**Measured 2026-12-03.** Root port `00:1c.0` (`8086:9d10`, max `8.0 GT/s x4`) sits idle at `2.5 GT/s x4` with no child devices when nothing is plugged into the Type-C port, because firmware power-gates the Alpine Ridge JHL6340 completely off when idle. Invoking `boltctl list` triggered `boltd` (`bolt` 0.9.7-1) to assert `force_power` via `intel-wmi-thunderbolt`, waking the full JHL6340 topology and loading the `thunderbolt` kernel module:

- `01:00.0` (`8086:15da`): JHL6340 PCIe Switch Upstream Port (buses `02–39`)
- `02:00.0` (`8086:15da`) → `03:00.0` (`8086:15d9`): **JHL6340 Thunderbolt 3 NHI** (`thunderbolt` driver)
- `02:01.0` (`8086:15da`): **cable-facing PCIe tunnel** (buses `04–38`, 351 MiB MMIO + 544 MiB 64-bit prefetch; currently empty)
- `02:02.0` (`8086:15da`) → `39:00.0` (`8086:15db`): JHL6340 USB 3.1 xHCI (USB buses 3 and 4)
- `/sys/bus/thunderbolt/devices/domain0`: **`security: user`** (SL1 — User Authorization) and host router `0-0` (`NUC7i5BN`, Thunderbolt 3). Intel VT-d (`dmar0`/`dmar1`) is active.

Because `security: user` is enforced, any external Thunderbolt PCIe enclosure plugged into this port must be authorized with `boltctl authorize` or `boltctl enroll` (or BIOS security changed to SL0) before its PCIe endpoint appears. Legacy I/O window allocation fails (`[io size 0x2000]: can't assign`) inside `00:1c.0`'s 4 KiB I/O window, but MMIO windows on `02:01.0` assign cleanly; modern PCIe NICs are MMIO devices.

**PCIe PTM status (confirmed absent via `sudo lspci -vv`).** Although `CONFIG_PCIE_PTM=y` is enabled in this kernel, privileged `lspci -vv` shows that root port `00:1c.0` (`8086:9d10`, rev `f1`) exposes only `[100] AER`, `[140] ACS`, and `[220] Secondary PCI Express`—**no PTM extended capability**. None of the other Sunrise Point-LP root ports (`00:1c.5`, `00:1c.7`, `00:1d.0`) implements PTM either. Therefore, no add-in PCIe card on this NUC can use hardware PCIe PTM (`PTP_SYS_OFFSET_PRECISE`) to cross-timestamp its PHC to the CPU, regardless of whether it is attached via Thunderbolt 3 or an internal M.2 root port.

A USB-C dock or hub that speaks only USB enumerates on `39:00.0` as a USB device (as the second u-blox receiver `1546:01a9` did from 2026-11-24 to 2026-11-29). That does not provide a PCIe endpoint or a hardware PPS latch.

## Adding a PCIe card that latches PPS itself

**Published, and not tried here.** Discrete Intel Ethernet controllers (I210, I225, I226, E810) expose Software Defined Pins (SDPs) or dedicated SMA/U.FL timing connectors. The `igb`, `igc`, and `ice` kernel modules are installed and currently unused. An SDP/SMA input latches the card's own PTP Hardware Clock (PHC) when the external GNSS pulse arrives; Thunderbolt tunnel latency does not affect the card's edge latch. Reading the card's PHC and synchronizing it to the CPU TSC is a separate software PCIe transaction (`PTP_SYS_OFFSET_EXTENDED`), because this host's PCIe root ports lack PTM (`PTP_SYS_OFFSET_PRECISE` is unavailable to add-in cards).

This host's onboard I219-V cross-timestamp (`e1000e_phc_getcrosststamp`, [interfaces.md](interfaces.md)) applies only to the PCH MAC (`ptp0`), not to an add-in card. Full card, enclosure, and NVMe-bridge comparisons are in [thunderbolt-ptp-pps.md](thunderbolt-ptp-pps.md). Summary:

- **Intel I210-T1 (`igb`):** PCIe 2.1 x1, low-profile + full-height brackets, 1 W TDP, ships with a populated 2×3 0.1-inch header carrying 3.3 V SDP0 (pin 2), GND (pin 3), and SDP1 (pin 4) per Cochran/Clark/2026 checks (note: layout-copy boards may differ; verify pinout). No soldering required for a 3.3 V GNSS PPS input. Synchronizes PHC to host via software reads (`PTP_SYS_OFFSET_EXTENDED` / `phc2sys`).
- **Intel I225-T1 / I226-T1 (`igc`):** PCIe 3.1 x1, 2.5 GbE. Stock retail cards bring SDP signals only to unpopulated solder pads. Timebeat sells a modified I226-T1 with SDP headers and a U.FL breakout (sold out on 2026-11-30). Because this NUC's Sunrise Point-LP root ports lack PCIe PTM (confirmed via `sudo lspci -vv`), the I226's `PTP_SYS_OFFSET_PRECISE` advantage does **not** work on this machine—it falls back to `PTP_SYS_OFFSET_EXTENDED`, the same host-sync path as an I210-T1. Intel article 000091378 notes stock I225-T1 cannot drive 1PPS output, though community reports show 1PPS input working on SDP0 under `igc`.
- **Intel E810-XXVDA4T (`ice`):** Full-height PCIe x16 (host spec x8/x16) timing NIC with faceplate SMA 1PPS/10 MHz inputs/outputs; physically incompatible with low-profile enclosures like the Echo Express SEL and untested in a 4-lane Thunderbolt tunnel.
- **Thunderbolt PCIe enclosures:** Sonnet Echo Express SEL (low-profile, x4 electrical), OWC Mercury Helios 3S (full-height half-length, x4 electrical), Razer Core X (full-size eGPU chassis), or open JHL6340 boards (e.g., OwlTree ASIN B0FGJLL4L1, Antmicro open design). Thunderbolt NVMe enclosures tunnel PCIe to an M.2 M-key socket (unlike USB-bridge NVMe enclosures such as RTL9210/JMS583/ASM2362, which hide PCIe behind USB), but stocked M.2 I225/I226 NICs ship without an SDP header and enclosure firmware may restrict enumeration to NVMe devices. None of these has been attached to this NUC.

## Repurposing an occupied internal PCIe root port

**Measured and published.** Of the three occupied PCH PCIe root ports, two are **soldered directly to the motherboard** and non-removable: `00:1c.5` (`2.5 GT/s x1`, Intel Wireless-AC 8265 `3a:00.0`) and `00:1c.7` (`2.5 GT/s x1`, Realtek RTS5229 SD card reader `3b:00.0`). Only `00:1d.0` (`8.0 GT/s x4`) goes to a user-accessible slot—the M.2 2242/2280 M-key socket currently holding the boot NVMe SSD (`3c:00.0`).

**Not tried here.** Because the NUC7i7BNH has a 2.5-inch SATA bay (`00:17.0`, currently holding `/dev/sda`), migrating the OS to a 2.5-inch SATA SSD would free the M.2 M-key PCIe x4 slot directly on PCH root port `00:1d.0` (avoiding the Alpine Ridge Thunderbolt bridge). However, an Intel I210-T1 would still require an M.2-to-PCIe riser and physical routing outside the chassis (since stocked M.2 I225/I226 cards ship without SDP headers), and `sudo lspci -vv` confirms `00:1d.0` also lacks PCIe PTM. Not built or tested here.

## Onboard events software could timestamp

A meaningful PPS input requires an external edge whose arrival time can be recorded. Publishing a local free-running oscillator does not introduce an external time reference. Interrupt counts below are from the 2026-12-03 census (uptime 755,025 s ≈ 8.74 days; full table in [interfaces.md](interfaces.md)).

### I219-V hardware packet timestamp (`eno1` / `ptp0`)

**Measured.** `ptp0` hardware-timestamps RX and TX Ethernet frames and cross-timestamps `SYSTIM` to `ART` (`e1000e_phc_getcrosststamp`). `pps_available` is `0`. `chrony` already enables `hwtimestamp *` on `eno1` (disciplined by the local Stratum 1 Raspberry Pi `ntp.donrude.com` on the LAN; see [timekeeping.md](timekeeping.md)). `eno1` MSI IRQ 131 has 89,855,593 counts.

**Not tried here.** Rather than wiring a PPS pin into the NUC, an external GNSS-disciplined host (or PTP grandmaster) on the same LAN can send PTPv2 sync packets or 1 Hz Ethernet frames; `ptp0` hardware-timestamps arrival at the PHY/MAC and can discipline `chrony` via `ptp4l` + `phc2sys` or `hwtimestamp` NTP (which is already partially in use against the local Raspberry Pi, though over NTP rather than PTP). Network switch and cable delay sit between the remote pulse and `eno1`. The I219-V itself still has no external PPS pin.

### Infrared receiver (`ITE8708`, `/dev/lirc0`, IRQ 11)

**Measured.** PNP `00:01` (`ite-cir`, I/O `0x3e0–0x3e7`) owns IRQ 11 (513 counts over 8.74 days with no userspace client open, showing stray/ambient IR triggers). `sample_period` is `8680` ns (115.2 kHz sampling; 8.680 µs per bit); `[rc-6]` and `[lirc]` protocols are enabled.

**Published.**
- **CPU IRQ timing baseline:** A direct hardware edge IRQ timestamped in a Linux top-half interrupt handler (`pps_get_ts()` against invariant TSC—the mechanism used by `pps-gpio`, 16550A `pps-ldisc`, and `pps-parport`) typically achieves ~2–15 µs jitter on x86_64, and ~1–3 µs if the IRQ is pinned to a core with deep CPU C-states capped (`intel_idle.max_cstate=1`).
- **Front-panel sensor:** TPS section 2.2.4.8 describes a filtered consumer-IR receiver mounted on the bottom front edge of the board with no published pinout or header. A standard 3-pin filtered/demodulating IR receiver module (VCC, GND, active-low open-collector/pull-up OUT) strips the ~36–38 kHz optical carrier internally, outputting a plain digital baseband logic envelope into the `ITE8708` CIR input inside the `IT8987E-VG` embedded controller.
- **`ITE8708` RX FIFO behavior (not an instantaneous edge IRQ):** Unlike a GPIO or UART DCD pin, the `ITE8708` CIR block samples the input at `sample_period`, packs **8 samples per byte** (69.44 µs/byte at the default 8.680 µs rate) into a 32-byte RX FIFO, and raises IRQ 11 only when the FIFO hits its trigger threshold (`RXFTL`) or times out. Under the stock `ite-cir` driver (`drivers/media/rc/ite-cir.c`), `RXFTL` is 17 bytes (~1.18 ms buffering before IRQ 11 fires), and the driver feeds `rc-core`/`/dev/lirc0` without registering a Linux PPS device. Because the CIR block sits in the LPC-attached EC, IRQ 11 also traverses the 33 MHz LPC serialized IRQ (`SERIRQ`) bus (~1–3 µs hop) before reaching the PCH I/O APIC.

**Not tried here.**
- **Optical path (unmodified board):** Driving the existing optical sensor with an external 38 kHz modulated IR LED adds optical demodulator delay/jitter (unmeasured) on top of the stock driver's ~1.18 ms FIFO threshold, scheduling jitter, and ambient false triggers.
- **Disconnecting the IR sensor and wiring PPS directly into the CIR trace:** Because the trace leaving a demodulating IR receiver module is already baseband digital logic, disconnecting the optical part eliminates ambient false triggers and avoids needing a 38 kHz modulator—provided pinout, supply voltage (expected 3.3 V), and idle polarity (expected idle-high / active-low) are verified with a meter/oscilloscope first and protected with a series resistor and any needed level-shifter/inverter.
- **Custom PPS kernel module replacing `ite-cir`:** Reading `/dev/lirc0` in userspace under stock `ite-cir` leaves the ~1.18 ms FIFO delay and userspace scheduling jitter in place. Replacing `ite-cir` with a small custom kernel module on `0x3e0–0x3e7` / IRQ 11 that sets `RXFTL = 1` byte (and optionally shortens the sample clock via the CIR baud divisor), timestamps IRQ 11 immediately in the top-half ISR with `pps_get_ts()`, reads the first FIFO byte to inspect which bit `k` (0–7) transitioned, and subtracts `(8 - k) * sample_period` before calling `pps_event()` would remove the fixed FIFO lag. Expected jitter would be on the order of **~5–15 µs** (dominated by LPC `SERIRQ`, x86 IRQ latency, and ±`sample_period/2` quantization) for $0 in external hardware, at the cost of delicate SMD rework on an undocumented board and maintaining an out-of-tree kernel module. Detailed module design and host build requirements are in [kernel-modules.md](kernel-modules.md).

### Audio capture sample index (ALC283 — DMIC header and front jack)

**Measured.** The only exposed ALSA capture PCM (`pcm0c`, `/dev/snd/pcmC0D0c`, node `0x11`) hears the internal 4-pin digital microphone header (pin `0x12`, decimated PDM, max 192 kHz = 5.208 µs/sample). The front 3.5 mm jack (pin `0x21`) is programmed as a headphone output only and is absent from capture mixers `0x22`/`0x23`. Analog input pins `0x18`–`0x1b` and `0x1d` are all marked `[N/A]` (not physically connected) and muted (`0x80`), and input converters `0x08`/`0x09` have no ALSA PCMs. HDA IRQ 141 has 9,623 counts, and the boot log confirms `snd_hda_intel` forces `power_save = 0` for subsystem `8086:2068`.

**Published.** Because the ALC283 codec slaves to the Sunrise Point-LP PCH HDA link clock (`BCLK`, derived from the same 24 MHz PCH crystal as `ART`), mainline `snd_hda_intel` (`azx_get_crosststamp()` in `sound/pci/hda/hda_controller.c`) supports hardware cross-timestamping of the HDA wallclock (`WALCLK`) against CPU `ART`, exposed to userspace via ALSA `SND_PCM_AUDIO_TSTAMP_TYPE_LINK_SYNCHRONIZED`.

**Not tried here.**
- **Internal 4-pin DMIC header (promising low-cost option):** Unplugging the stock lid microphone cable from the bottom-side 1.25 mm 4-pin header (TPS Table 18: `GND`, `+3V3_DMIC`, `DMIC_CLK`, `DMIC_DAT`) and connecting a ~$2–$5 1–2 IC PDM injector (`74LVC1G74`/`74HC74` ÷2 on `DMIC_CLK` + `74LVC1G32`/`74HC32` OR with 1PPS) injects a clean full-scale step into the 192 kHz `pcm0c` stream with zero board soldering and no custom kernel module. Correlating sub-sample edge interpolation against ALSA's `LINK_SYNCHRONIZED` hardware timestamp and feeding `chrony`'s `SOCK` refclock can plausibly achieve **~2–5 µs** jitter once the fixed PDM decimation group delay is calibrated out. Full wiring, circuit, and software design are in [dmic-pps.md](dmic-pps.md).
- **Front 3.5 mm jack:** An external voltage on the headphone jack does not enter `pcm0c`; exposing the muted analog converters would require codec reconfiguration and verifying whether the jack's mic ring is physically wired to an ALC283 input pin.

### Display vertical blank (`i915`)

**Measured.** `card0-DP-1`, `card0-DP-2`, and `card0-HDMI-A-1` are all disconnected and disabled (`i915` MSI IRQ 140 has 5,084 counts).

**Published.** `i915` computes vblank timestamps from the pipe scanline counter and mode clock (e.g., 148.5 MHz pixel clock = 6.73 ns/pixel, 14.8 µs/scanline at 1080p60). That display PLL is free-running, not locked to ART or any external reference, and this iGPU has no genlock/sync input. Publishing vblank as PPS only republishes the GPU's own local crystal.

### Lines with no usable external edge

**Measured (2026-12-03 census).**

- **`rtc0` (IRQ 8, 0 counts):** Internal PCH CMOS clock (±13 min/yr), no external IRQ pin; `/dev/hpet` is root-only and also a local oscillator.
- **ACPI SCI (IRQ 9, 20 counts):** Embedded controller power/sleep events; front-panel power switch requires ≥50 ms hold with hardware debounce; reset switch resets the board.
- **SMBus (`i801_smbus`, IRQ 16, 114 counts):** Shared with DDR4 SPD EEPROM (`0x50` and page-select dummies `0x36`/`0x37`), SPD Write Disable set, no SMBus header on board, no `SMBALERT` client.
- **Card reader (`rtsx_pci`, IRQ 132, 7 counts):** Micro SD slot empty; card-detect is socket presence inside the RTS5229 PCIe controller.
- **Storage (`ahci` IRQ 133, 9,700 counts; `nvme0q0`–`q4` IRQs 134–138):** Live SATA HDD (`/data`) and boot NVMe SSD.
- **USB xHCI (`00:14.0`, IRQ 126, 89,080,689 counts):** Shared across all PCH USB ports. The attached u-blox 7 (`1546:01a7`) is USB 1.10 Full-Speed (12 Mbps) with `bInterval = 255` ms on its interrupt pipe and does not wire `TIMEPULSE` to USB. Even with an external USB-to-serial adapter wired to DCD, USB 1.1 full-speed is ~±1 ms and USB 2.0 High-Speed (480 Mbps) is on the order of 125 µs.
- **Unrequested PCI root-port IRQ numbers (`122`–`125`, `18`, `255`):** Have no `/proc/irq` entry; downstream endpoints use their own MSI/MSI-X vectors.

## Tapping the IR sensor, IRQ 8, or display I2C

**Measured and published.**

- **IR sensor:** Component on the bottom front edge of the board with no header or published pinout. Tapping the demodulator output trace into the CIR block is undocumented and untested (see the `ITE8708` FIFO/IRQ analysis above).
- **IRQ 8 (RTC):** Internal to the PCH; no connector pin exists.
- **Display I2C / DDC:** Unlike a native direct-wired HDMI port, the NUC7i7BNB drives its rear HDMI 2.0 jack through an onboard **MegaChips MCDP2800 LSPCON** on DDI B (`card0-DP-1` / `AUX B` / `i2c-4`), while `card0-HDMI-A-1` (`i2c-1`, `gmbus dpc`) shares DDI C with `card0-DP-2` (feeding Alpine Ridge for Type-C DisplayPort). In either case, I2C/AUX transfers are multi-byte bus transactions sharing `i915` IRQ 140, not hardware edge latches. Full analysis of HDMI DDC, LSPCON bridging, DP AUX, and attaching a DS3231 RTC (`0x68`) is in [hdmi-dp-i2c.md](hdmi-dp-i2c.md).
- **DDR4 SMBus (`i2c-0`):** Pins 253/254 on the populated SO-DIMM sockets; SPD Write Disable is set and the bus is not brought to any header.

## HDMI sync and single-ended pins

**Measured 2026-12-03.** All three DRM connectors (`card0-DP-1`, `card0-DP-2`, `card0-HDMI-A-1`) are disconnected and disabled. The `cec` module is loaded by `i915`/`drm_display_helper` (`CONFIG_CEC_CORE=m`, `CONFIG_DRM_DP_CEC=y`), but no `/dev/cec*` or `/sys/class/cec` node exists while no CEC-capable sink is connected.

**Published.** Both video outputs (rear HDMI 2.0 via LSPCON, rear Type-C DP 1.2) are outputs only with no sync/genlock input. Neither Type-A HDMI nor DisplayPort has a dedicated HSYNC/VSYNC pin (sync is embedded inside TMDS / DP main-link framing). The HDMI Type-A single-ended pins do not provide a hardware pulse latch:

- **CEC (pin 13, shared with internal CEC header pin 4):** Open-drain control bus at ~2.4 ms/bit.
- **Hot-plug detect (pin 19):** Sink presence signal handled by `i915` (and LSPCON) as display connect/disconnect, not a timestamp channel.
- **DDC (pins 15–16):** 100 kHz I2C bus behind the MCDP2800 LSPCON, not an edge latch.
- **+5 V (pin 18):** Source power output.

## Touching the I219-V PHY on the board

**Published and measured.** The I219-V 48-pin QFN (`Intel doc 612523`) has no SDP ball; the only user-reachable signals in the TPS are the four MDI pairs and two LEDs inside the RJ-45, and Intel recommends using the LED pins strictly for LEDs. No J31145-310 schematic, boardview, or LAN test-point list is published, and `ptp0` exposes zero external timestamp channels and zero programmable pins. No rework on the I219-V package was attempted.
