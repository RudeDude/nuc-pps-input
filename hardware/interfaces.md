# Bus interfaces and pulse capability

Verified on 2026-12-03, with audio and infrared results added on 2026-12-26, from sysfs, ACPI, PNP resources, `/proc/asound`, `/proc/interrupts`, `/proc/driver/rtc`, `ethtool`, `lsusb -v`, `boltctl`, `/boot/config-6.8.0-151-generic`, and the kernel journal. Connector names match [connectors.md](connectors.md). The I219 package pin list is from Intel document 612523, revision 2.02 (May 2015).

## PCH GPIO

ACPI device `INT344B` at `\_SB_.PCI0.GPI0` is the Sunrise Point-LP GPIO controller. Its `_STA` value is `0` (not present/disabled), matching the LPSS serial/I2C/SPI controllers in the same DSDT:

| ACPI path | HID | `_STA` |
|---|---|---|
| `\_SB_.PCI0.GPI0` | `INT344B` | 0 |
| `\_SB_.PCI0.UA00` | `INT3448` | 0 |
| `\_SB_.PCI0.UA01` | `INT3449` | 0 |
| `\_SB_.PCI0.UA02` | `INT344A` | 0 |
| `\_SB_.PCI0.I2C0`–`I2C5`, `SPI0`, `SPI1` | `INT3440`–`INT3447` | 0 |

For comparison, active LPC/EC ACPI devices report nonzero `_STA`: the CIR controller (`ITE8708`) reports `15` (present, enabled, shown, functioning) and the embedded controller (`PNP0C09`) reports `11` (present, enabled, functioning).

Consequences on the running system:

- `pinctrl-intel` is built in (`CONFIG_PINCTRL_INTEL=y`), while `pinctrl-sunrisepoint` is modular (`CONFIG_PINCTRL_SUNRISEPOINT=m`) and not loaded. Nothing binds it.
- `/sys/bus/gpio/devices` is empty and no `/dev/gpiochip*` node exists.
- `/sys/class/gpio/` contains only `export` and `unexport` (from `CONFIG_GPIO_SYSFS=y`), with no backing gpiochip.
- `pps-gpio` (`pps-gpio.ko.zst`) is installed and not loaded; it has no GPIO chip to bind to.

The DSDT also contains disabled reference-board remnants (`CIO2`, `CAM0`, `CAM1`, `TPD0`, `TPL1`, `FPNT`, `UCM1`/`UCM2`). A disabled ACPI object is not evidence of a physical header.

Sunrise Point-LP GPIO is a standard interrupt-capable GPIO block; Intel's later Timed GPIO (which latches external edges directly against ART in hardware) is not part of this 100-series chipset. With `_STA = 0`, Linux has no pad to mux and no GPIO interrupt to arm.

## Legacy UARTs

`/dev/ttyS0` through `/dev/ttyS31` exist because `CONFIG_SERIAL_8250_RUNTIME_UARTS=32`. The kernel boot log reports only:

```text
Serial: 8250/16550 driver, 32 ports, IRQ sharing enabled
```

No 16550A UART was detected. Sysfs for the first five slots:

| Node | I/O | IRQ | Type | Flags | `uartclk` |
|---|---|---|---|---|---|
| `ttyS0` | `0x3F8` | 4 | 0 | `0x10000040` | 1843200 |
| `ttyS1` | `0x2F8` | 3 | 0 | `0x10000040` | 1843200 |
| `ttyS2` | `0x3E8` | 4 | 0 | `0x10000040` | 1843200 |
| `ttyS3` | `0x2E8` | 3 | 0 | `0x10000000` | 1843200 |
| `ttyS4` | `0x0` | 0 | 0 | `0x0` | 0 |

Type `0` is `PORT_UNKNOWN`. Flags `0x10000000` (`UPF_BOOT_AUTOCONF`) and `0x40` (`UPF_SKIP_TEST`) are the four default x86 COM table entries compiled into the 8250 driver. No `PNP0501` ACPI serial device exists, and no UART hardware responded at those ports. None of these slots provides physical TX, RX, DCD, RI, CTS, or DSR pins.

`pps_ldisc` (the serial modem-control PPS line discipline) is loaded with refcount 0 on 2026-12-03. Earlier in this boot it was attached by `gpsd` to USB CDC-ACM devices (`/dev/ttyACM0` / `/dev/ttyACM1`), never to a `ttyS*` port (see [timekeeping.md](timekeeping.md)).

## LPSS UART

`UA00`, `UA01`, and `UA02` all have ACPI `_STA = 0` and do not appear on PCI. `CONFIG_SERIAL_8250_LPSS=m` is not loaded. The Intel 8265 wireless module's Bluetooth function is wired to PCH USB 2.0 (`usb1-port8`, `8087:0a2b`), not to an LPSS UART.

## I219-V PTP (`eno1`, `/dev/ptp0`)

`eno1` is PCI `00:1f.6`, device `8086:15d8` rev 21 (`E1000_DEV_ID_PCH_SPT_I219_V4` in Linux 6.8 `drivers/net/ethernet/intel/e1000e/hw.h`), driver `e1000e` (kernel 6.8.0-151-generic, firmware `0.1-4`). The boot log reports `MAC: 12, PHY: 12` (`e1000_pch_spt` MAC in the PCH, `e1000_phy_i217` PHY type covering the I217/I218/I219 family).

The MAC resides inside the Sunrise Point-LP PCH; the I219-V is the external PHY joined to the PCH by a reduced PCIe-electrical link plus SMBus. `ethtool -T eno1` reports:

- Hardware and software transmit timestamping (`hardware-transmit`, `software-transmit`)
- Hardware and software receive timestamping (`hardware-receive`, `software-receive`)
- `hardware-raw-clock` and `software-system-clock`
- PTP Hardware Clock 0 (`/dev/ptp0`, `crw------- root:root`, major:minor `246:0`)
- Hardware receive filters: `none`, `all`, `ptpv1-l4-sync`, `ptpv1-l4-delay-req`, `ptpv2-l4-sync`, `ptpv2-l4-delay-req`, `ptpv2-l2-sync`, `ptpv2-l2-delay-req`, `ptpv2-event`, `ptpv2-sync`, `ptpv2-delay-req`

`/sys/class/ptp/ptp0` attributes:

| Attribute | Value |
|---|---|
| `max_adjustment` | `999999999` |
| `max_vclocks` | `20` |
| `n_vclocks` | `0` |
| `n_alarms` | `0` |
| `n_external_timestamps` | `0` |
| `n_periodic_outputs` | `0` |
| `n_programmable_pins` | `0` |
| `pps_available` | `0` |

`CONFIG_E1000E_HWTS=y` is enabled, and because the MAC is `e1000_pch_spt` and the CPU supports `art`, `e1000e` registers `e1000e_phc_getcrosststamp` (`PTP_SYS_OFFSET_PRECISE`), latching the MAC `SYSTIM` register simultaneously with the CPU Always Running Timer (`ART`) and converting to TSC. That is an internal PCH register cross-timestamp (confirmed by `sudo lspci -vv`: `00:1f.6` exposes only PM v3, MSI, and PCI Advanced Features—no PCIe PTM capability), not an external pin input. On this machine, `chrony` actively uses `eno1` hardware packet timestamping (`hwtimestamp *` in `/etc/chrony/chrony.conf`; journal confirms `Enabled HW timestamping on eno1`), though not as a PPS input.

`n_external_timestamps`, `n_programmable_pins`, `n_periodic_outputs`, and `pps_available` are all `0` because the `e1000e` PHC descriptor leaves them zero and `e1000e_phc_enable` returns `-EOPNOTSUPP`. `max_adjustment` (`999999999`) is the driver's `MAX_PPB_24MHZ` ceiling derived from the 24-bit `TIMINCA` field at 24 MHz, not a measured crystal trim range. The driver's `e1000e_phc_gettimex` comment notes that non-monotonic `SYSTIM` readings can occur on some hardware (not tested here; `/dev/ptp0` is root-only).

### I219 package and what leaves the chip

Intel document 612523, section 3, specifies a 48-pin 6 × 6 mm QFN (0.4 mm pitch) with an exposed ground pad. Non-power pins:

| Pins | Signal | Function in datasheet |
|---|---|---|
| 2 | `LANWAKE_N` | Wake to PCH |
| 3 | `LAN_DISABLE_N` | Input |
| 6 | `SVR_EN_N` | Regulator enable |
| 7 | `CTRL0P9` | Regulator control |
| 9, 10 | `XTAL_OUT`, `XTAL_IN` | Crystal |
| 12 | `RBIAS` | Analog bias resistor |
| 13–14, 17–18, 20–21, 23–24 | `MDI[0:3]` +/- | Magnetics (to RJ-45) |
| 25, 26, 27 | `LED2`, `LED0`, `LED1` | LED outputs |
| 28, 31 | `SMB_CLK`, `SMB_DATA` | SMBus |
| 30 | `TEST_EN` | Test |
| 32–35 | `JTAG_TDI`, `JTAG_TMS`, `JTAG_TDO`, `JTAG_TCK` | JTAG |
| 36 | `PE_RST_N` | Reset |
| 38–39, 41–42 | `PETp`, `PETn`, `PERp`, `PERn` | PCIe-electrical pairs to PCH |
| 44–45 | `PE_CLKP`, `PE_CLKN` | Reference clock |
| 48 | `CLK_REQ_N` | Open-drain clock request |

The remaining pins are power or `RSVD1_VCC3P3`. **There is no Software Defined Pin (SDP).** SDP pins belong to discrete Intel NICs such as the I210, I225, and I226.

Section 12.2.3 specifies three NVM-configured LED outputs (recommended for LEDs only; tri-stated in ultra-low-power mode). Two drive the RJ-45 link/activity and speed LEDs (TPS Table 9); the third has no documented connector landing. The TPS publishes no internal LAN header, schematic, or test-point list for J31145-310.

## HD Audio (`00:1f.3`, ALC283 and Kabylake HDMI)

`/proc/asound/card0/codec#0` is a Realtek ALC283 (`0x10ec0283`, subsystem `0x80862068`, revision `0x100003`). Its Audio Function Group reports:

```text
GPIO: io=3, o=0, i=0, unsolicited=1, wake=0
  IO[0]: enable=0, dir=0, wake=0, sticky=0, data=0, unsol=0
  IO[1]: enable=0, dir=0, wake=0, sticky=0, data=0, unsol=0
  IO[2]: enable=0, dir=0, wake=0, sticky=0, data=0, unsol=0
```

Three bidirectional codec GPIOs exist inside the ALC283, all disabled, with no Linux gpiochip and no board header. The HDMI audio codec (`codec#2`, Intel Kabylake HDMI, `0x8086280b`) reports zero GPIOs.

ALSA PCMs (`/proc/asound/pcm`):
- `00-00`: `ALC283 Analog` — 1 playback, 1 capture (`pcm0c`)
- `00-03`, `00-07`, `00-08`: `HDMI 0`, `HDMI 1`, `HDMI 2` — playback only

Capture widget graph on `codec#0`:

- **Node `0x11` (`pcm0c`, "ALC283 Analog"):** Connected solely to pin `0x12` (`Pin Default 0x90a60120`: `[Fixed] Mic at Int N/A`, `Conn = Digital`, `Pin-ctls: IN`). This is the internal 4-pin digital microphone array header. Supported PCM rates: 44100, 48000, 96000, 192000 Hz at 16, 20, or 24 bits (5.208 µs/sample at 192 kHz). The input is decimated PDM clocked from the HDA link (`BCLK`, derived from the PCH 24 MHz crystal), which `snd_hda_intel` can cross-timestamp against CPU `ART` via `azx_get_crosststamp()` (`SND_PCM_AUDIO_TSTAMP_TYPE_LINK_SYNCHRONIZED`); see [dmic-pps.md](dmic-pps.md). Tested on 2026-12-26: the hardware timestamps work, with 2 ns RMS of scatter once a driver scaling error is corrected ([report](../verification/REPORT.md), finding 1).
- **Nodes `0x08` and `0x09`** (as first read, with the default codec model)**:** Additional Audio Input widgets (same rates/bit depths) connected only to mixers `0x23` and `0x22`, respectively. Neither is exposed as an ALSA PCM device (`Converter: stream=0`). Both mixers take pins `0x18`, `0x19`, `0x1a`, `0x1b`, `0x1d`, and mixer `0x0b`, with all inputs muted (`0x80`).
- **Front 3.5 mm jack (Node `0x21`):** `Pin Default 0x02211010` (`[Jack] HP Out at Ext Front`, `OUT HP`, unsolicited tag `02` enabled). The BIOS describes it as headphone output only, but **it also works as a stereo input**. With the codec model `dell-headset-multi`, Linux offers "Headset Mic" (pin `0x19`) and "Headphone Mic" (pin `0x1a`), captured through node `0x08`. In "Headphone Mic" mode the tip and ring are two separate inputs: full scale about 1.6 V peak, input resistance about 4.7 kΩ, 1.885 V DC bias when unconnected. The microphone (sleeve) contact gave no usable signal.
- **Other analog input pins:** Pins `0x18`, `0x19`, `0x1a`, `0x1b` default to `0x411111f0` (`[N/A]`, no physical connection) and pin `0x1d` defaults to `0x4082c001` (`[N/A] Line In at Ext N/A`). For `0x1a` at least, that is wrong: it reaches the front jack.

HDA unsolicited responses (for GPIO or jack-detect on `0x21`) are messages on the HDA link sharing IRQ 141 (`snd_hda_intel:card0`); the driver does not register a PPS source. [jack-ppsd](../jack-ppsd/README.md) takes the pulse from the audio samples instead, so it does not depend on interrupt timing.

## Infrared receiver (`ITE8708`)

`ITE8708` at `\_SB_.PCI0.LPCB.CIR_` is bound to `ite-cir` as PNP `00:01` (I/O `0x3e0–0x3e7`, IRQ 11, DMA disabled). The kernel log registers `/dev/lirc0` (`root:video`, minor 0) as a raw IR receiver and raw IR transmitter. `/sys/class/rc/rc0/protocols` shows `[rc-6]` and `[lirc]` enabled (other standard protocols available). Module parameter `sample_period` is `8680` ns (`NSEC_PER_SEC / 115200`), meaning raw FIFO pulse-width quantization is 8.680 µs.

The TPS (section 2.2.4.8, Figure 9 item E, Figure 15) describes a filtered consumer-IR receiver mounted on the bottom front edge of the board with no published header, cable, or pinout, and does not document an IR transmitter LED. Note that I/O `0x3e0–0x3e7` sits immediately below the empty `ttyS2` COM3 address (`0x3e8`). IRQ 11 fired 513 times over 8.74 days of uptime (up from 502 on 2026-11-30) with no userspace client open, cause unknown. On 2026-12-26 it had not fired in 45 hours, and one remote button press raised 115 interrupts. Interrupt timing is in the [report](../verification/REPORT.md), finding 5.

The embedded controller in TPS section 1.12.1 (`IT8987E-VG`, ACPI `PNP0C09`) is a separate ACPI device from `ITE8708`.

## Real-time clock (`rtc_cmos`)

`PNP0B00` at `\_SB_.PCI0.LPCB.RTC_` is bound to `rtc_cmos` as PNP `00:03` (I/O `0x70–0x77`, IRQ 8, `/dev/rtc0` `crw------- root:root`). Boot log: can wake from S4, alarms up to one month, 242 bytes NVRAM. TPS section 1.9 specifies a CR2032 coin cell and accuracy of ±13 minutes/year at 25 °C with 3.3 V standby applied.

On 2026-12-03, `/proc/driver/rtc` reports `alarm_IRQ: no`, `update IRQ enabled: no`, `periodic IRQ enabled: no`, `periodic IRQ frequency: 1024`, `max user IRQ frequency: 64`, `HPET_emulated: no`, `batt_status: okay`. IRQ 8 has 0 interrupts since boot. There is no external connector pin for IRQ 8; the only 32 kHz signal in the TPS is M.2 `SUSCLK` (output, pin 68 on the occupied NVMe socket).

## I2C and SMBus

LPSS `I2C0`–`I2C5` (`INT3442`–`INT3447`) all have `_STA = 0` and do not exist as PCI or I2C devices. Six I2C adapters are registered (`/dev/i2c-0` through `/dev/i2c-5`, mode `crw-rw---- root:i2c`):

| Adapter | Name | Backing Device / DRM Connector Link | Physical Routing on NUC7i7BNB |
|---|---|---|---|
| `i2c-0` | `SMBus I801 adapter at f040` | PCI `00:1f.4` (`8086:9d23`, `i2c_i801`, IRQ 16) | DDR4 SO-DIMM SPD (`SCL` pin 253, `SDA` pin 254). Bound: `0x36`/`0x37` (page-select dummies), `0x50` (`ee1004` 512 B read-only SPD EEPROM). |
| `i2c-1` | `i915 gmbus dpc` | `00:02.0`, `ddc` link of `card0-HDMI-A-1` | DDI C GMBUS (shares DDI C with `card0-DP-2`). **Not** the rear HDMI 2.0 jack (see below). |
| `i2c-2` | `i915 gmbus dpb` | `00:02.0`, no DRM `ddc` symlink | DDI B GMBUS. No direct DRM `HDMI-A` connector because DDI B drives the onboard LSPCON. |
| `i2c-3` | `i915 gmbus dpd` | `00:02.0`, no DRM `ddc` symlink | Unused DDI D GMBUS; no physical port in TPS. |
| `i2c-4` | `AUX B/DDI B/PHY B` | `00:02.0`, `ddc` link of `card0-DP-1` | DDI B DisplayPort AUX. On NUC7i7BNB, DDI B feeds the onboard **MegaChips MCDP2800 LSPCON** driving the rear **HDMI 2.0** jack. |
| `i2c-5` | `AUX C/DDI C/PHY C` | `00:02.0`, `ddc` link of `card0-DP-2` | DDI C DisplayPort AUX, feeding DisplayPort 1.2 through the JHL6340 to the rear **USB Type-C** port. |

### SMBus (`i2c-0`) details

Boot log for `00:1f.4`: `SPD Write Disable is set`, `SMBus using PCI interrupt` (IRQ 16), `2/2 memory slots populated (from DMI)`, `Successfully instantiated SPD at 0x50`, `ee1004 0-0050: 512 byte EE1004-compliant SPD EEPROM, read-only`. Reading `/sys/bus/i2c/devices/0-0050/eeprom` decodes a single 16 GiB Crucial DDR4 SO-DIMM (`CT16G4SFD824A.M16FE`), while `MemTotal` is 32 GiB — confirming two 16 GiB SO-DIMMs are installed (only `0x50` was auto-bound to `ee1004`). No SMBus header exists in the TPS, and M.2 Table 17 marks pins 40 and 42 (M.2 SMBus) N/C. The IT8987E-VG embedded controller's hardware-monitoring SMBus (TPS section 1.12.1) has no Linux I2C adapter bound.

### Display I2C / LSPCON details

On this machine, DRM exposes three connectors on `00:02.0` (`i915`), all disconnected and disabled:
- `card0-DP-1` (DDI B, `AUX B` / `i2c-4`) — **no** `HDMI-A` connector on DDI B.
- `card0-DP-2` (DDI C, `AUX C` / `i2c-5`) and `card0-HDMI-A-1` (DDI C, `gmbus dpc` / `i2c-1`).

Because Kaby Lake-U does not natively output HDMI 2.0 (4K @ 60 Hz), Intel NUC7i5BNB/NUC7i7BNB places a MegaChips MCDP2800 LSPCON between DDI B and the rear HDMI 2.0 receptacle. In Linux `i915` (`intel_ddi.c`), when the Video BIOS Table (VBT) declares an LSPCON on a DDI port, `i915` sets `init_hdmi = false` and registers only a DP connector (`card0-DP-1`), communicating with the LSPCON and downstream HDMI DDC over DP AUX (`i2c-4`). DDI C feeds DisplayPort 1.2 into the Alpine Ridge JHL6340 for the rear Type-C port; VBT exposes DDI C as dual-mode, creating both `card0-DP-2` and `card0-HDMI-A-1` even though no physical native HDMI jack is wired to `gmbus dpc` (`i2c-1`). (Direct VBT inspection via `/sys/kernel/debug/dri/0/i915_vbt` requires root and was not read.)

See [hdmi-dp-i2c.md](hdmi-dp-i2c.md) for the full analysis of using these buses for a pulse or a DS3231.

## Embedded controller

`PNP0C09` at `\_SB_.PCI0.LPCB.H_EC` is bound to the ACPI `ec` driver. Child devices include thermal/battery objects (`PNP0C0A`) and input devices (`PNP0C0E` Sleep Button, `PNP0C0C` / `LNXPWRBN` Power Button). The EC handles the front-panel power switch (with a 50 ms board debounce) and exposes no Linux gpiochip; EC transactions are LPC mailbox operations, not hardware edge timestamps.

## Parallel port

`CONFIG_PPS_CLIENT_PARPORT=m` and `parport_pc` is loaded, but no parallel port hardware exists and no `/dev/parport*` or `/dev/lp*` node is created.

## USB

Four external USB 3.0 Type-A ports and two internal 1.25 mm USB 2.0 headers connect to the Sunrise Point-LP xHCI (`00:14.0`); the rear Type-C port connects to the JHL6340 USB 3.1 xHCI (`39:00.0`, 2 USB 2.0 + 2 USB 3.1 ports when powered). Full port mapping is in [machine.md](machine.md).

The Linux PPS documentation ([kernel PPS docs](https://docs.kernel.org/driver-api/pps.html)) notes that USB-to-serial PPS on modem-control lines (DCD/RI) typically exhibits ~±1 ms jitter on USB 1.1 / Full-Speed (1 ms frame rate), improving to the order of 125 µs only on **USB 2.0 High-Speed (480 Mbps)** controllers/devices using 125 µs microframes.

On this machine, the attached u-blox 7 (`1546:01a7`, port `1-1`, `/dev/ttyACM0`) is a **USB 1.10 Full-Speed (12 Mbps)** CDC-ACM device whose status interrupt endpoint (`EP 3 IN`, `0x83`) specifies **`bInterval = 255`** (255 ms polling interval), and its USB connector does not carry the receiver's `TIMEPULSE` pin at all (see [timekeeping.md](timekeeping.md)).

## PCIe and Thunderbolt 3

Three PCH root ports are permanently occupied:
- `00:1d.0` (`8.0 GT/s x4`): removable M.2 2242/2280 M-key slot, holding the boot NVMe SSD (`3c:00.0`, `CL4-3D256-Q11`).
- `00:1c.5` (`2.5 GT/s x1`, max `8.0 GT/s x1`): soldered-down Intel Wireless-AC 8265 (`3a:00.0`, non-removable).
- `00:1c.7` (`2.5 GT/s x1`, max `8.0 GT/s x1`): soldered-down Realtek RTS5229 SD card reader (`3b:00.0`).

Root port `00:1c.0` (`8086:9d10`, max `8.0 GT/s x4`) connects to the Alpine Ridge JHL6340 Thunderbolt 3 controller on the rear Type-C port. When idle with nothing plugged in, the JHL6340 is power-gated off. Waking it via `boltctl list` (`boltd` asserting WMI `force_power` via `intel-wmi-thunderbolt`) brings up the full switch (`01:00.0`, `02:00.0`–`02:02.0`), the NHI (`03:00.0`, `8086:15d9`, `thunderbolt` module), the cable-facing PCIe tunnel (`02:01.0`, buses `04–38`, 351 MiB MMIO + 544 MiB 64-bit prefetch), and the USB 3.1 xHCI (`39:00.0`, `8086:15db`). Thunderbolt domain `domain0` operates at **`security: user` (SL1)**, so any external Thunderbolt PCIe card/enclosure requires authorization via `boltctl` before its PCIe tunnel enumerates.

Privileged `sudo lspci -vv` confirms that **none of the four Sunrise Point-LP PCIe root ports (`00:1c.0`, `00:1c.5`, `00:1c.7`, `00:1d.0`) exposes a PCIe Precision Time Measurement (PTM) extended capability**. Consequently, no add-in PCIe NIC—whether attached through Thunderbolt 3 or directly to an internal M.2 root port—can use PCIe PTM (`PTP_SYS_OFFSET_PRECISE`) on this host. Enclosures and PTP/PPS Ethernet cards for this port are detailed in [thunderbolt-ptp-pps.md](thunderbolt-ptp-pps.md).

## Interrupt census

Read from `/proc/interrupts` at 2026-12-03 17:42:45 UTC (uptime 755,025 s ≈ 8.74 days since boot on 2026-11-24):

| IRQ | Type | Handler / Device | Total Count |
|---|---|---|---|
| 8 | IO-APIC edge | `rtc0` | 0 |
| 9 | IO-APIC fasteoi | `acpi` | 20 |
| 11 | IO-APIC edge | `ite-cir` | 513 |
| 16 | IO-APIC fasteoi | `i801_smbus` (`00:1f.4`) | 114 |
| 120, 121 | DMAR-MSI edge | `dmar0`, `dmar1` | 0, 0 |
| 126 | PCI-MSI edge | `xhci_hcd` (`00:14.0`) | 89,080,689 |
| 131 | PCI-MSI edge | `eno1` (`00:1f.6`) | 89,855,593 |
| 132 | PCI-MSI edge | `rtsx_pci` (`3b:00.0`) | 7 |
| 133 | PCI-MSI edge | `ahci[0000:00:17.0]` | 9,700 |
| 134–138 | PCI-MSIX edge | `nvme0q0`–`nvme0q4` (`3c:00.0`) | 5,698 / 586,422 / 608,434 / 592,753 / 567,633 |
| 139 | PCI-MSI edge | `iwlwifi` (`3a:00.0`) | 50 |
| 140 | PCI-MSI edge | `i915` (`00:02.0`) | 5,084 |
| 141 | PCI-MSI edge | `snd_hda_intel:card0` (`00:1f.3`) | 9,623 |

PCI devices whose sysfs `irq` file names an unrequested vector (no `/proc/irq/<n>` directory): `122` (`00:1c.0`), `123` (`00:1c.5`), `124` (`00:1c.7`), `125` (`00:1d.0`), `18` (`00:14.2`), `255` (`00:08.0`). (Note: `3c:00.0`'s legacy `irq` sysfs attribute reads `16`, but the NVMe driver uses MSI-X vectors `134`–`138`.) `/dev/hpet` exists (`crw------- root:root`).

Software timestamping possibilities for these lines are analyzed in [possibilities.md](possibilities.md).

## Relevant kernel build flags

From `/boot/config-6.8.0-151-generic`:

- PPS: `CONFIG_PPS=y`, `CONFIG_PPS_CLIENT_LDISC=m`, `CONFIG_PPS_CLIENT_GPIO=m`, `CONFIG_PPS_CLIENT_PARPORT=m`
- GPIO/pinctrl: `CONFIG_PINCTRL_INTEL=y`, `CONFIG_PINCTRL_SUNRISEPOINT=m`, `CONFIG_GPIO_SYSFS=y`
- Ethernet / PTP: `CONFIG_E1000E=m`, `CONFIG_E1000E_HWTS=y`, `CONFIG_IGB=m`, `CONFIG_IGC=m`, `CONFIG_ICE=m`, `CONFIG_ICE_HWTS=y`
- Serial: `CONFIG_SERIAL_8250=y` (`RUNTIME_UARTS=32`), `CONFIG_SERIAL_8250_LPSS=m`
- PCIe / Thunderbolt: `CONFIG_PCIE_PTM=y`, `CONFIG_USB4=m` (`thunderbolt.ko.zst`)
- Display / CEC / RTC: `CONFIG_CEC_CORE=m` (`cec` loaded by `i915`/`drm_display_helper`), `CONFIG_DRM_DP_CEC=y`, `CONFIG_RTC_DRV_DS1307=m`

Modules present on disk and not bound to any pulse input: `pps-gpio`, `pinctrl-sunrisepoint`, `pps_parport`, `igb`, `igc`, `ice`, `rtc-ds1307`.
