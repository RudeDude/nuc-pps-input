# Time sources on this machine

## Changes since the 2026-12-03 reading

As of 2026-12-26, with kernel 6.8.0-163-generic:

- **A PPS source exists.** The NEO-M9N's pulse enters through the front headset jack. [jack-ppsd](../jack-ppsd/README.md) feeds it to chrony as refclock `JACK`, set to `noselect`: measured, not followed. It has no `/dev/pps*` device, because it uses chrony's SOCK interface.
- **No GNSS receiver is attached over USB.** The NEO-M9N is on the Raspberry Pi. `gpsd` has no devices, and the `GPS0` refclock is no longer in `chrony.conf`.
- **The LAN server is polled faster** (`minpoll 0 maxpoll 2`, every 4 s). The standard deviation chrony reported fell from a median of 14.7 to 10.6 µs, and its 95th percentile from 59.5 to 12.7 µs.
- **The LAN path has limits.** The round trip is about 430 µs, so a constant error up to about 215 µs would not show.
- **Running plain `ptp4l` on the NUC takes hardware receive timestamps away from chrony.** On 2026-12-26 this moved the clock by about 50 µs. Check with `hwstamp_ctl -i eno1`: `rx_filter` should be 1. See [ptp/README.md](../ptp/README.md) for the repair.

The rest of this page is the 2026-12-03 reading.

Verified on 2026-12-03. Package versions: `chrony` `4.5-1ubuntu4.2`, `gpsd` `3.25-3ubuntu3.2`, `linuxptp` `4.0-1ubuntu1.1`, `bolt` `0.9.7-1`. Both `chrony` and `gpsd` services are active; `tsc` is the active kernel clocksource (`constant_tsc`, `nonstop_tsc`, `art`).

## GPS receivers and `gpsd`

On 2026-12-03, a single USB GPS receiver is attached:

| Device node | USB ID | Bus / Speed | Attachment | `gpsd` role |
|---|---|---|---|---|
| `/dev/ttyACM0` | `1546:01a7` (u-blox 7) | Bus 001 port `1-1` (`HS01`), USB 1.10 Full-Speed (12 Mbps) | PCH xHCI (`00:14.0`) | Sole entry in `DEVICES`; feeds `gpsd` SHM 0 (`GPS0`) |

`/etc/default/gpsd` (read 2026-12-03):

```text
#DEVICES="/dev/ttyACM0 /dev/ttyACM1"
DEVICES="/dev/ttyACM0"
START_DAEMON="true"
OPTIONS=""
GPSD_OPTIONS="-n -s 921600"
USBAUTO="true"
```

`1546:01a7` is a VK-162-class u-blox 7 USB dongle. Its USB interface carries only the CDC-ACM serial/NMEA stream; the u-blox module's `TIMEPULSE` pin is not wired to the USB connector. Furthermore, `lsusb -v` shows it is a USB 1.10 Full-Speed (12 Mbps) device whose CDC-ACM status interrupt endpoint (`EP 3 IN`, `0x83`) specifies `bInterval = 255` (255 ms polling interval).

*Historical note (2026-11-24 – 2026-11-29):* A second u-blox GNSS receiver (`1546:01a9`, USB full-speed, `/dev/ttyACM1`) was previously attached to the rear Type-C port via the Alpine Ridge xHCI (`39:00.0`, USB port `3-1`) and fed SHM 2 (`GPS2`). It was unplugged on 2026-11-29 20:55:53, after which `/etc/default/gpsd` and `/etc/chrony/chrony.conf` were updated to comment out `/dev/ttyACM1` and `SHM 2`.

## PPS device state

On 2026-12-03, `/sys/class/pps/` is **empty** and no `/dev/pps*` device node exists. The `pps_ldisc` kernel module remains loaded (refcount `0`). The kernel journal shows `pps pps0: removed` at 2026-12-02 18:54:16 (following many earlier attach/detach cycles of `pps0`/`pps1` as `gpsd` restarted or opened/closed `ttyACM0`/`ttyACM1`).

On earlier readings when `gpsd` held `pps_ldisc` open on `ttyACM1` (2026-11-28, `pps1`) or `ttyACM0` (2026-11-30, `pps0`), mode was `0x1133` (`PPS_CAPTUREBOTH | PPS_OFFSETASSERT | PPS_OFFSETCLEAR | PPS_CANWAIT | PPS_TSFMT_TSPEC`) and both `assert` and `clear` remained `0.000000000#0` — no PPS edge was ever delivered over USB CDC-ACM. Even if a USB serial adapter did assert DCD, `pps_ldisc` would timestamp a USB software notification rather than a hardware pin on the NUC.

## `chrony` configuration and state

Key active directives in `/etc/chrony/chrony.conf` (read 2026-12-03):

- **`hwtimestamp *`** — **Active on `eno1`.** The `chrony` journal confirms `Enabled HW timestamping on eno1`, meaning `chronyd` actively uses the Intel I219-V's PTP hardware clock (`ptp0`) and `e1000e` ART cross-timestamping for hardware RX/TX NTP packet timestamps.
- **`refclock SHM 0 refid GPS0 poll 4 offset 0.0645 delay 0.020`** — Only active refclock (`#refclock SHM 2` and earlier `SOCK` lines are commented out; no `refclock PPS` or `refclock PHC` line is configured).
- **`tempcomp /sys/devices/virtual/thermal/thermal_zone0/temp ...`** — Active temperature compensation using `pch_skylake` (`thermal_zone0`).
- **`rtcsync`** and **`leapsectz right/UTC`** — Active (TAI offset 37 s).
- **NTP servers:** Local Stratum 1 Raspberry Pi (`raspberrypi` / `raspberrypi.donrude.com` / `ntp.donrude.com`, LAN IP `[redacted]`), `time4.google.com`, `time.apple.com`, `72.30.35.88`, `216.144.228.179`, `162.159.200.123`.

`chronyc tracking` at 2026-12-03 17:42:43 UTC:

| Field | Value |
|---|---|
| Reference ID | `[redacted]` (`ntp.donrude.com`, local LAN) |
| Stratum | 2 |
| System time | 41.0 µs fast of NTP time |
| RMS offset | 76.0 µs |
| Frequency | 16.792 ppm slow |
| Root delay | 457.7 µs |
| Root dispersion | 288.1 µs |

`chronyc sources -v` at the same time:

| State | Source | Stratum | Reach | Last sample | Notes |
|---|---|---|---|---|---|
| `#?` | `GPS0` | 0 | `0` | +44 ms [+2970 µs] ±10 ms (age 17 h) | SHM 0 unreachable; flagged falseticker on Nov 30 and Dec 2 |
| `^*` | `ntp.donrude.com` | 1 | `377` | +60 µs [+297 µs] ±244 µs | Selected best source (local LAN Stratum 1) |
| `^?` | `time4.google.com` | 1 | `0` | +22 ms [-448 µs] (age 580 m) | Offline since 03:19 |
| `^?` | `usnyc3-ntp-003.aaplimg.com` | 1 | `0` | +21 ms [-240 µs] (age 564 m) | Offline since 03:19 |
| `^-` | `t2.time.bf1.yahoo.com` | 2 | `377` | -3103 ns [+234 µs] ±8756 µs | Not combined |
| `^-` | `216-144-228-179-host.colocrossing.com` | 2 | `377` | -46 µs [+191 µs] ±9090 µs | Not combined |
| `^-` | `time.cloudflare.com` | 3 | `377` | -105 µs [-105 µs] ±8437 µs | Not combined |

Currently, `chrony` is disciplined over the LAN by the local Stratum 1 Raspberry Pi (`ntp.donrude.com`) with hardware packet timestamping on `eno1`, not by any local PPS pulse.
