# GNSS time input for an Intel NUC7i7BNH

Can a small PC with no serial port, GPIO header or timing input take a pulse-per-second (PPS) signal from a GNSS receiver? This repository records the hardware of one Intel NUC7i7BNH, the ways in, and the one that now works.

## The front headset jack works as a PPS input

It takes two resistors, a 3.5 mm plug and a small program, [jack-ppsd](jack-ppsd/README.md). The case stays closed, and no custom kernel module is needed.

```text
PPS 3.3 V ── 5.1 kΩ ──┬────── tip      ┐ front
                      1 kΩ             │ headset
GND ──────────────────┴────── sleeve   ┘ jack
```

The audio chip samples the pulse at 192 kHz. The audio controller latches its own clock and the CPU's clock together in hardware, so the time of each sample does not depend on software delays. Comparing the whole edge with an average pulse then finds the time to a small fraction of a sample.

| Measured on 2026-12-26 | Result |
|---|---|
| Pulse-to-pulse jitter, real pulses from a u-blox NEO-M9N | **19.5 ns RMS**, including the receiver's own jitter |
| The jack alone, with a test signal from another computer | 3 to 5 ns RMS |
| Delay change when the audio device is reopened | too small to measure (under 15 ns) |
| Pulses missed in the first 38 minutes under chrony | 0 of 2,291 |

**Not proven yet**

- **The fixed delay is unknown.** Pulses read about 156 µs late, but that includes the NUC clock's own error over the LAN. Until the delay is measured, this input is steady but not known to be accurate.
- Stability over days, temperature, reboots and replugging. A one-day trial started on 2026-12-26, with chrony measuring the pulse but not following it.
- Serving PTP from the NUC, which is the goal. The files are [ready but not installed](ptp/README.md).
- Any other machine or audio chip.

The method, every measurement and the caveats are in the [verification report](verification/REPORT.md).

## Other findings

- **A Linux driver bug affects hardware audio timestamps above 48 kHz.** At 192 kHz it adds 4.2 µs RMS of error. The daemon corrects it, leaving 2 ns. [Details](verification/REPORT.md#finding-1-the-driver-mis-scales-hardware-audio-timestamps-above-48-khz).
- **CPU sleep dominates interrupt timing.** Interrupts from the infrared receiver scattered by 83 µs with normal sleep states and 3.3 µs with deep sleep held off. Any interrupt-based PPS on this machine needs that. The jack does not.
- **The jack caught a clock error that NTP could not see.** With fast polling, the LAN time source has a standard deviation of about 11 µs. Then a test run of `ptp4l` changed the network card's timestamp filter, chrony lost its hardware receive timestamps, and the NUC's clock moved by about 50 µs. chrony's own figures showed almost nothing. [Details](verification/REPORT.md#finding-7-the-jack-exposed-a-clock-error-that-ntp-could-not-see).

## Options compared

"Measured" means on this NUC. Everything else is an estimate. Rows after the first two are not in order.

| Approach | Jitter | Cost / effort | Status |
|---|---|---|---|
| **[Front headset jack](jack-ppsd/README.md)**<br>PPS through two resistors into the ALC283, timed by `jack-ppsd` | **~20 ns RMS, measured** (receiver included). Fixed delay unknown | Under $5. No case opening, no kernel module | **Working, on trial** |
| **NTP from a LAN Stratum 1 server**, hardware timestamps on `eno1` | ~11 µs, measured on a quiet network. A constant error up to ~215 µs would not show | Free | **In use** |
| **[Internal DMIC header](hardware/dmic-pps.md)**<br>Logic circuit injects a step on `DMIC_DAT` | Not measured. Its timestamps passed the same test as the jack's | $2-5. Case opened, no board soldering | Backup if the jack fails |
| **[Thunderbolt 3 enclosure + Intel I210-T1](hardware/thunderbolt-ptp-pps.md)**<br>PPS latched in the card's own clock | Tens of ns at the card, ~1-5 µs to the system clock | $115-450. Stock drivers | Not tried. Could also measure the jack's fixed delay |
| **[Infrared receiver](hardware/cir-pps.md)** (`ITE8708`, IRQ 11) | 3.3 µs through the IR window, measured with a TV remote and deep sleep held off. 83 µs otherwise | $1-5, plus a custom kernel module | Fallback only |
| **LAN PTP grandmaster** (such as a Raspberry Pi 5) to `eno1` | ~0.2-2 µs | ~$140. Stock drivers | Not tried |
| **Microcontroller Ethernet injector** to `eno1`<br>Sends a frame at a fixed delay after each PPS | ~0.2-2 µs | $25-35. Needs a switch, because `eno1` carries the LAN | Not tried |
| **USB 2.0 High-Speed microcontroller** correlating PPS with USB frames | ~5-20 µs | ~$23, plus a small kernel module | Not tried |
| **USB 2.0 High-Speed serial DCD** (such as FT232H) | ~125 µs | ~$15. Stock drivers. A rising pulse on `DCD#` arrives as a *clear* event, so use `/dev/pps0:clear` | Not tried. Worse than LAN NTP |

*Ruled out:*

- **MicroSD slot.** Card-detect is a switch in the socket, not a card contact, so a plug-in breakout cannot drive it. Linux also declares this reader as having no SDIO support.
- **Rear HDMI 2.0.** It sits behind a MegaChips MCDP2800 converter, which filters hot-plug and carries I2C over DisplayPort AUX.
- **Onboard PCH GPIO and legacy UARTs.** Disabled in ACPI or absent.
- **Removing Wi-Fi to free a slot.** The Intel 8265 is soldered down.

If the NUC takes time from a PTP grandmaster, do not let `phc2sys` and `chronyd` both steer the system clock. Let `ptp4l` steer `ptp0` and have chrony read it with `refclock PHC /dev/ptp0`.

## Hardware facts that shaped this

- **No onboard PPS, GPIO or UART pin.** The board specification lists none. ACPI disables the PCH GPIO, UART, I2C and SPI controllers, and the `/dev/ttyS*` nodes have no hardware behind them.
- **`eno1` has a PTP clock but no timing input.** The I219-V timestamps packets in hardware, which chrony uses, but it has no external timestamp pin.
- **Thunderbolt 3 (`00:1c.0`) is the viable hardware-PPS expansion path:** The Alpine Ridge JHL6340 controller powers off when idle, and wakes via WMI `force_power` (`boltd` / `intel-wmi-thunderbolt`) exposing the NHI (`03:00.0`, `8086:15d9`), the cable-facing PCIe Gen3 x4 tunnel (`02:01.0`, buses `04–38`, 351 MiB MMIO + 544 MiB 64-bit prefetch), and USB 3.1 xHCI (`39:00.0`, `8086:15db`). Domain `domain0` enforces **`security: user` (SL1)**, so external Thunderbolt PCIe enclosures require `boltctl` authorization. Privileged `lspci -vv` confirms that **none of the Sunrise Point-LP PCIe root ports (`00:1c.0`, `00:1c.5`, `00:1c.7`, `00:1d.0`) implements a PCIe PTM extended capability**, so add-in NICs (including I225/I226-T1) cannot use hardware PTM (`PTP_SYS_OFFSET_PRECISE`) on this host and fall back to software PHC reads (`PTP_SYS_OFFSET_EXTENDED`). See [hardware/thunderbolt-ptp-pps.md](hardware/thunderbolt-ptp-pps.md).
- **Rear HDMI 2.0 uses an onboard LSPCON:** Because Kaby Lake-U does not natively output HDMI 2.0, the rear HDMI receptacle is driven through a MegaChips MCDP2800 LSPCON on DDI B (`card0-DP-1` / `AUX B` / `i2c-4`), not directly by `i2c-1` (`i915 gmbus dpc` / `card0-HDMI-A-1`, which shares DDI C with Type-C DisplayPort `card0-DP-2`). Neither display port provides a hardware PPS latch, and arbitrary I2C access (such as a DS3231 at `0x68`) through the LSPCON bridge is untested. See [hardware/hdmi-dp-i2c.md](hardware/hdmi-dp-i2c.md).

## Documents

| Document | Contents |
|---|---|
| [jack-ppsd/](jack-ppsd/README.md) | **How to build the input**, the daemon, its tests and the boot files |
| [ptp/](ptp/README.md) | **Going live**: following the jack as `GPSJ` and serving PTP. Not installed yet |
| [verification/REPORT.md](verification/REPORT.md) | **What was measured**, with caveats, open questions and next steps |
| [verification/REVIEW.md](verification/REVIEW.md), [PLAN.md](verification/PLAN.md) | The review of the original designs, and the test plan that followed. Kept as written |
| [verification/tools/](verification/tools) | The test programs used |
| [hardware/machine.md](hardware/machine.md) | CPU, chipset, PCI, Thunderbolt, USB, storage and network |
| [hardware/connectors.md](hardware/connectors.md) | External jacks and internal headers, from Intel's board specification |
| [hardware/interfaces.md](hardware/interfaces.md) | Every bus and controller, checked for a way to take a pulse |
| [hardware/timekeeping.md](hardware/timekeeping.md) | `chrony`, `gpsd` and the time sources |
| [hardware/possibilities.md](hardware/possibilities.md) | External routes and onboard events, sorted into measured, published and untried |
| [hardware/dmic-pps.md](hardware/dmic-pps.md) | Microphone header design |
| [hardware/cir-pps.md](hardware/cir-pps.md) | Infrared receiver design |
| [hardware/thunderbolt-ptp-pps.md](hardware/thunderbolt-ptp-pps.md) | Enclosures and network cards with a PPS input |
| [hardware/hdmi-dp-i2c.md](hardware/hdmi-dp-i2c.md) | HDMI and DisplayPort as I2C |
| [hardware/kernel-modules.md](hardware/kernel-modules.md) | Which routes need a custom kernel module |

The hardware inventory was read on 2026-12-03 with Linux 6.8.0-151. The measurements were made on 2026-12-26 with 6.8.0-163.
