#!/bin/bash
# Detach ite-cir, run cir_probe, always restore the driver. Run with sudo.
set -u
DEV=00:01
SYS=/sys/bus/pnp/devices/$DEV
DRV=/sys/bus/pnp/drivers/ite-cir
HERE=$(cd "$(dirname "$0")" && pwd)

[ "$(id -u)" -eq 0 ] || { echo "run with sudo"; exit 1; }
grep -qx ITE8708 "$SYS/id" 2>/dev/null || { echo "$DEV is not the ITE8708; stopping"; exit 1; }
[ -x "$HERE/cir_probe" ] || { echo "build first: gcc -O2 -Wall -o cir_probe cir_probe.c"; exit 1; }
BASE=$(awk '/^io /{split($2,a,"-"); print a[1]; exit}' "$SYS/resources")
[ -n "$BASE" ] || { echo "no I/O resource listed; stopping"; exit 1; }

restore() {
	[ -e "$DRV/$DEV" ] || echo "$DEV" > "$DRV/bind"
	if [ -e "$DRV/$DEV" ]; then echo "ite-cir is bound again"
	else echo "WARNING: ite-cir did not rebind; reboot to restore it"; fi
}
trap restore EXIT

if [ -e "$DRV/$DEV" ]; then echo "$DEV" > "$DRV/unbind"; fi
# Linux 6.8 disables a PNP device when its driver detaches, so turn it back on.
echo activate > "$SYS/resources"
cat "$SYS/resources"
"$HERE/cir_probe" "$BASE" "${1:-10}" ${2:+"$2"}
