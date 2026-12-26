# Machine

Hardware inventory verified from sysfs, `lspci`, `lsusb`, `boltctl`, `lsblk`, and the kernel journal on 2026-12-03 (same boot started 2026-11-24 18:59 EST / 23:59 UTC; uptime 755,025 s). Earlier readings from 2026-11-24, 2026-11-28, and 2026-11-30 are noted where attached peripherals or link state differed.

## Identity

| Item | Value |
|---|---|
| Vendor | Intel Corporation |
| Product | NUC7i7BNH |
| Product version | J31153-311 |
| Board | NUC7i7BNB |
| Board version | J31145-310 |
| BIOS | BNKBL357.86A.0062.2018.0222.1644, dated 2018-02-22 |
| Family | Intel NUC |
| CPU | Intel Core i7-7567U (Kaby Lake-U), 2 cores / 4 threads (CPU 0+2 and 1+3 share cores), 0.4–4.0 GHz |
| Memory | 32 GiB DDR4 (2/2 SO-DIMM slots populated per DMI; slot at SMBus `0x50` decodes as 16 GiB `CT16G4SFD824A.M16FE`) |
| Clocksource | `tsc` (available: `tsc`, `acpi_pm`) |
| Kernel | Linux 6.8.0-151-generic, x86_64, Ubuntu (6.8.0-163-generic on 2026-12-26) |

The CPU is soldered and exposes no pin header. `lscpu` reports `constant_tsc`, `nonstop_tsc`, and `art`, so the Always Running Timer and invariant TSC are present as internal time bases. They are not external pulse inputs.

## Chipset and Root PCI Bus

The Platform Controller Hub (PCH) is Intel Sunrise Point-LP (100-series), revision 21 on the PCH functions below. Intel VT-d (IOMMU) is active (`dmar0` and `dmar1`, assigning IOMMU groups 0–11 to onboard devices and groups 12–15 to the Thunderbolt switch when powered).

| BDF | PCI ID | Function | Driver | IOMMU Group |
|---|---|---|---|---|
| `00:00.0` | `8086:5904` | Host bridge / DRAM registers | `skl_uncore` | 0 |
| `00:02.0` | `8086:5927` | Iris Plus Graphics 650 (64 MB eDRAM) | `i915` | — |
| `00:08.0` | `8086:1911` | Gaussian Mixture Model | — | 1 |
| `00:14.0` | `8086:9d2f` | Sunrise Point-LP USB 3.0 xHCI | `xhci_hcd` | 2 |
| `00:14.2` | `8086:9d31` | Sunrise Point-LP Thermal subsystem (`pch_skylake`) | `intel_pch_thermal` | 2 |
| `00:17.0` | `8086:9d03` | Sunrise Point-LP SATA AHCI | `ahci` | 3 |
| `00:1c.0` | `8086:9d10` | PCIe Root Port #1 (to Thunderbolt 3) | `pcieport` | 4 |
| `00:1c.5` | `8086:9d15` | PCIe Root Port #6 (wireless) | `pcieport` | 5 |
| `00:1c.7` | `8086:9d17` | PCIe Root Port #8 (SD card reader) | `pcieport` | 6 |
| `00:1d.0` | `8086:9d18` | PCIe Root Port #9 (NVMe M.2) | `pcieport` | 7 |
| `00:1f.0` | `8086:9d4e` | Sunrise Point LPC/eSPI Controller (ISA bridge) | — | 8 |
| `00:1f.2` | `8086:9d21` | Sunrise Point-LP PMC | — | 8 |
| `00:1f.3` | `8086:9d71` | Sunrise Point-LP HD Audio | `snd_hda_intel` | 8 |
| `00:1f.4` | `8086:9d23` | Sunrise Point-LP SMBus | `i801_smbus` | 8 |
| `00:1f.6` | `8086:15d8` | Ethernet Connection (4) I219-V, rev 21 | `e1000e` | 8 |

No LPSS UART, I2C, or SPI function appears on the PCI bus. Their ACPI devices are present in the DSDT with `_STA = 0` (not present/disabled); see [interfaces.md](interfaces.md).

## PCIe Root Ports and Endpoints

### Always-present PCIe endpoints

| Root Port | Subordinate Bus (hex / dec) | Current Link | Root Max / Endpoint Max | Endpoint BDF | Device | Driver |
|---|---|---|---|---|---|---|
| `00:1c.5` | `0x3a` / 58 | 2.5 GT/s x1 | 8.0 GT/s x1 / 2.5 GT/s x1 | `3a:00.0` | Intel Wireless 8265 / 8275 (`8086:24fd`, rev 78) | `iwlwifi` |
| `00:1c.7` | `0x3b` / 59 | 2.5 GT/s x1 | 8.0 GT/s x1 / 2.5 GT/s x1 | `3b:00.0` | Realtek RTS5229 PCIe Card Reader (`10ec:5229`, rev 01) | `rtsx_pci` |
| `00:1d.0` | `0x3c` / 60 | 8.0 GT/s x4 | 8.0 GT/s x4 / 16.0 GT/s x4 | `3c:00.0` | SSSTC NVMe SSD (`1e95:1007`, rev 03; `lsblk` model `CL4-3D256-Q11`, 256 GB; `pci.ids` displays `CL4-8D512`; MSI-X 16 vectors) | `nvme` |

Privileged `sudo lspci -vv` confirms that **none of the four Sunrise Point-LP PCIe root ports (`00:1c.0`, `00:1c.5`, `00:1c.7`, `00:1d.0`) implements a PCIe Precision Time Measurement (PTM) extended capability**. All four expose `[100] AER`, `[140] ACS`, and `[220] Secondary PCI Express` (`00:1c.5`, `00:1c.7`, and `00:1d.0` also expose `[200] L1 PM Substates` and 256-byte MaxPayload; `00:1c.0` exposes 128-byte MaxPayload and has ASPM disabled).

The SATA AHCI controller (`00:17.0`) also has one 2.5-inch drive attached: `/dev/sda`, `HGST HTS721010A9` (1 TB HDD, mounted at `/data`).

### Thunderbolt 3 Root Port (`00:1c.0`) and Alpine Ridge JHL6340

Root port `00:1c.0` (`8086:9d10`, `pcieport`, IOMMU group 4) connects to the onboard **Intel JHL6340 Thunderbolt 3 controller (Alpine Ridge 2C)** feeding the rear USB Type-C port.

| Attribute | Value (2026-12-03, idle, via `sudo lspci -vv`) |
|---|---|
| Current link | `2.5 GT/s`, x4 (`DLActive-`, `PresDet-`, ASPM Disabled) |
| Maximum link | `8.0 GT/s`, x4 (PCIe Gen3 x4, MaxPayload 128 B) |
| Slot capabilities | `Slot #4`, `HotPlug+`, `Surprise+`, `PowerLimit 25W` (`HPIrq-`, hotplug managed via firmware/ACPI) |
| Bridge buses (`lspci` hex / sysfs dec) | primary `00` / 0, secondary `01` / 1, subordinate `39` / 57 |
| I/O window | `0x2000–0x2fff` (4 KiB) |
| Memory window (non-prefetchable) | `0xc4000000–0xda0fffff` (353 MiB) |
| Prefetchable memory window | `0xa0000000–0xc1ffffff` (544 MiB) |
| Extended capabilities | `[100 v1] AER`, `[140 v1] ACS` (all control bits off), `[220 v1] Secondary PCI Express` |
| PCIe PTM capability | **Absent** (confirmed via `sudo lspci -vv`; `CONFIG_PCIE_PTM=y` in kernel, but no PTM extended capability exists on `00:1c.0` or any other root port on this board) |

#### Power-gating (RTD3) and WMI `force_power`

When nothing is connected to the rear Type-C port, firmware power-gates the JHL6340 completely off: devices on buses `01–39` disappear from `lspci` and `/sys/bus/thunderbolt/devices/` is empty. That idle power-off state explains why the switch was absent on 2026-11-30 and again when idle on 2026-12-03.

The controller wakes in two distinct modes, both observed on this boot:

1. **USB-only wake (2026-11-24 19:08:24 – 2026-11-29 20:55:53):** Plugging a plain USB device (`1546:01a9` u-blox GNSS receiver) into the rear Type-C port powered up the Alpine Ridge PCIe switch (`01:00.0`, `02:00.0`, `02:01.0`, `02:02.0`, all `8086:15da`) and its integrated USB 3.1 xHCI controller (`39:00.0`, `8086:15db`, registering USB buses 3 and 4). In this USB-only mode, bus `03` behind `02:00.0` had no endpoint (the Thunderbolt NHI remained hidden). When the USB device was unplugged on 2026-11-29, the controller powered back off.
2. **Full Thunderbolt wake via `boltd` / WMI `force_power` (observed 2026-12-03 12:41:07–12:41:29):** Running `boltctl list` activated `boltd` (`bolt` 0.9.7-1), which asserted `force_power` through `intel-wmi-thunderbolt` (WMI device `86CCFD48-205E-4A77-9C48-2021CBEDE341` on `PNP0C14:00` / `\_SB_.WTBT`). That powered up the entire JHL6340 hierarchy, automatically loaded the `thunderbolt` kernel module (`CONFIG_USB4=m`), and exposed the Thunderbolt Native Host Interface (NHI) on bus `03`:

| BDF | PCI ID | Role | Downstream / BARs | IOMMU Group |
|---|---|---|---|---|
| `01:00.0` | `8086:15da` | JHL6340 PCIe Switch Upstream Port | Bridge to buses `02–39` | 12 |
| `02:00.0` | `8086:15da` | Downstream Port (internal, to NHI) | Bus `03`, mem `0xda000000–0xda0fffff` | 13 |
| `03:00.0` | `8086:15d9` | **JHL6340 Thunderbolt 3 NHI** | BAR0 `0xda000000–0xda03ffff`, BAR1 `0xda040000–0xda040fff` (`thunderbolt`) | 13 |
| `02:01.0` | `8086:15da` | Downstream Port (**cable-facing PCIe tunnel**) | Buses `04–38` (53 buses, dec 4–56), mem `0xc4000000–0xd9efffff` (351 MiB), 64-bit pref `0xa0000000–0xc1ffffff` (544 MiB) | 14 |
| `02:02.0` | `8086:15da` | Downstream Port (internal, to USB 3.1) | Bus `39` (dec 57), mem `0xd9f00000–0xd9ffffff` | 15 |
| `39:00.0` | `8086:15db` | **JHL6340 USB 3.1 xHCI Controller** | BAR0 `0xd9f00000–0xd9f0ffff` (`xhci_hcd`; USB bus 3 [2-port USB 2.0] and USB bus 4 [2-port USB 3.1]) | 15 |

When awake, `/sys/bus/thunderbolt/devices/` populated `domain0` and host router `0-0`:

| Thunderbolt Attribute | Value |
|---|---|
| Domain UUID | `[redacted]` (unique per host NVM) |
| Security level | **`user`** (SL1 — User Authorization required for PCIe devices) |
| BootACL | 16 slots, 0 used (16 free) |
| Host router (`0-0`) | `Intel Corporation` / `NUC7i5BN` (NVM family string), Generation `3` (Thunderbolt 3), `authorized: 1` |

After 20 seconds idle with no Thunderbolt peripheral attached, `boltd` set `force_power` back to OFF and the JHL6340 powered down again (the `thunderbolt` module stayed loaded).

During enumeration, the kernel logs `bridge window [io size 0x2000]: can't assign; no space` because Linux requests 4 KiB of legacy I/O space each for `02:01.0` and `02:02.0` (8 KiB total) inside `00:1c.0`'s 4 KiB I/O window (`0x2000–0x2fff`), and also fails an optional 2 MiB prefetchable reservation on `02:02.0`. The 351 MiB MMIO window and 544 MiB 64-bit prefetchable window on the cable-facing port `02:01.0` assign cleanly; modern PCIe NICs (I210/I225/I226/E810) use MMIO BARs and do not require legacy I/O space.

## USB Topology and Devices

### PCH xHCI (`00:14.0`, `8086:9d2f`)

The Sunrise Point-LP xHCI registers two root hubs totaling 18 port entries (`usb1` with 12 ports, `usb2` with 6 ports):

- **Bus 001** (`1d6b:0002`, USB 2.0 root hub, 480 Mbps):
  - `usb1-port1`–`usb1-port4` (`HS01`–`HS04`, hotplug): paired with `usb2-port1`–`usb2-port4` (`SS01`–`SS04`) on the four external USB 3.0 Type-A jacks (two front, two rear).
  - `usb1-port5`–`usb1-port7`, `usb1-port9` (`HS05`–`HS07`, `HS09`, hotplug): USB 2.0-only ports (including the two internal 1.25 mm USB 2.0 headers).
  - `usb1-port8` (`HS08`, hardwired): Intel Wireless 8265 Bluetooth function (`8087:0a2b`).
  - `usb1-port10` (`HS10`, hardwired, not attached): unused internal port.
  - `usb1-port11`, `usb1-port12` (`USR1`, `USR2`): marked `not used`.
- **Bus 002** (`1d6b:0003`, USB 3.0 root hub, 5000 Mbps):
  - `usb2-port1`–`usb2-port4` (`SS01`–`SS04`, hotplug): SuperSpeed pairs of the four external Type-A ports.
  - `usb2-port5`–`usb2-port6` (`SS05`–`SS06`): marked `not used`.

### Attached USB Devices (2026-12-03)

| Bus / Port | Speed | USB ID | Device | Driver / Interface |
|---|---|---|---|---|
| `001` / `1-1` (`HS01`) | 12 Mbps (USB 1.10 Full-Speed) | `1546:01a7` | u-blox 7 GPS/GNSS Receiver | `cdc_acm`, `/dev/ttyACM0` |
| `001` / `1-8` (`HS08`) | 12 Mbps (hardwired, suspended) | `8087:0a2b` | Intel Wireless 8265 Bluetooth | `btusb` |
| `002` / `2-4` (`SS04`) | 5000 Mbps (USB 3.20) | `0b95:1790` | ASIX `AX88179B` Gigabit Ethernet (`usb.ids` prints `AX88179`) | `ax_usb_nic` (out-of-tree DKMS 4.1.0), `wan0` |

### Thunderbolt xHCI (`39:00.0`, `8086:15db`, when powered)

When the JHL6340 is awake, `39:00.0` registers **Bus 003** (USB 2.0, 2 ports) and **Bus 004** (USB 3.1 Enhanced SuperSpeed, 2 ports). From 2026-11-24 to 2026-11-29, a second u-blox receiver (`1546:01a9`, USB full-speed 12 Mbps, `/dev/ttyACM1`) was attached on port `3-1`. It was disconnected on 2026-11-29 and was absent on 2026-11-30 and 2026-12-03.

## Network Interfaces and PTP

| Interface | Hardware | Driver | Link (2026-12-03) | PTP Hardware Clock |
|---|---|---|---|---|
| `eno1` | Intel I219-V (`00:1f.6`, `8086:15d8`) | `e1000e` | UP (1000 Mb/s) | `ptp0` (`/dev/ptp0`) |
| `wan0` | ASIX AX88179B (`0b95:1790`, USB 3.0) | `ax_usb_nic` | UP | None (software timestamps only) |
| `wlp58s0` | Intel Wireless 8265 (`3a:00.0`, `8086:24fd`) | `iwlwifi` | DOWN | None (software RX only) |

`ptp0` is the only PTP hardware clock on the system. It supports hardware TX/RX packet timestamping and cross-timestamping to ART (used by `chrony` via `hwtimestamp *`), but reports `n_external_timestamps = 0`, `n_programmable_pins = 0`, `n_periodic_outputs = 0`, `n_alarms = 0`, `pps_available = 0`, and `max_adjustment = 999999999`.

## Other Platform Devices

| Device | Location | Driver / Notes |
|---|---|---|
| SMBus | `00:1f.4`, I/O `0xf040` (32 B), MMIO `0xdc34a000` (256 B) | `i2c_i801` (`i2c-0`). Bound clients: `0x36` and `0x37` (DDR4 SPD page-select dummies), `0x50` (`ee1004` 512 B SPD EEPROM, read-only). |
| Display I2C / DP AUX | `00:02.0` (`i915`) | `i2c-1` (`gmbus dpc`), `i2c-2` (`gmbus dpb`), `i2c-3` (`gmbus dpd`), `i2c-4` (`AUX B` / `card0-DP-1`), `i2c-5` (`AUX C` / `card0-DP-2`). See [interfaces.md](interfaces.md) and [hdmi-dp-i2c.md](hdmi-dp-i2c.md). |
| hwmon | `nvme`, `coretemp`, `pch_skylake` (`thermal_zone0`), `iwlwifi_1` (`thermal_zone2`) | Temperature sensors (`chrony` uses `thermal_zone0` for `tempcomp`). |
| RTC | `PNP0B00`, I/O `0x70–0x77`, IRQ 8 | `rtc_cmos` (`/dev/rtc0`). |
| CIR | `ITE8708`, I/O `0x3e0–0x3e7`, IRQ 11 | `ite-cir` (`/dev/lirc0`). |
| Embedded Controller | `PNP0C09` (`\_SB_.PCI0.LPCB.H_EC`) | ACPI `ec` (IT8987E-VG per TPS). |

`/proc/ioports` and `/proc/iomem` print zeros to an unprivileged user on this kernel. Port, MMIO, and IRQ numbers here and in [interfaces.md](interfaces.md) come from `lspci`, sysfs, PNP resources, and the kernel journal.
