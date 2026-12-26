# Plan review, 2026-12-26

Reviewed at commit `630a6dc` against Linux 6.8 source, chrony 4.5 and 4.8 source, the Intel TPS (J59951-010) and vendor datasheets. Nothing here was run on the NUC. Evidence is marked:

- **Tested**: compiled or run off-host.
- **Source**: read directly in code or a datasheet.
- **Inferred**: follows from the source, but needs the hardware to confirm. The matching stage in [PLAN.md](PLAN.md) is named.

## Errors that would break a build or give wrong time

### 1. The DMIC daemon's chrony sample has the wrong sign
`dmic-pps.md`, "Feeding chrony via SOCK". **Tested.**

The plan sends `offset = round(T_edge) - T_edge` with `pulse = 1`. For pulses, chrony passes this field to `RCL_AddPulse()` as the fraction of the second and negates it. With a simulated clock 2.000 ms fast on chrony 4.5:

| Sample sent | chrony's logged offset |
|---|---|
| Full sample (`pulse=0`), reference | -2.000 ms |
| Plan's formula, `pulse=1` | **+2.000 ms** |
| `T_edge - floor(T_edge)`, `pulse=1` | -2.000 ms |

chrony would steer away from the pulse. **Fix:** send `T_edge - floor(T_edge)`. The same applies to any other SOCK daemon in the README, including the Ethernet injector. The relevant line is unchanged in 4.8.

### 2. The DMIC time mapping uses a value that is not latched in hardware
`dmic-pps.md`, "Mapping sample index". **Source.**

The plan says `T_sys` and `N_hw` are latched together. They are not. `snd_pcm_update_hw_ptr0()` reads the DMA position first, then separately takes the cross-timestamp. What the controller latches together is `T_sys` and `T_aud`, the link position.

**Fix:** drop `avail` and `delay` from the calculation and use:

```text
T_edge = T_sys + (N_edge / fs - T_aud) + constant
```

Two related corrections:
- `report_delay = 1` is ignored on the `LINK_SYNCHRONIZED` path in `azx_get_time_info()`.
- `report.valid == 1` proves nothing, because the core sets it for any explicit request. Only `actual_type == LINK_SYNCHRONIZED` counts.

The feature also depends on the controller exposing its processing-pipe capability (`bus->ppcap`), not only on ART. Stage 1 tests it.

### 3. The microSD option cannot work as described
`README.md` options table. **Source.**

- A microSD card has eight contacts and none is card-detect. `CD` in TPS Table 24 is a switch in the socket, so a passive breakout cannot drive it.
- Linux declares this reader `MMC_CAP2_NO_SDIO`, and the driver's interrupt bits include no SDIO interrupt. That leaves `DAT1` without a known interrupt path.

**Fix:** remove the row, or relabel it as soldering to the socket's CD pad inside the case. "Zero NUC mods" is wrong either way.

### 4. The CIR interrupt handler does not compile and looks for the wrong bit
`cir-pps.md`, top-half ISR. **Tested** (compile) and **Source** (bits).

- `pps_sub_ts()` takes a `struct timespec64`, not `struct pps_ktime`. The snippet fails against `6.8.0-151-generic` headers. `pps_sub_ts(&ts, ns_to_timespec64(fill_ns))` builds.
- `ite_decode_bytes()` answers the plan's open question: samples are **LSB first**, and a mark (IR present) is a **0** bit. The sketch skips `0x00` bytes and searches for a 1, so it finds the end of the pulse.

### 5. The CIR handler never idles the receiver
`cir-pps.md` and `kernel-modules.md`. **Source** for the driver's behavior, **Inferred** for the rate. Stage 2.

After a mark, the receiver streams samples, including spaces, until the driver writes `RXACT`. The sketch never does. At a 1-byte threshold that is about **14,400 interrupts per second, continuously**.

**Fix:** call the `idle_rx` operation once the pulse has ended. Use a 1 ms pulse: 100 ms would cost about 1,440 interrupts each second.

If sampling starts on the edge, as the driver's register names suggest, the first byte always begins with the mark. The bit search then reduces to subtracting a fixed 8 samples.

### 6. The CIR sample rate cannot be raised with `sample_period`
`cir-pps.md` and `kernel-modules.md`. **Source.**

The driver never writes `sample_period` to hardware; it only scales reported durations. The baud divisor is fixed at 1, already the minimum. Setting 4340 or 2170 would just make the arithmetic wrong. Treat 8.68 µs as fixed.

### 7. `lock GPS0` would discard every pulse today
`cir-pps.md` and `dmic-pps.md`, production lines. **Source.**

`timekeeping.md` shows `GPS0` with reach 0. chrony drops a locked pulse when the lock source has no recent sample. Leave out `lock` while the LAN server is healthy, or repair `GPS0` first. If the NEO-M9N replaces the u-blox 7, check gpsd's device path too.

### 8. FT232H polarity is reversed
`README.md` and `kernel-modules.md`. **Inferred** from the active-low `DCD#` pin.

A rising 3.3 V pulse on `DCD#` should appear as a **clear** event. Use `refclock PPS /dev/pps0:clear`, or invert the pulse. Otherwise chrony times the trailing edge, off by the pulse width.

The latency timer is not a concern here: FTDI documents that a status-line change returns data at once.

### 9. I210 captures both edges
`thunderbolt-ptp-pps.md` (omission). **Source.**

The `igb` driver rejects strict requests for a single edge on this chip. Tell chrony the pulse width so it can discard the trailing edge:

```text
refclock PHC /dev/ptp1:extpps:pin=0 width 0.1 poll 2
```

`ptp1` is an assumption; check the number once the card is installed.

### 10. `phc2sys` and `chronyd` would fight over the clock
`README.md` LAN PTP row, `possibilities.md`, `kernel-modules.md`. **Source.**

Both steer the system clock by default. With chronyd running, let `ptp4l` steer `ptp0` and read it with `refclock PHC /dev/ptp0`. `ptp4l` and `hwtimestamp *` also each set the timestamp filter on `eno1`, so test them together before relying on either.

## Claims that need softening

| Claim | Where | Problem |
|---|---|---|
| Option B gives ~15-40 µs jitter, ~200 µs delay | `README.md`, `cir-pps.md` | Vishay's TSOP382 datasheet allows an output delay of 7 to 15 carrier cycles, or 184-395 µs at 38 kHz. The NUC's receiver part is unknown. Jitter must be measured. |
| CPU 2 is a dedicated core, away from CPU 0 | `cir-pps.md` | There are only two physical cores. CPU 2 is probably CPU 0's hyperthread sibling, and CPU 0 handles xHCI. Stage 0 checks. |
| Fixed delays can be calibrated against the LAN server | both plans | That server shows ±244 µs error and 76 µs RMS offset. It can show short-term jitter, but it cannot set an offset to a few µs. |
| 33 MHz LPC bus | `cir-pps.md`, `possibilities.md` | Intel's datasheet for the 6th-gen PCH-U/Y gives 24 MHz. |
| `RXFTL` register | several | The driver calls it `FIFOTL`, bits `0x0c` of `C0MSTCR`. The value 0 does mean 1 byte. |
| 513 CIR interrupts show stray triggers | `interfaces.md`, `cir-pps.md` | By the driver's logic, one trigger should stream for 125 ms and raise about 100 interrupts. A rise of 11 in three days does not fit that. Stage 2 will explain it. |
| Audio runs on the codec clock, "not ART" | `kernel-modules.md` | Contradicts `dmic-pps.md`, which has it right. |
| Ethernet injector on a direct link | `README.md` | `eno1` carries the LAN and the Stratum 1 path, so this needs a switch. Receive stamps are in `ptp0` time, not ART. |
| Wi-Fi is soldered, hence no socket table | `connectors.md` | The conclusion is right (NUC Blog's review confirms it), but the TPS calls it an "M.2 2230 Wireless module". Cite the review. |

## An option the repo dismisses too early: the front headset jack

The docs treat the 3.5 mm jack as output only, because that is how the BIOS configured the codec. Two sources suggest the microphone contact is wired:

- TPS Figure 5 lists the jack's sleeve as **"Audio In/MIC"**, and section 1.10 lists a combined headphone and microphone mode.
- Linux already fixes this on another Intel NUC (Skull Canyon) with the same jack pin (`0x21`), by enabling pins `0x19` and `0x1a`. The same fix is used for the ALC283 on Dell machines.

If it works, PPS could enter through a $5 plug **without opening the case**, using the same timing method as the DMIC plan. It is an analog input carrying microphone bias, so it needs a coupling capacitor and attenuator, never a direct 3.3 V connection. Stage 3 tests it with an ordinary phone headset.

## Checked and found correct

- I219-V has no external timestamp input, and its ART cross-timestamp support is conditioned as described.
- The NEO-M9N configuration keys and pulse defaults.
- The DMIC injector logic: divide-by-two gives 50% density on both channels.
- The Option A MOSFET stage and the 555 frequency.
- `pps_ldisc` responds to **DCD only**. My earlier chat advice to wire PPS to CTS was wrong; the repo is right.

## Suggested order

1. Tune the existing LAN path (free, stage 4).
2. Headset jack, if stages 1 and 3 pass.
3. DMIC header, if stage 1 passes and stage 3 fails.
4. I210-T1 over Thunderbolt, if you need hardware-latched edges or the audio route fails.
5. CIR. It has the most custom kernel work and the least certain jitter.

## Sources

- Linux 6.8: [ite-cir.c](https://github.com/torvalds/linux/blob/v6.8/drivers/media/rc/ite-cir.c), [hda_controller.c](https://github.com/torvalds/linux/blob/v6.8/sound/pci/hda/hda_controller.c), [pcm_lib.c](https://github.com/torvalds/linux/blob/v6.8/sound/core/pcm_lib.c), [patch_realtek.c](https://github.com/torvalds/linux/blob/v6.8/sound/pci/hda/patch_realtek.c), [pps_kernel.h](https://github.com/torvalds/linux/blob/v6.8/include/linux/pps_kernel.h), [rtsx_pci_sdmmc.c](https://github.com/torvalds/linux/blob/v6.8/drivers/mmc/host/rtsx_pci_sdmmc.c), [igb_ptp.c](https://github.com/torvalds/linux/blob/v6.8/drivers/net/ethernet/intel/igb/igb_ptp.c)
- chrony 4.5: [refclock.c](https://github.com/mlichvar/chrony/blob/4.5/refclock.c), [refclock_sock.c](https://github.com/mlichvar/chrony/blob/4.5/refclock_sock.c)
- [Intel TPS J59951-010](https://www.intel.com/content/dam/support/us/en/documents/mini-pcs/nuc-kits/NUC7i5BN_NUC7i7BN_TechProdSpec.pdf)
- [Intel PCH-U/Y datasheet](https://www.mouser.com/pdfdocs/6th-gen-core-pch-u-y-io-datasheet-vol-11.pdf)
- [Vishay TSOP382 datasheet](https://www.electrokit.com/upload/product/41004/41004439/tsop382.pdf)
- [FTDI AN232B-04](https://mikrocontroller.net/attachment/287526/AN232B-04_DataLatencyFlow.pdf) and [UM232H datasheet](https://www.mouser.com/datasheet/2/163/DS_UM232H-B-218263.pdf)
- [NUC Blog NUC7i7BNH review](https://nucblog.net/2017/04/kaby-lake-i7-nuc-review/)
