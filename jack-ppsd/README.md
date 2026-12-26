# jack-ppsd

Times a PPS signal on the NUC7i7BNH headset jack and feeds chrony. The measurements and the
input circuit are in [REPORT.md](../verification/REPORT.md).

**Status:** the daemon has timed real GNSS pulses. The files below have not been tested yet.

    gcc -O2 -Wall -Wextra -o jack-ppsd jack-ppsd.c -lasound -lm
    python3 test_ppsd.py

## Install

    sudo install -m 755 jack-ppsd /usr/local/sbin/
    sudo install -m 644 jack-ppsd.service /etc/systemd/system/
    sudo install -m 644 jack-ppsd-modprobe.conf /etc/modprobe.d/jack-ppsd.conf
    sudo install -m 644 jack-ppsd-chrony.conf /etc/chrony/conf.d/jack-ppsd.conf
    sudo systemctl daemon-reload
    sudo systemctl restart chrony
    sudo systemctl enable --now jack-ppsd

The headset setting is applied when the sound driver loads, so reboot unless
`cat /sys/class/sound/hwC0D0/modelname` already shows `dell-headset-multi`.

Check with `journalctl -u jack-ppsd -b` and `chronyc sources`, which should list `JACK`.

## Undo

    sudo systemctl disable --now jack-ppsd
    sudo rm /usr/local/sbin/jack-ppsd /etc/systemd/system/jack-ppsd.service
    sudo rm /etc/modprobe.d/jack-ppsd.conf /etc/chrony/conf.d/jack-ppsd.conf

Then reboot.
