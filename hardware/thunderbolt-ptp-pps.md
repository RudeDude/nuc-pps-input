# Thunderbolt enclosures and Ethernet cards with PTP and a PPS wire

Purchasable PCIe enclosures and Ethernet adapters that could attach to the rear Thunderbolt 3 port of this NUC7i7BNH to accept a hardware GNSS PPS input. The add-in NIC provides IEEE 1588 hardware timestamping and latches the GNSS pulse on its own pin (SDP, SMA, or U.FL). Nothing in this list has been attached to this machine, and no PHC-to-TSC residual or pulse jitter has been measured. Shelf prices are dated listings from 2026-11-30, not quotes.

Statements are labeled by provenance:

- **Measured here.** Verified on this NUC (2026-12-03, plus earlier events from the same boot). Full bus records live in [machine.md](machine.md).
- **Published.** Datasheet, product manual, or Linux driver.
- **Not tried here.** No Thunderbolt PCIe enclosure or add-in NIC has enumerated on this host.

## What this Thunderbolt 3 port presents

**Measured 2026-12-03.** The rear Type-C port is driven by an onboard **Intel JHL6340 Thunderbolt 3 controller (Alpine Ridge 2C)** behind PCH root port `00:1c.0` (`8086:9d10`, PCIe Gen3 x4, max `8.0 GT/s x4`).

- **Idle power-gating (RTD3):** When nothing is connected to the Type-C port, firmware powers the JHL6340 completely off; buses `01–39` disappear from `lspci`, `/sys/bus/thunderbolt/devices/` is empty, and `00:1c.0` idles at `2.5 GT/s x4`.
- **Full Thunderbolt wake via `boltd` / WMI `force_power`:** Running `boltctl list` activated `boltd` (`bolt` 0.9.7-1), which asserted `force_power` through `intel-wmi-thunderbolt`, automatically loaded the `thunderbolt` kernel module (`CONFIG_USB4=m`), and brought up the complete JHL6340 tree:
  - `01:00.0` (`8086:15da`): JHL6340 PCIe Switch Upstream Port (buses `02–39`, IOMMU group 12)
  - `02:00.0` (`8086:15da`) → `03:00.0` (`8086:15d9`): **JHL6340 Thunderbolt 3 NHI** (`thunderbolt` driver, IOMMU group 13)
  - `02:01.0` (`8086:15da`): **cable-facing PCIe tunnel** (buses `04–38` [53 buses], 351 MiB non-prefetchable MMIO `0xc4000000–0xd9efffff`, 544 MiB 64-bit prefetchable `0xa0000000–0xc1ffffff`, IOMMU group 14)
  - `02:02.0` (`8086:15da`) → `39:00.0` (`8086:15db`): JHL6340 USB 3.1 xHCI (USB bus 3 [2-port USB 2.0] and bus 4 [2-port USB 3.1], IOMMU group 15)
- **USB-only wake (2026-11-24 – 2026-11-29):** Plugging a plain USB device (`1546:01a9` u-blox) into the Type-C port woke the switch and xHCI (`39:00.0`) without exposing the NHI on bus `03`.
- **Thunderbolt security and DMA protection:** When awake, `/sys/bus/thunderbolt/devices/domain0` reports **`security: user`** (Thunderbolt Security Level 1 / SL1 — User Authorization), BootACL `0/16` free, and host router `0-0` (`Intel Corporation` `NUC7i5BN`, Generation `3`). Intel VT-d (`dmar0`/`dmar1`) is active. **Practical requirement:** any Thunderbolt PCIe enclosure plugged into this host will not expose its tunneled PCIe endpoint until explicitly authorized via `boltctl authorize` / `boltctl enroll` (or BIOS Thunderbolt security changed to SL0 / None).
- **Bridge windows:** Legacy I/O allocation fails on the switch (`[io size 0x2000]: can't assign; no space`) because `00:1c.0` has a 4 KiB I/O window (`0x2000–0x2fff`). Modern Intel PCIe NICs (I210/I225/I226/E810) are MMIO devices and fit easily inside `02:01.0`'s 351 MiB MMIO + 544 MiB prefetchable windows.
- **PCIe PTM capability (confirmed absent via `sudo lspci -vv`):** Although `CONFIG_PCIE_PTM=y` is enabled in this kernel, privileged `lspci -vv` shows that root port `00:1c.0` (`8086:9d10`, rev `f1`) exposes only `[100] AER`, `[140] ACS`, and `[220] Secondary PCI Express`—**no Precision Time Measurement (PTM) extended capability**. None of the other Sunrise Point-LP root ports (`00:1c.5`, `00:1c.7`, `00:1d.0`) implements PTM either. Therefore, no add-in PCIe NIC on this machine can use hardware PCIe PTM (`PTP_SYS_OFFSET_PRECISE`); host PHC-to-TSC synchronization will use software PCIe reads (`PTP_SYS_OFFSET_EXTENDED`). (Note: `00:1c.0` also has ASPM disabled and `MaxPayload 128 bytes`.)

**Published.** The NUC7i7BNH product brief lists 40 Gb/s Thunderbolt 3 (PCIe x4), USB 3.1 Gen 2, and DisplayPort 1.2 on the Type-C connector. A Thunderbolt 3/4 cable (not a USB-only charge/data cable) is required to carry tunneled PCIe.

**Measured 2026-12-03.** The `igb`, `igc`, and `ice` drivers are installed for kernel `6.8.0-151-generic` (`CONFIG_IGB=m`, `CONFIG_IGC=m`, `CONFIG_ICE=m`, `CONFIG_ICE_HWTS=y`) and are not currently loaded.

## How the GNSS PPS wire works on an add-in card

**Published.** A GNSS receiver that exposes its hardware 1PPS/`TIMEPULSE` pin (header, pad, or coax — unlike the USB-only u-blox 7 currently on `/dev/ttyACM0`) feeds that edge into a card input pin (SDP, SMA, or U.FL). The card's PTP Hardware Clock (PHC) latches the edge directly in hardware, unaffected by Thunderbolt tunnel latency. Transferring that timestamp to the host and steering the CPU clock (`ts2phc` / `phc2sys` / `chrony`) is a separate software PCIe transaction (`PTP_SYS_OFFSET_EXTENDED`), because this host's root ports lack PCIe PTM (`PTP_SYS_OFFSET_PRECISE` is not available to add-in cards).

This host's onboard I219-V cross-timestamp (`e1000e_phc_getcrosststamp`, [interfaces.md](interfaces.md)) latches only the PCH MAC (`ptp0`) against ART and does not apply to an add-in card.

**Voltage levels:** Intel I210/I225/I226 SDP inputs are **3.3 V**. A 5 V GNSS PPS output must be level-shifted down to 3.3 V before reaching an SDP pin; a 3.3 V GNSS module pulse matches directly.

## Cards

### Intel Ethernet Server Adapter I210-T1 (`igb`)

**Published.** Order codes `I210T1` / `I210T1BLK`. PCIe 2.1 x1 (2.5 GT/s), single RJ-45, ships with both low-profile and full-height brackets, 1 W TDP, Intel RCP ~$48–$49. Controller datasheet (order 333016) provides four 3.3 V SDP pins (SDP0 lead 63, SDP1 lead 61, SDP2 lead 62, SDP3 lead 60) with IEEE 1588 auxiliary timestamping (input) and synchronized periodic output. Linux driver `igb` exposes external timestamping and periodic output via PTP. Does **not** support PCIe PTM (host sync uses `PTP_SYS_OFFSET_EXTENDED`).

**Published by users who have wired retail cards (not verified on a card here).** Retail Intel I210-T1 boards carry a populated 2×3 male 0.1-inch (2.54 mm) header that accepts Dupont female leads without soldering:
- James Clark's guide ([pps-nic.md](https://github.com/jclark/pc-ptp-ntp-guide/blob/main/pps-nic.md)) and Richard Cochran's notes ([linuxptp i210-rework](https://linuxptp.sourceforge.net/i210-rework/i210-rework.html)) identify pin 2 as `SDP0`, pin 3 as `GND`, and pin 4 as `SDP1`.
- A November 2026 continuity/timestamp check of a retail card ([thinkoutsidethebob.com](https://thinkoutsidethebob.com/blog/measuring-the-i210-t1-sdp-header/)) confirmed pin 1 `GND`, pin 2 `SDP0`, pin 3 `GND`, pin 4 `SDP1`, pin 5 a 1 kΩ resistor to ground, and pin 6 flash data input, with `SDP2`/`SDP3` on unpopulated pads beside the header.
- Clark's guide uses a ready-made SMA-male to Dupont-female RG316 pigtail (center conductor to SDP0/SDP1, shield to GND) for a 3.3 V PPS, fitting inside a single-slot chassis like the Echo Express SEL without needing a second bracket opening. OEM/clone I210 boards (~$18+) exist; matching silkscreen does not guarantee identical header wiring, so continuity should be verified before connecting a signal.

Electrically PCIe x1; a x1 card normally links down inside an x4/x8/x16 PCIe slot. Not tested behind this NUC's JHL6340 tunnel.

### Intel I225-T1, as shipped (`igc`)

**Published.** PCIe 3.1 x1, 2.5 GbE. Stock retail I225-T1 cards route SDP pins to unpopulated solder pads rather than a 0.1-inch header, so a GNSS pulse requires soldering. Intel support article [000091378](https://www.intel.com/content/www/us/en/support/articles/000091378/ethernet-products/gigabit-ethernet-controllers-up-to-2-5gbe.html) states stock I225-T1 SDP pins cannot drive a 1PPS *output*; an Intel community report ([thread](https://community.intel.com/t5/Ethernet-Products/i225-Enable-1-PPS-output-from-SDP-pins/m-p/1619761), July 2024) reports 1PPS *input* on SDP0 working with `igc` and `ts2phc`.

Stock M.2 I225-V/I226-V modules (e.g., StarTech `MR12GI-NETWORK-CARD` and generic A+E / B+M sticks) expose IEEE 1588 packet timestamping but ship without an SDP header. Nexedi's open M.2 I225 design ([m2-adapters](https://lab.nexedi.com/nexedi/m2-adapters/-/blob/master/README.md)) adds a U.FL (intended as PPS output, rev 2024-07 marked non-working, followed by rev 2024-11) and is not a stocked retail product.

### Timebeat I226-T1 with SDP headers (`igc`)

**Published listing (2026-11-30).** Timebeat lists an I226-T1 fitted with SDP headers and a U.FL breakout (~$180, marked sold out on 2026-11-30; [store listing](https://store.timebeat.app/products/intel-i225-t1-with-sdp-headers-and-a-u-fl-breakout-board)), with U.FL index 0 wired for PPS input ([guide](https://community.timebeat.app/timebeat-sync-software-guides-ijbrdkl6/post/pps-in-out-using-an-intel-i226-and-a-timebeat-pps-breakout-board-RxB9yrymRcXfo89)). Although the I226 supports PCIe PTM (`PTP_SYS_OFFSET_PRECISE`), privileged `lspci -vv` confirms that this NUC's Sunrise Point-LP root ports have **no PTM capability**, so that feature is unavailable on this host; the card falls back to `PTP_SYS_OFFSET_EXTENDED`, offering no host-cross-timestamping advantage over the much cheaper I210-T1. Not tested here.

### Intel E810-XXVDA4T (`ice`)

**Published.** Full-height, half-length (6.58 × 4.37 in) quad-SFP28 25 GbE timing adapter (User Guide 646265, rev 1.7; RCP ~$869–$1120; 19.3 W typical / 24.9 W max). Host interface specified as PCIe 3.0 x16 or PCIe 4.0 x8/x16 on an x16 connector. Faceplate carries two SMA connectors (each configurable as 1PPS or 10 MHz input or output) plus two internal U.FL connectors; `E810-XXV-DA4TGG1` also integrates a GNSS receiver with an SMB antenna port. Does not fit low-profile enclosures (despite occasional incorrect reseller listings), and operation in a 4-lane Gen3 Thunderbolt tunnel is outside Intel's specified x8/x16 host link and untested here.

## Enclosures

### Sonnet Echo Express SEL

**Published.** Part `ECHO-EXP-SEL-T3` ([tech specs](https://www.sonnettech.com/product/echo-express-sel-tb3/techspecs.html), [overview](https://www.sonnettech.com/product/echo-express-sel-tb3/overview.html)). One x8 mechanical / x4 electrical PCIe 3.1 slot for a single low-profile, half-length (≤6.6 in) single-width card; 60 W PSU; two Thunderbolt ports (15 W downstream); 4 × 8.25 × 2.8 in chassis. Current Sonnet specs list Linux kernel 6.6+ on TB5/TB4/USB4 hosts; older reseller copies list TB3 with Linux 5.0+.

**Not tried here.** Matches the I210-T1 (and Timebeat I226-T1) mechanical/electrical envelope; does not fit full-height cards like the E810-XXVDA4T. Untested on this Alpine Ridge host (remember `boltctl` authorization under `security: user`).

### OWC Mercury Helios 3S

**Published.** SKU `OWCHELIOS3S` ([manual](https://eshop.macsales.com/manuals/mercury-helios-3s-assembly-manual-user-guide), [spec](https://www.owcasia.com.tw/expansion/owc-mercury-helios-3s)). Thunderbolt 3 enclosure with one x16 mechanical / PCIe 3.0 x4 electrical slot for one half-length, full-height, single- or double-width non-GPU card ≤75 W; two TB3 ports (85 W / 15 W) + DisplayPort 1.4. Manual excludes cards requiring ≥8 PCIe lanes and lists Mac/Windows hosts only (Linux unmentioned).

**Not tried here.** Fits an I210-T1 mechanically; an E810-XXVDA4T fits the physical dimensions and 75 W budget but conflicts with OWC's ≥8-lane exclusion. Untested on this host.

### Razer Core X

**Published.** Model `RC21-0131`. Thunderbolt 3 eGPU chassis (650 W PSU, up to 100 W host PD, x16 slot, ~330 × 160 × 60 mm clearance). The 2017 NUC7i7BNH brief names external graphics on the TB3 port; a May 2017 Hermitage Akihabara retail note mentioned Razer Core support (retail anecdote, not an Intel compatibility matrix). Oversized for a 1 W NIC. Not tested here.

### OwlTree JHL6340 open eGPU dock

**Published listing (2026-11-30).** Amazon ASIN `B0FGJLL4L1` ($95.99; [listing](https://www.amazon.com/dp/B0FGJLL4L1)). Bare open board (7 oz, no chassis, no PSU, no bracket screw retainer) using a JHL6340 controller with a mechanical x16 (4-lane Gen3 electrical) slot, TB4 cable, and 24-pin jumper; requires external 12 V supply (CPU 4+4, Molex, 12 V USB PD, or DC5521 barrel). Lists TB3/TB4/USB4 including Linux. Flagged "frequently returned" on Amazon (reviews discuss GPUs tipping the bare board). Electrically covers a 1 W I210-T1 on paper; untested here.

## NVMe enclosures and open JHL6340 boards

An M.2 M-key NVMe socket carries PCIe lanes, so enclosure behavior depends entirely on the bridge chip:

- **USB-to-NVMe bridges (RTL9210, JMS583, ASM2362):** Terminate PCIe inside the enclosure and present USB mass storage to the host. Useless for attaching a PCIe NIC or PPS input.
- **Thunderbolt 3 NVMe enclosures (JHL6240 x2, e.g. OWC Envoy Express `OWCTB3ENVXP00`; or JHL6340 x4):** Tunnel PCIe to the M.2 M-key socket. However:
  1. Enclosure firmware is typically written for NVMe storage and may refuse or fail to enumerate non-storage PCIe classes.
  2. This host's `security: user` (SL1) policy requires explicit `boltctl` authorization.
  3. No stocked M.2 Ethernet card brings an SDP/PPS pin out to a header (stock M.2 I225/I226 cards omit the header), and adapting an M.2 slot out to a full PCIe x1 I210-T1 requires an external riser outside the enclosure.
- **Antmicro open board:** [antmicro/thunderbolt-pcie-adapter](https://github.com/antmicro/thunderbolt-pcie-adapter) (Apache-2.0) uses a JHL6340 to break out a PCIe x4 slot with an onboard 12 V boost converter; design files only, not a stocked retail chassis.

## Telling chrony about the pulse

**Published, not tried here.** The `igb` driver captures both edges on an I210, so give chrony the pulse width and it will ignore the trailing edge:

```text
refclock PHC /dev/ptp1:extpps:pin=0 width 0.1 poll 2
```

Check the `ptp` number once the card is installed. `ptp0` is the onboard `eno1`.

A card like this would also measure the [headset jack](../jack-ppsd/README.md)'s unknown fixed delay, if both took the same pulse.

## Summary comparison

| Enclosure | Slot / Link | Matching GNSS PPS card | Untested / Caveats on this NUC |
|---|---|---|---|
| Sonnet Echo Express SEL | x8 mech / x4 elec, low-profile ≤6.6 in | **I210-T1** (2×3 header, 3.3 V SDP0/SDP1) or Timebeat I226-T1 (U.FL) | Alpine Ridge TB3 host + Linux 6.8; requires `boltctl` auth (`security: user`); host root port lacks PTM so I226 uses `PTP_SYS_OFFSET_EXTENDED` |
| OWC Mercury Helios 3S | x16 mech / x4 elec, full-height half-length | **I210-T1**; E810-XXVDA4T fits size/power but conflicts with OWC ≥8-lane rule | Linux absent from OWC host list; requires `boltctl` auth |
| Razer Core X | x16 full-length eGPU, 650 W | I210-T1 or E810-XXVDA4T fit physically | Oversized eGPU chassis; untested on this host |
| OwlTree JHL6340 dock (`B0FGJLL4L1`) | Open board, x16 mech / x4 elec, JHL6340 (~$96, no PSU) | **I210-T1** (no bracket retainer on board) | Bare GPU dock, frequently returned; untested with NICs or on this host |
| TB3 NVMe enclosure (JHL6240/JHL6340) | M.2 M-key, PCIe x2 or x4 | None stocked (M.2 I225/I226 lack SDP header) | Firmware may only allow NVMe; USB-bridge enclosures hide PCIe completely |

The cleanest paper match for a wired GNSS 1PPS input without board soldering is an **Intel I210-T1** (3.3 V PPS into SDP0/GND on its populated 2×3 header) in a **Thunderbolt 3 PCIe enclosure** (such as the Echo Express SEL), authorized via `boltctl` under `security: user`. None of these combinations has been built or measured on this machine.
