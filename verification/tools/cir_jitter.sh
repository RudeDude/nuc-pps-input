#!/bin/bash
# Time the CIR interrupt path and sampling with a TV remote. Run with sudo, about 2.5 minutes.
#   1. normal driver, CPU sleep states as they are
#   2. normal driver, sleep states held off (undone when this script ends)
#   3. cir_probe with raw samples (detaches ite-cir and reattaches it)
# Analyse with: python3 -I cir_jitter.py
set -u
HERE=$(cd "$(dirname "$0")" && pwd); R=$HERE/../results
[ "$(id -u)" -eq 0 ] || { echo "run with sudo"; exit 1; }
IRQ=$(awk '/ite-cir/{sub(":","",$1); print $1; exit}' /proc/interrupts)
[ -n "$IRQ" ] || { echo "ite-cir has no interrupt; is the driver attached?"; exit 1; }
[ -x "$HERE/cir_probe" ] || { echo "build cir_probe first"; exit 1; }

# columns: interrupt time ns, CPU, last idle state, ns since leaving idle, bytes read
trace() {
	bpftrace -o "$1" -e '
	tracepoint:power:cpu_idle { if (args.state == 4294967295) { @x[cpu] = nsecs; } else { @s[cpu] = args.state; } }
	tracepoint:irq:irq_handler_entry /args.irq == '"$IRQ"'/ { @t = nsecs; @c = cpu; @i = @s[cpu]; @a = nsecs - @x[cpu]; }
	kretprobe:it8708_get_rx_bytes /@t/ { printf("%llu %d %d %llu %d\n", @t, @c, @i, @a, retval); @t = 0; }
	interval:s:45 { exit(); }
	END { clear(@x); clear(@s); clear(@t); clear(@c); clear(@i); clear(@a); }' &
	local p=$!
	sleep 6
	kill -0 $p 2>/dev/null || { echo "bpftrace did not start"; exit 1; }
	echo ">>> $2: press ONE button briefly, about every 1.5 seconds, until told to stop"
	wait $p
	echo "    stop. $(grep -cE '^[0-9]+ [0-9]+ ' "$1") interrupts recorded"
}

trace "$R/02-cir-irq-normal.txt" "1 of 3"
sleep 3
exec 9>/dev/cpu_dma_latency && printf 2 >&9
trace "$R/02-cir-irq-awake.txt" "2 of 3"
exec 9>&-
sleep 3
echo ">>> 3 of 3: 25 more presses of the SAME button, one per second"
"$HERE/cir_probe.sh" 25 "$R/02-cir-bits.txt" | grep -vE '^( |#[0-9]*[1-9]:)'
[ -n "${SUDO_UID:-}" ] && chown "$SUDO_UID:$SUDO_GID" "$R"/02-cir-{irq-normal,irq-awake,bits}.txt
exit 0
