# Go live: follow the jack and serve PTP

Makes the headset jack the NUC's main time source, under the name `GPSJ`, and serves that time to the LAN over PTP.

**Status, 2026-12-26: prepared, not installed.** The chain was rehearsed on this NUC with a simulated pulse, a private chrony and software timestamps. `phc2sys`, the virtual clock and hardware PTP timestamps have not been run with these files.

```text
GNSS pulse ─ jack ─ jack-ppsd ─ chrony ─ system clock ─ phc2sys ─ virtual clock ─ ptp4l ─ LAN
                                  │                                on eno1
                    the Pi, if the jack stops
```

chrony chooses the best source and is the only program that sets the system clock. If the pulse stops, chrony returns to the Pi after about 2 minutes. `ptp-gm-status` tells PTP clients which source is in use, and warns them if the served clock is wrong.

**Why a virtual clock?** chrony uses the network card's own clock for its packet timestamps and [needs it to run free](https://chrony-project.org/doc/4.5/chrony.conf.html). PTP needs a clock that follows the system clock. `ptp-gm-clock` creates a second, virtual clock for PTP and leaves the card's own clock to chrony.

Run every command from the top folder of this repository.

## 1. Check the trial

```bash
python3 jack-ppsd/trial_check.py
```

Go ahead if no pulses are missing, or only a few that you can explain, and the "late" column stays within about 10 µs over at least several usable hours.

Then put the suggested number after `offset` in `ptp/gpsj-chrony.conf`. It now holds `0.000154`, from the first 5 hours of the trial: 18,500 pulses, none missing, 151.3 to 156.8 µs late over 15 usable blocks.

## 2. Switch chrony to GPSJ

First turn off the temperature compensation in `chrony.conf`. Its table was fitted from noisy values: a change from 45.5 to 46.5 °C alters the clock's rate by 0.69 ppm at once, but the crystal does not do that. In the trial, each such jump moved the system clock by about 20 µs, 35 µs at worst, until chrony corrected it.

```bash
sudo sed -i.before-gpsj 's|^tempcomp |#tempcomp |' /etc/chrony/chrony.conf
```

This keeps the old file as `/etc/chrony/chrony.conf.before-gpsj`. Then build the daemon and install it with the final chrony setting:

```bash
gcc -O2 -Wall -Wextra -o jack-ppsd/jack-ppsd jack-ppsd/jack-ppsd.c -lasound -lm
python3 jack-ppsd/test_ppsd.py
sudo install -m 755 jack-ppsd/jack-ppsd /usr/local/sbin/
sudo install -m 644 ptp/gpsj-chrony.conf /etc/chrony/conf.d/jack-ppsd.conf
sudo systemctl restart chrony jack-ppsd
```

This also updates the daemon. The trial's older copy reports jitter with chrony's corrections mixed in, and waits silently if another program holds the sound device. After about 3 minutes:

| Check | Expect |
|---|---|
| `chronyc sources` | `#* GPSJ`. The Pi shows `^-`, within a few tens of µs |
| `chronyc tracking` | Reference ID `GPSJ`, stratum 1 |
| `journalctl -u jack-ppsd -n 5` | `learnt the pulse shape`, then pulses counted as good, none rejected |

**There is no `/dev/pps0`, so `ppstest` does not apply.** The pulse arrives as sound samples and goes straight to chrony's socket. chrony and PTP do not need a `/dev/pps` device. `#* GPSJ` is the proof that the PPS works.

Let this run for a day before starting PTP, if you can.

## 3. Serve PTP

```bash
sudo install -m 644 ptp/ptp4l-gm.conf /etc/linuxptp/
sudo install -m 644 ptp/*.service /etc/systemd/system/
sudo install -m 755 ptp/ptp-gm-clock ptp/ptp-gm-status /usr/local/sbin/
sudo ufw allow in on eno1 to any port 319:320 proto udp comment 'PTP'
sudo systemctl daemon-reload
sudo systemctl enable --now ptp-gm-clock phc2sys-gm ptp4l-gm ptp-gm-status
```

| Check | Expect |
|---|---|
| `journalctl -u ptp-gm-clock -n 3` | `PTP uses ptp1, a virtual clock on ptp0`. The number can differ |
| `journalctl -u ptp4l-gm -n 9` | `assuming the grand master role` |
| `journalctl -u ptp-gm-status -n 3` | `clock class 6 ... source GPSJ` |
| `journalctl -u phc2sys-gm -n 3` | a small, steady `rms` in ns |
| `sudo phc_ctl /dev/ptp1 cmp` | about `-37000000000ns`: PTP runs on TAI, 37 s ahead of UTC. Use the number from the first check |
| `hwstamp_ctl -i eno1` | `rx_filter 1` |
| `tail -3 /var/log/chrony/measurements.log` | the Pi's lines still end in `H`: chrony kept its hardware timestamps |

**Test the fallback:**

```bash
sudo systemctl stop jack-ppsd
```

After about 3 minutes `chronyc sources` should show `^*` at the Pi, `ptp-gm-status` should log `source NTP`, and the Pi's lines should still end in `H`. Then run `sudo systemctl start jack-ppsd`.

**Test from another Linux computer,** without changing its clock:

```bash
sudo ptp4l -i <its port> -m -s --free_running=1
```

It should pick the NUC as best master and print offsets.

## 4. Reboot test

Starting at boot has never been tested. The NUC routes the LAN, so choose a quiet time. Afterwards, repeat the checks above.

**First check the jack:** `journalctl -b -u jack-ppsd` must show `learnt the pulse shape`. If it shows `cannot open hw:0,0: Device or resource busy`, a desktop sound program has the device. See [Desktop sound programs](../jack-pps.md#desktop-sound-programs).

PTP waits until chrony is synchronised.

## Do not run plain `ptp4l` on the NUC

By default `ptp4l` makes the card timestamp PTP packets only, and leaves it that way when it exits. chrony then falls back to slower kernel timestamps. This moved the clock by about 50 µs on 2026-12-26.

`ptp4l-gm.conf` avoids this with `hwts_filter full`. For a manual run, add `--hwts_filter=full`. To repair it, without restarting chrony:

```bash
sudo hwstamp_ctl -i eno1 -t 1 -r 1
```

Do not enable Ubuntu's `phc2sys@eno1` service either. It sets the system clock from the card, the wrong way round.

## Limits

- **PTP cannot be more accurate than the system clock.** The jack's fixed delay was set by comparing with the Pi over the LAN, so all clients may share a constant error of up to about 200 µs. The files say so: `delay 0.0004` for chrony's clients and accuracy `0x28` (250 µs) for PTP. Improve both once the delay is measured.
- **While the virtual clock exists, nothing can adjust the card's own clock.** `phc2sys -c eno1` and `phc_ctl eno1 set` fail with `Device or resource busy`. That protects chrony.
- **A warning is not a stop.** If the served clock goes wrong, `ptp-gm-status` announces class 248 with unknown accuracy, but a client with no other grandmaster may still follow it. The reason is in `journalctl -u ptp-gm-status`.
- Most switches do not support PTP and add their own variation.
- The 37 s offset is set in three files: `ptp4l-gm.conf`, `phc2sys-gm.service` and `ptp-gm-status`. It changes only if a new leap second is announced. This NUC's leap second table lists none and is valid until 2027-06-28.

## Undo

PTP only:

```bash
sudo systemctl disable --now ptp-gm-status ptp4l-gm phc2sys-gm ptp-gm-clock
sudo rm /etc/systemd/system/ptp-gm-status.service /etc/systemd/system/ptp4l-gm.service
sudo rm /etc/systemd/system/phc2sys-gm.service /etc/systemd/system/ptp-gm-clock.service
sudo rm /etc/linuxptp/ptp4l-gm.conf /usr/local/sbin/ptp-gm-status /usr/local/sbin/ptp-gm-clock
sudo ufw delete allow in on eno1 to any port 319:320 proto udp
sudo systemctl daemon-reload
```

Stopping `ptp-gm-clock` removes the virtual clock.

Back to the trial setting, where chrony measures the jack but does not follow it:

```bash
sudo install -m 644 jack-ppsd/jack-ppsd-chrony.conf /etc/chrony/conf.d/jack-ppsd.conf
sudo systemctl restart chrony
```

The temperature compensation stays off. To turn it on again, remove the `#` before `tempcomp /sys/devices/virtual/thermal/thermal_zone0/temp 300 /etc/chrony/thermal_zone0-temp-comp.points` and restart chrony.
