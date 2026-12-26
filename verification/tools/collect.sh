#!/bin/bash
# Read-only snapshot. Changes nothing. Run with sudo for complete output.
# Output can contain MAC/IP addresses and serials: keep it out of git.
sec() { printf '\n## %s\n' "$1"; }
sec "kernel and command line";  uname -r; cat /proc/cmdline
sec "CPU siblings (which CPUs share a core)"
grep . /sys/devices/system/cpu/cpu*/topology/thread_siblings_list
sec "C-states";  grep . /sys/devices/system/cpu/cpu0/cpuidle/state*/{name,latency,disable}
sec "interrupts and affinity"; cat /proc/interrupts
for i in $(awk '/ite-cir|snd_hda_intel|xhci_hcd|eno1|rtsx/{sub(":","",$1); print $1}' /proc/interrupts); do
	echo "irq $i affinity $(cat /proc/irq/"$i"/smp_affinity_list)"; done
sec "CIR";  cat /sys/bus/pnp/devices/00:01/{id,resources}; cat /sys/class/rc/rc0/protocols
grep -B1 -A8 -i ite /proc/bus/input/devices
sec "lockdown"; cat /sys/kernel/security/lockdown
sec "HDA";  head -c 100 /sys/class/sound/hwC0D0/{chip_name,modelname,subsystem_id}
cat /sys/class/sound/hwC0D0/init_pin_configs; arecord -l
grep -iE 'GTSCC|WALFCC' <(dmesg)
sec "eno1 timestamping"; ethtool -T eno1; ethtool -a eno1; ethtool --show-eee eno1
sec "chrony"; chronyc -n tracking; chronyc -n sources -v; chronyc -n sourcestats; chronyc -n ntpdata
grep -vE '^\s*(#|$)' /etc/chrony/chrony.conf
sec "gpsd"; systemctl is-active gpsd ptp4l phc2sys; lsusb
sec "pps"; ls -l /dev/pps* /sys/class/pps
sec "card reader"; lspci -nnk -s 3b:00.0; ls /sys/class/mmc_host
exit 0
