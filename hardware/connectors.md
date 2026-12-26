# Connectors and signals

Source: *Intel NUC Board NUC7i5BNB and Intel NUC Board NUC7i7BNB Technical Product Specification* (TPS), order J59951-008, July 2018. The BIOS identifier in that document is `BNKBL357.86A`, matching this board.

The specification contains board drawings and connector signal tables. It does not publish a GPIO map, a test-point list, a UART pinout, or a schematic. A later public revision, J59951-010 (October 2019), adds mechanical text; the tables below were read from revision 008.

NUC7i7BNH is the tall kit (with 2.5-inch SATA bay) built on board NUC7i7BNB (`AA J31145-xxx`). This machine's board version is `J31145-310`.

## Rear and front panel

Rear (Figure 10): USB Type-C, two USB 3.0 Type-A ports, RJ-45, HDMI Type-A, 12–19 V DC jack (5.5 mm outer / 2.5 mm inner, center positive, 10 A maximum).

Front (Figure 9): power button, 3.5 mm headphone/microphone jack, two USB 3.0 Type-A ports (one charging), consumer-infrared (CIR) sensor. By default Linux uses the 3.5 mm jack as a headphone output only. With a codec setting, its tip and ring become two inputs, and it now carries a PPS signal (see [jack-ppsd](../jack-ppsd/README.md) and [interfaces.md](interfaces.md)).

### Rear Type-C and HDMI 2.0 routing

- **USB Type-C:** Carries USB 3.1 Gen 2 (from the JHL6340 xHCI), DisplayPort 1.2 (tunneled through the JHL6340), and Thunderbolt 3 (PCIe Gen3 x4 tunnel via root port `00:1c.0`).
- **HDMI Type-A:** Specified as an HDMI 2.0 source up to 4096×2160 at 60 Hz (section 1.5.1.3). Because 7th-generation Kaby Lake-U integrated graphics do not natively output HDMI 2.0 (native DDI HDMI tops out at HDMI 1.4), the NUC7i5BNB/NUC7i7BNB routes an internal DisplayPort DDI through an onboard **LSPCON (Level Shifter / Protocol Converter, MegaChips MCDP2800)** to drive the rear HDMI 2.0 receptacle. A Type-A plug has no separate HSYNC or VSYNC pin (sync is encoded inside the TMDS stream); its single-ended pins are CEC (13), utility/HEAC (14), DDC clock/data (15, 16), DDC/CEC ground (17), +5 V source power (18), and hot-plug detect (19). CEC is also brought to the internal CEC header below. Implications for I2C and pulses are in [hdmi-dp-i2c.md](hdmi-dp-i2c.md) and [possibilities.md](possibilities.md).

### LAN RJ-45

The RJ-45 jack has two integrated LEDs for link and activity (Table 9, section 1.11.3), driven by the I219-V PHY. Section 1.11.1 lists IEEE 1588 on the I219-V as a controller feature; that is the packet hardware timestamping path documented in [interfaces.md](interfaces.md), not an external PPS pin.

## Internal headers

Top side (Table 13): USB Type-C, processor fan header, RTC battery header, thermal solution.

Bottom side (Table 14):

| Item | Connector |
|---|---|
| A | Front panel header, 2.0 mm |
| B | Digital microphone array, 1.25 mm |
| C | Front panel HDD LED ring, 1.25 mm |
| D | Micro SDXC slot |
| E | M.2 key M / B+M, 2242 and 2280 (occupied by NVMe SSD `3c:00.0`) |
| F, G | Two single-port USB 2.0 headers, 1.25 mm |
| H | SATA 6.0 Gb/s (occupied by 1 TB HDD `/dev/sda`) |
| I | SATA power, 1.25 mm |
| J | BIOS security jumper |
| K | HDMI CEC header, 1.25 mm |

The Intel Wireless-AC 8265 module (`3a:00.0`) is **soldered directly onto the motherboard** (non-removable, as the [NUC Blog review](https://nucblog.net/2017/04/kaby-lake-i7-nuc-review/) confirms, although the TPS calls it an "M.2 2230 Wireless module"). One PCH USB 2.0 port (`usb1-port8` / `HS08`, `connect_type=hardwired`) is dedicated to its Bluetooth function (`8087:0a2b`).

No table in the TPS names a signal `GPIO`, `PPS`, `UART`, `TX`, `RX`, `DCD`, `RI`, `CTS`, `DSR`, `RTS`, or `SDP`.

### Front panel header (Table 21)

2.0 mm pitch, 10 positions; pin 10 is keyed (no pin). This is the only 10-position header in the specification. (A teardown video of a 7th-gen BN unit, [youtu.be/rw-TT-ISPEc](https://www.youtube.com/watch?v=rw-TT-ISPEc) at ~1:23, remarks on a 10-pin header looking serial-like; the documented 10-pin header is this front-panel header, not a COM port.)

| Pin | Signal | Specification |
|---|---|---|
| 1 | `HDD_POWER_LED` | Pull-up, 750 Ω to +5 V |
| 2 | `POWER_LED_MAIN` | Output, front-panel LED, main color |
| 3 | `HDD_LED#` | Output, SATA disk activity |
| 4 | `POWER_LED_ALT` | Output, front-panel LED, alternate color |
| 5 | `GROUND` | |
| 6 | `POWER_SWITCH#` | Input; must be held low ≥50 ms; debounced on the board (section 2.2.4.4.4) |
| 7 | `RESET_SWITCH#` | Input; closing it resets the board |
| 8 | `GROUND` | |
| 9 | `+5V_DC` | |
| 10 | Key | No pin |

Pins 6 and 8 are the power switch, handled by the embedded controller (which exposes ACPI power-button and sleep-button input devices).

### CEC header (Table 20)

Aces `50273-0047C-002`, 1.25 mm, 4 circuits:

| Pin | Signal |
|---|---|
| 1 | `5VSTBY` |
| 2 | `GND` |
| 3 | `PWR_SWITCH#` |
| 4 | `HDMI_CEC` |

Pin 3 shares the power-switch function with front-panel pin 6. Pin 4 is HDMI CEC (also on HDMI jack pin 13), described in Table 25 as the control path for an external CEC adapter. CEC is an open-drain single-wire serial bus with a bit time of ~2.4 ms.

### Other signal tables

- **SATA power (Table 15):** Molex `53398-0571`, 5 circuits: `+5 V`, `+5 V`, `+3.3 V`, `GND`, `GND`.
- **Internal USB 2.0 headers (Table 16):** Two Molex `53398-0471` 4-circuit headers: `+5 V DC`, `D−`, `D+`, `GND`. The +5 V pin is fused (500 mA per port, 1 A total).
- **Digital microphone (Table 18):** Aces 4-pin housing: `GND`, `+3V3_DMIC`, `DMIC_CLK`, `DMIC_DAT`.
- **HDD LED ring (Table 19):** Same 4-pin housing: `+5 V standby`, `R`, `G`, `B` (LED outputs; BIOS options in Table 26).
- **M.2 M-key (Table 17):** Standard M.2 SATA/PCIe x4 pinout. Sidebands listed include `SUSCLK` (32 kHz output, 0/3.3 V, pin 68), `PEWAKE#`, `CLKREQ#`, `PERST#`, `DEVSLP` (output), and `DAS/DSS#` / `LED1#`. Pins 40 and 42 (M.2 SMBus clock/data) are marked **N/C**. The boot NVMe SSD (`3c:00.0`) occupies this socket.
- **Micro SD (Table 24):** Card detect, `DAT0–DAT3`, `CLK`, `CMD`, `3.3 V`, `GND`. Wired to the Realtek RTS5229 PCIe reader (`3b:00.0`), not to a Linux-exposed PCH GPIO. Card detect is a switch in the socket, not a card contact, so a plug-in breakout cannot drive it.
- **Processor fan header (Table 27):** Maximum 0.5 A; pin names not tabulated in the TPS.
- **CIR sensor (section 2.2.4.8, Figure 9 item E, Figure 15, Table 3 item J):** Filtered infrared receiver mounted on the bottom front edge of the board for Microsoft CIR (RC-6). No pin names, cable, or header are published. Driven by `ite-cir` (`ITE8708`); see [interfaces.md](interfaces.md).
- **RTC coin cell (section 1.9, Table 2 item C):** CR2032 for CMOS RTC/NVRAM, specified at ±13 minutes/year at 25 °C with 3.3 V standby applied. Not a signal header.

## Clock and data pairs

- **Rear HDMI 2.0 DDC (pins 15 SCL, 16 SDA):** Because the NUC7i7BNB places an onboard MegaChips MCDP2800 LSPCON between CPU DDI B and the rear HDMI 2.0 receptacle, Linux `i915` exposes DDI B only as DisplayPort connector `card0-DP-1` (`AUX B`, `i2c-4`) with no `HDMI-A` connector on DDI B. Meanwhile, `card0-HDMI-A-1` (`i2c-1`, `i915 gmbus dpc`) shares DDI C with `card0-DP-2` (`AUX C`, `i2c-5`), which feeds the Alpine Ridge Type-C DisplayPort path. Consequently, the rear HDMI jack's DDC pins are **not** directly wired to `i2c-1` (`gmbus dpc`); they sit behind the MCDP2800 LSPCON. See [hdmi-dp-i2c.md](hdmi-dp-i2c.md) for details.
- **DDR4 SO-DIMM SPD (Table 3 item S):** Standard 260-pin DDR4 SO-DIMM pins 253 (`SCL`) and 254 (`SDA`) carry the PCH SMBus (`i2c-0`, `00:1f.4`). Both slots are populated on this machine (32 GiB total). The board has no SMBus header, and M.2 pins 40/42 are N/C.
- **Digital microphone (`DMIC_CLK`, `DMIC_DAT`):** 4-pin internal header routed to ALC283 pin widget `0x12`.
- **HDMI CEC:** Single-wire open-drain net shared by HDMI jack pin 13 and internal CEC header pin 4.
- **M.2 `SUSCLK` (pin 68):** 32 kHz output on the occupied NVMe socket.

## Summary

The TPS connector chapter is the complete public list of landing points on the NUC7i7BNB. None of those signals is a PPS input, a UART modem-control pin, or a general-purpose PCH GPIO. The front-panel power switch has a 50 ms hardware debounce, reset resets the board, LED pins are outputs, CEC is a ~2.4 ms/bit control bus, and USB, SATA, M.2, SD, DMIC, and the fan header are dedicated subsystem buses.
