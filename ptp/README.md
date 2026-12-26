# Go live: follow the jack and serve PTP

Makes the headset jack the NUC's main time source, under the name `GPSJ`, and serves that time to the LAN over PTP.

**Status, 2026-12-26: prepared, not installed.** The chain was rehearsed on this NUC with a simulated pulse, a private chrony and software timestamps. `phc2sys` and hardware PTP timestamps have not been run with these files.

```text
GNSS pulse ─ jack ─ jack-ppsd ─ chrony ─ system clock ─ phc2sys ─ eno1 clock ─ ptp4l ─ LAN
                                  │
                    the Pi, if the jack stops
```

chrony chooses the best source and is the only program that sets the system clock. If the pulse stops, chrony returns to the Pi after about 2 minutes. `ptp-gm-status` tells PTP clients which source is in use.

Run every command from the top folder of this repository.

## 1. Check the trial

```bash
python3 jack-ppsd/trial_check.py
```

Go ahead if no pulses are missing, or only a few that you can explain, and the "late" column stays within about 10 µs over at least several usable hours.

Then put the suggested number after `offset` in `jack-ppsd/gpsj-chrony.conf`. It now holds `0.000156`, from the first 30 minutes of the trial (before the `ptp4l` test).

## 2. Switch chrony to GPSJ

```bash
gcc -O2 -Wall -Wextra -o jack-ppsd/jack-ppsd jack-ppsd/jack-ppsd.c -lasound -lm
python3 jack-ppsd/test_ppsd.py
sudo install -m 755 jack-ppsd/jack-ppsd /usr/local/sbin/
sudo install -m 644 jack-ppsd/gpsj-chrony.conf /etc/chrony/conf.d/jack-ppsd.conf
sudo systemctl restart chrony jack-ppsd
```

This rebuilds and installs the current daemon (updating any older trial binary so jitter is reported on the audio clock without chrony's corrections mixed in). After about 3 minutes:

| Check | Expect |
|---|---|
| `chronyc sources` | `#* GPSJ`. The Pi shows `^-`, within a few tens of µs |
| `chronyc tracking` | Reference ID `GPSJ`, stratum 1 |
| `journalctl -u jack-ppsd -n 5` | pulses counted as good, none rejected |

**There is no `/dev/pps0`, so `ppstest` does not apply.** The pulse arrives as sound samples and goes straight to chrony's socket. chrony and PTP do not need a `/dev/pps` device. `#* GPSJ` is the proof that the PPS works.

Let this run for a day before starting PTP, if you can.

## 3. Serve PTP

```bash
sudo install -m 644 ptp/ptp4l-gm.conf /etc/linuxptp/
sudo install -m 644 ptp/phc2sys-gm.service ptp/ptp4l-gm.service ptp/ptp-gm-status.service /etc/systemd/system/
sudo install -m 755 ptp/ptp-gm-status /usr/local/sbin/
sudo ufw allow in on eno1 to any port 319:320 proto udp comment 'PTP'
sudo systemctl daemon-reload
sudo systemctl enable --now phc2sys-gm ptp4l-gm ptp-gm-status
```

| Check | Expect |
|---|---|
| `journalctl -u ptp4l-gm -n 5` | `assuming the grand master role` |
| `journalctl -u ptp-gm-status -n 3` | `clock class 6 ... source GPSJ` |
| `journalctl -u phc2sys-gm -n 3` | a small, steady `rms` in ns |
| `sudo phc_ctl eno1 cmp` | about `-37000000000ns`: the card runs on TAI, 37 s ahead of UTC |
| `hwstamp_ctl -i eno1` | `rx_filter 1` |
| `tail -3 /var/log/chrony/measurements.log` | after ~15 s (once chrony re-locks across the +37 s card step), the Pi's lines still end in `H` |

To test from **another** Linux computer without changing its clock:

```bash
sudo ptp4l -i <its port> -m -s --free_running=1
```

It should pick the NUC as best master and print offsets.

## 4. Reboot test

Starting at boot has never been tested. The NUC routes the LAN, so choose a quiet time. Afterwards, repeat the checks above, and confirm in `journalctl -u jack-ppsd` that desktop or `gdm` `wireplumber` / `pipewire` did not claim `hw:0,0` (`Device or resource busy`). PTP waits until chrony is synchronised.

## Do not run plain `ptp4l` on the NUC

By default `ptp4l` makes the card timestamp PTP packets only, and leaves it that way when it exits. chrony then falls back to slower kernel timestamps. This moved the clock by about 50 µs on 2026-12-26.

`ptp4l-gm.conf` avoids this with `hwts_filter full`. For a manual run, add `--hwts_filter=full`. To repair it, without restarting chrony:

```bash
sudo hwstamp_ctl -i eno1 -t 1 -r 1
```

Do not enable Ubuntu's `phc2sys@eno1` service either. It sets the system clock from the card, the wrong way round.

## Limits

- **PTP cannot be more accurate than the system clock.** The jack's fixed delay was set by comparing with the Pi over the LAN, so all clients may share a constant error of up to about 200 µs. The files say so: `delay 0.0004` for chrony's clients and accuracy `0x28` (250 µs) for PTP. Improve both once the delay is measured.
- **`chronyd` assumes a `hwtimestamp` NIC clock runs free.** When `phc2sys-gm` starts, it steps `ptp0` by +37 s and then steers it from `CLOCK_REALTIME`. The step resets chrony's PHC regression, briefly dropping NTP receive timestamps to `K` for a couple of polls before `H` returns. Test fallback by stopping `jack-ppsd` and checking that chrony tracks the Pi cleanly while `phc2sys-gm` is running; `chrony.conf(5)` recommends putting `ptp4l` and `phc2sys` on a virtual PHC (`/sys/class/ptp/ptp0/n_vclocks`, supported up to 20 on `ptp0`) if steering physical `ptp0` disturbs chrony's hardware timestamps.
- Most switches do not support PTP and add their own variation.
- The 37 s offset is set in three files: `ptp4l-gm.conf`, `phc2sys-gm.service` and `ptp-gm-status`. It changes only if a new leap second is announced. This NUC's leap second table lists none and is valid until 2027-06-28.

## Undo

PTP only:

```bash
sudo systemctl disable --now ptp-gm-status ptp4l-gm phc2sys-gm
sudo rm /etc/systemd/system/ptp-gm-status.service /etc/systemd/system/ptp4l-gm.service /etc/systemd/system/phc2sys-gm.service
sudo rm /etc/linuxptp/ptp4l-gm.conf /usr/local/sbin/ptp-gm-status
sudo ufw delete allow in on eno1 to any port 319:320 proto udp
sudo systemctl daemon-reload
```

Back to the trial setting, where chrony measures the jack but does not follow it:

```bash
sudo install -m 644 jack-ppsd/jack-ppsd-chrony.conf /etc/chrony/conf.d/jack-ppsd.conf
sudo systemctl restart chrony
```
