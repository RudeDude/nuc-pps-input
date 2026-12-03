# HDMI and DisplayPort I2C: a pulse, or a DS3231

Analysis of what the rear HDMI 2.0 jack and the rear USB Type-C DisplayPort 1.2 output can and cannot do with I2C on this NUC7i7BNH, covering two ideas: (1) capturing a PPS edge and (2) attaching a DS3231 temperature-compensated RTC (`0x68`). Neither has been built or timed on this machine.

Statements are labeled by provenance:

- **Measured here.** Verified from sysfs and the kernel log on 2026-12-03. Full adapter list is in [interfaces.md](interfaces.md); connector pins are in [connectors.md](connectors.md).
- **Published.** Intel/HDMI/DisplayPort/Analog Devices specifications and Linux `i915` source.
- **Not tried here.** No display, breakout, or I2C device was attached, and no I2C address scan was run.

## What this board actually exposes (LSPCON architecture)

**Measured 2026-12-03.** `i915` on Iris Plus Graphics 650 (`00:02.0`) exposes three DRM connectors—all disconnected and disabled—and five GPU-backed I2C adapters (`i2c-1` through `i2c-5`, mode `crw-rw---- root:i2c`; `i2c-0` is the PCH SMBus for DDR4 SPD and is not on the display jacks):

| Adapter | Name | DRM Connector `ddc` Link | DDI Port |
|---|---|---|---|
| `i2c-1` | `i915 gmbus dpc` | `card0-HDMI-A-1` | DDI C (GMBUS) |
| `i2c-2` | `i915 gmbus dpb` | None | DDI B (GMBUS) |
| `i2c-3` | `i915 gmbus dpd` | None | DDI D (GMBUS, unused) |
| `i2c-4` | `AUX B/DDI B/PHY B` | `card0-DP-1` | DDI B (DisplayPort AUX) |
| `i2c-5` | `AUX C/DDI C/PHY C` | `card0-DP-2` | DDI C (DisplayPort AUX) |

Notice the asymmetry directly visible in sysfs:
- **DDI B** has **only** a DisplayPort connector (`card0-DP-1`, `AUX B`, `i2c-4`) and **no** `HDMI-A` connector.
- **DDI C** has **both** a DisplayPort connector (`card0-DP-2`, `AUX C`, `i2c-5`) **and** `card0-HDMI-A-1` (`gmbus dpc`, `i2c-1`).

**Published (Kaby Lake-U + NUC7i7BNB LSPCON + Linux `i915`).** Intel 7th-generation Kaby Lake-U processors do not natively output HDMI 2.0 (native DDI HDMI tops out at HDMI 1.4). To deliver the rear HDMI 2.0 jack (4096×2160 @ 60 Hz, TPS section 1.5.1.3), the NUC7i5BNB/NUC7i7BNB places an onboard **MegaChips MCDP2800 LSPCON** (Level Shifter / Protocol Converter) between CPU **DDI B** and the rear HDMI Type-A receptacle. In Linux `i915` (`drivers/gpu/drm/i915/display/intel_ddi.c`), when the Video BIOS Table (VBT) declares an LSPCON on a DDI port (`intel_bios_is_lspcon_present`), `i915` explicitly sets `init_hdmi = false` and creates only a DP connector (`card0-DP-1`), talking to the MCDP2800 and downstream HDMI DDC over **DisplayPort AUX (`i2c-4`, I2C-over-AUX)**.

Meanwhile, **DDI C** feeds DisplayPort 1.2 into the Alpine Ridge JHL6340 controller for the rear **USB Type-C** port. Because VBT marks DDI C as dual-mode (`DP++`), `i915` registers both `card0-DP-2` (`i2c-5`) and `card0-HDMI-A-1` (`i2c-1`, `gmbus dpc`), even though there is no second physical HDMI receptacle on the board and Alpine Ridge routes DisplayPort rather than raw GMBUS pins. (Reading `/sys/kernel/debug/dri/0/i915_vbt` directly to confirm VBT flags requires root and was not done; attaching an HDMI monitor to confirm it appears on `card0-DP-1` was also not done.)

**Why this matters:** Earlier notes in this repo assumed the rear HDMI jack's DDC pins 15/16 were wired directly to `i2c-1` (`i915 gmbus dpc`). On this board's LSPCON architecture, **`i2c-1` (`gmbus dpc`) is not the rear HDMI 2.0 jack.** The rear HDMI jack sits behind the MCDP2800 LSPCON on DDI B (`card0-DP-1` / `i2c-4`).

## Electrical bus differences: HDMI DDC vs. DisplayPort AUX

**Published, HDMI DDC.** At the physical Type-A HDMI jack, pins 15 (`SCL`) and 16 (`SDA`) are Standard-mode 100 kHz open-drain I2C (10 µs/bit), pulled up to +5 V (4.8–5.3 V) through 1.5–2.0 kΩ resistors. Pin 17 is DDC/CEC ground, pin 18 supplies +5 V (≥55 mA source capability; sink draw ≤50 mA unpowered, ≤10 mA powered), pin 19 is hot-plug detect (HPD), and pin 13 is CEC (~2.4 ms/bit, also on internal CEC header pin 4). Standard HDMI DDC 7-bit addresses are `0x50` (EDID), `0x30` (E-DDC segment), `0x3A` (HDCP), `0x54` (SCDC on HDMI 2.0), and `0x37` (DDC/CI).

**Published, DisplayPort AUX and LSPCON bridging.** DisplayPort AUX is a 1 Mbit/s differential Manchester-coded half-duplex channel (riding the SBU pins on USB Type-C in DP Alt Mode), **not** an open-drain SCL/SDA pair. Linux exposes AUX channels as I2C adapters (`i2c-4`, `i2c-5`) using the DP I2C-over-AUX protocol. On the rear HDMI 2.0 port, the onboard MCDP2800 LSPCON translates between DDI B's AUX channel (`i2c-4`) and the physical 5 V HDMI DDC pins 15/16 in Protocol Converter (PCON) mode. (Whether the board also wires `gmbus dpb` / `i2c-2` through the MCDP2800 in Level Shifter mode is undocumented in the TPS and unverified here.)

## Why neither jack provides a PPS edge

**Published and measured.**

1. **No hardware edge latch:** An I2C or I2C-over-AUX transfer is a multi-byte polled/interrupt transaction (at 100 kHz DDC, 10 µs/bit plus framing, ACK, LSPCON bridging, and GPU interrupt latency on shared `i915` MSI IRQ 140, 5,084 counts). Software only learns when a bus transaction completes, never the exact arrival time of an external edge.
2. **External latch + I2C readout is not kernel PPS:** A microcontroller or RTC that latches a pulse on its own pin and reports a timestamp over I2C delivers a delayed time report subject to bus transfer and scheduling jitter, not a Linux PPS edge.
3. **DS3231 `INT#/SQW` has no landing:** Even if a DS3231 is wired to HDMI DDC, its open-drain 1 Hz square-wave/interrupt pin has nowhere to land on an HDMI or DisplayPort jack that the kernel timestamps.
4. **HPD (pin 19):** Treated by the LSPCON and `i915` as display connect/disconnect detection, not a timestamp channel.
5. **CEC (pin 13 / internal header pin 4):** ~2.4 ms/bit open-drain control bus. Although `cec` is loaded by `i915`/`drm_display_helper` (`CONFIG_DRM_DP_CEC=y`), no `/dev/cec*` node exists while disconnected, and 2.4 ms/bit is far too slow for precision PPS.
6. **Sync signals:** Neither HDMI nor DisplayPort has an HSYNC/VSYNC pin (sync is embedded inside TMDS / DP main-link framing), and both ports are outputs with no genlock input.

## Attaching a DS3231 RTC (`0x68`) on the rear HDMI jack

**Published (DS3231 specs).** The Analog Devices DS3231 is an I2C TCXO real-time clock at fixed 7-bit address `0x68`, VCC 2.3–5.5 V, I2C up to 400 kHz, accuracy ±2 ppm (0 °C to +40 °C; ≈0.17 s/day drift) and ±3.5 ppm (−40 °C to +85 °C), typical first-year aging ±1 ppm. Address `0x68` does not collide with standard HDMI sink addresses (`0x30`, `0x37`, `0x3A`, `0x50`, `0x54`). Linux supports it via `rtc-ds1307` (`CONFIG_RTC_DRV_DS1307=m`, installed as `rtc-ds1307.ko.zst`), which creates an additional `/dev/rtcN` (with no alarm IRQ because `INT#/SQW` is unwired) and **no** PPS device.

**Electrical notes (if wired to HDMI pins 15–18).** HDMI pin 18 (+5 V) is within the DS3231's 2.3–5.5 V VCC range and matches the 5 V HDMI DDC pull-ups (1.5–2.0 kΩ). Breakout modules with onboard 3.3 V regulators and 3.3 V pull-up resistors should either have their pull-ups removed (and be run at 5 V if bare DS3231) or use a 5 V↔3.3 V I2C level translator; total draw must remain within the HDMI pin 18 sink budget (≤50 mA / ≤10 mA powered).

**Critical NUC7i7BNH LSPCON caveat (not tried here).** Because the rear HDMI 2.0 jack sits behind the onboard **MegaChips MCDP2800 LSPCON** rather than a raw native GMBUS port:
- Binding `ds3231 0x68` on `i2c-1` (`gmbus dpc`) will **not** reach the rear HDMI jack.
- Reaching HDMI pins 15/16 requires going through the MCDP2800 via **`i2c-4` (`AUX B`)** (in PCON mode) — or potentially `i2c-2` (`gmbus dpb`) only if the LSPCON is switched to Level Shifter mode and wired to `dpb`.
- Active LSPCON / DP-to-HDMI bridges frequently filter or intercept non-standard I2C-over-AUX slave addresses (and may reserve internal control addresses—including addresses like `0x68` or `0x40` depending on bridge firmware—or sleep/refuse DDC forwarding when HPD pin 19 is low). Whether the NUC7i7BNB's MCDP2800 firmware forwards arbitrary I2C traffic at `0x68`, and whether it responds with HPD unasserted, is **untested and not guaranteed**.

Even if it worked, a DS3231 on DDC would only provide a ±2 ppm `/dev/rtcN` read over a 100 kHz bus (better holdover than the PCH CMOS RTC's ±13 min/yr, but still not a PPS input).

## DisplayPort on Type-C (`i2c-5` / `card0-DP-2`)

**Published and not tried.** A bare DS3231 cannot connect directly to the Type-C DisplayPort AUX differential pair (`i2c-5`). An active USB-C/DP-to-HDMI adapter introduces an external AUX-to-DDC bridge that typically forwards only EDID (`0x50`/`0x30`) and cannot be assumed to pass `0x68`.

## Breakout hardware (published listings, 2026-11-30)

No stocked product ships as an HDMI plug with a DS3231 pre-wired. Breakout options for reaching physical HDMI pins 15–18 (none attached or tested here; all remain subject to the MCDP2800 LSPCON caveat above and leave `INT#/SQW` unwired):

- **HDMI plug breakouts (all pins, mate directly with the NUC's female Type-A jack):**
  - [Adafruit 3119](https://www.adafruit.com/product/3119): Male HDMI plug to solder pads ($3.50).
  - [Adafruit 3118](https://www.adafruit.com/product/3118): Male HDMI plug to screw terminals ($7.50).
  - ([Adafruit 3121](https://www.adafruit.com/product/3121) $3.50 and [3120](https://www.adafruit.com/product/3120) $5.95 are female receptacles requiring an extra HDMI cable.)
- **Dedicated DDC analyzer cables (SCL/SDA/GND only, no +5 V pin 18):**
  - [Total Phase TP240710](https://thedebugstore.com/products/total-phase-tp240710-hdmi-ddc-breakout-cable): HDMI male-to-male cable with 5×2 header breaking out pin 15 `SCL`, pin 16 `SDA`, and pin 17 `GND` (omits pin 18 +5 V and pin 19 HPD; built for Beagle/Aardvark analyzers—do not attach a second I2C master while `i915` owns the bus).
  - [Total Phase TP240810](https://www.totalphase.com/products/video-dvi/): DVI equivalent ($75 on Total Phase's catalog page; $143 ex VAT on Debug Store's protocol page), requires a DVI-to-HDMI adapter.
- **EDID EEPROM boards / other:**
  - [7Semi BO-10207](https://7semi.com/dvi-adapter-board-with-24lc02b-eeprom-hdmi-dvi-breakout-with-i-c-edid-support/) (~$2.45–$2.66): carries a 24LC02B (`0x50`) and breaks out SDA/SCL/+V/GND (listings conflict on DVI-D vs. HDMI female connector).
  - [Leo Bodnar HDMI-to-SMA](https://www.leobodnar.com/shop/index.php?main_page=product_info&cPath=125_126&products_id=310): Obsolete ($93.58), oscilloscope lane tool.
  - [wlcx/hdmi2c](https://github.com/wlcx/hdmi2c): Open ESP32 I2C master design (conflicts with NUC as bus master; not sold assembled).

## Conclusion

Neither the rear HDMI 2.0 jack nor the Type-C DisplayPort output provides a hardware PPS input. Because the rear HDMI 2.0 jack is routed through an onboard MegaChips MCDP2800 LSPCON on DDI B (`card0-DP-1` / `i2c-4`) rather than directly to `i2c-1` (`gmbus dpc`), even adding a DS3231 RTC (`0x68`) over HDMI DDC is unverified and at risk of being blocked by the LSPCON bridge. For a real hardware-latched GNSS PPS input, use a Thunderbolt 3 PCIe NIC with an SDP/SMA input as documented in [thunderbolt-ptp-pps.md](thunderbolt-ptp-pps.md).
