# jack-ppsd

Times a PPS signal on the NUC7i7BNH headset jack and feeds chrony. The measurements and the
input circuit are in [REPORT.md](../verification/REPORT.md).

**Status:** the daemon passed its bench tests. The files below have not been installed or tested.
Install them only after `sudo ./jack-ppsd -v -t 120` has timed real GNSS pulses.

    gcc -O2 -Wall -Wextra -o jack-ppsd jack-ppsd.c -lasound -lm
    python3 test_ppsd.py

## Install

    sudo install -m 755 jack-ppsd /usr/local/sbin/
    sudo install -m 644 jack-ppsd.service /etc/systemd/system/
    sudo install -m 644 jack-ppsd-modprobe.conf /etc/modprobe.d/jack-ppsd.conf
    sudo install -m 644 jack-ppsd-chrony.conf /etc/chrony/conf.d/jack-ppsd.conf
    sudo systemctl daemon-reload
    sudo systemctl enable jack-ppsd

Then reboot. The headset setting is applied when the sound driver loads.

Check with `journalctl -u jack-ppsd -b` and `chronyc sources`, which should list `JACK`.

## Undo

    sudo systemctl disable --now jack-ppsd
    sudo rm /usr/local/sbin/jack-ppsd /etc/systemd/system/jack-ppsd.service
    sudo rm /etc/modprobe.d/jack-ppsd.conf /etc/chrony/conf.d/jack-ppsd.conf

Then reboot.
