#!/bin/bash
# Guided test: does the front jack's microphone contact reach the codec?
# Needs the runtime "dell-headset-multi" setting from PLAN.md stage 3.
# Changes capture mixer controls only. On exit it sets them to the values they had
# right after the headset setting was applied (muted, 0, lid mics). Run with sudo.
#   jack_test.sh            taps on each input
#   jack_test.sh contacts   voice test: which plug contacts feed "Headphone Mic"?
#   jack_test.sh timing     edge timing, using nuc-timing-test.wav from another computer
set -u
OUT=$(cd "$(dirname "$0")/.." && pwd)/results
HERE=$(cd "$(dirname "$0")" && pwd)
SECS=6
[ "$(id -u)" -eq 0 ] || { echo "run with sudo"; exit 1; }
grep -qx dell-headset-multi /sys/class/sound/hwC0D0/modelname || {
	echo "headset setting is not applied; stopping"; exit 1; }

get() { amixer -c 0 cget name="$1" | sed -n 's/^  : values=//p'; }
put() { amixer -q -c 0 cset name="$1" "$2" || echo "could not set $1"; }

CTLS=("Capture Switch" "Capture Volume" "Headset Mic Boost Volume"
      "Headphone Mic Boost Volume" "Capture Source")
declare -A OLD
for c in "${CTLS[@]}"; do OLD[$c]=0; echo "before: $c = $(get "$c")"; done
OLD["Capture Switch"]=off
restore() {
	trap '' INT TERM HUP PIPE	# a second Ctrl-C must not stop the clean-up
	for c in "${CTLS[@]}"; do put "$c" "${OLD[$c]}"; done
	for c in "${CTLS[@]}"; do echo "after: $c = $(get "$c")"; done
	[ -n "${SUDO_USER:-}" ] && chown "$SUDO_USER" "$OUT"/03-rec-*.wav "$OUT"/03-timing-* 2>/dev/null
}
trap restore EXIT
trap 'exit 130' INT TERM HUP

put "Capture Volume" 23			# 0 dB
put "Headset Mic Boost Volume" 2	# +24 dB
put "Headphone Mic Boost Volume" 2
put "Capture Switch" on

jack() { amixer -c 0 cget iface=CARD,name='Headphone Mic Jack' | sed -n 's/^  : values=//p'; }
streams() {	# stream number held by each capture converter
	awk '/^Node 0x(08|09|11) /{n=$2} /^Node/&&!/^Node 0x(08|09|11) /{n=""}
	     n&&/Converter:/{sub(",","",$2); printf "%s:%s ", n, $2}' '/proc/asound/card0/codec#0'; }

# Applying the headset setting makes the driver forget that the lid converter
# (0x11) still holds a stream number, so the jack converter (0x08) then collides
# with it and capture fails with EIO. Using 0x11 once makes the driver track it
# again and clear it when 0x08 starts.
try() { put "Capture Source" "$1"; arecord -q -D hw:0,0 -f S32_LE -r 48000 -c 2 -d 1 /dev/null; }
echo "converters at start: $(streams)"
try 0 || { echo "lid microphone capture failed; stopping"; exit 1; }
echo "after lid capture:   $(streams)"
try 1 || { echo "jack capture still fails; stopping"; echo "converters: $(streams)"; exit 1; }
echo "after jack capture:  $(streams)"
echo "capture works on both inputs"

level() {	# RMS dBFS of left and right, first 0.5 s skipped, 20 Hz high-pass
	python3 -I - "$1" <<'PY'
import sys, struct, math, array
b = open(sys.argv[1], 'rb').read()
a = array.array('i', b[44:44 + (len(b) - 44) // 8 * 8])
out = []
for ch in (0, 1):
    x = a[ch::2][24000:]; k = math.exp(-2 * math.pi * 20 / 48000); y = p = s = 0.0
    for v in x:
        y = k * (y + v - p); p = v; s += y * y
    out.append(20 * math.log10(max(math.sqrt(s / max(len(x), 1)) / 2**31, 1e-9)))
print('%.0f %.0f' % tuple(out))
PY
}
pins() { awk '/^Node 0x(1a|21) /{n=$2} /^Node/&&!/^Node 0x(1a|21) /{n=""}
	n&&/Pin-ctls/{printf "%s=%s ", n, $2}' '/proc/asound/card0/codec#0'; }

# "Headphone Mic" only connects if the driver was in headset mode first: its
# mic_in setup leaves coefs 0x1b and 0x32 as the previous mode set them.
# Unconnected input reads about -87 dBFS, connected about -62.
engage() {
	local t l; t=$(mktemp --suffix=.wav)
	for n in 1 2 3; do
		put "Capture Source" 1; sleep 3; put "Capture Source" 2; sleep 1
		arecord -q -D hw:0,0 -f S32_LE -r 48000 -c 2 -d 2 "$t" || break
		l=$(level "$t"); echo "    attempt $n: background $l dBFS, pins $(pins)"
		if [ "${l%% *}" -gt -78 ] || [ "${l##* }" -gt -78 ]; then rm -f "$t"; return 0; fi
	done
	rm -f "$t"; return 1
}

rec() {	# name, source, instruction
	put "Capture Source" "$2"
	echo; echo ">>> $3"
	read -rp "    Press Enter to start a $SECS s recording: " _
	echo "    jack detect: $(jack)  source: $(get 'Capture Source')"
	if arecord -q -D hw:0,0 -f S32_LE -r 48000 -c 2 -d "$SECS" "$OUT/03-rec-$1.wav"
	then echo "    saved 03-rec-$1.wav, level $(level "$OUT/03-rec-$1.wav") dBFS"; else echo "    RECORDING FAILED; stopping"; exit 1; fi
}

if [ "${1:-taps}" = timing ]; then
[ -x "$HERE/jack_rec" ] || { echo "build first: gcc -O2 -Wall -o jack_rec jack_rec.c -lasound"; exit 1; }
echo; echo ">>> Plug the stereo cable into the NUC ONLY. Leave its other end free."
read -rp "    Wait 3 s, then press Enter: " _
engage || { echo "the input never connected; stopping"; exit 1; }
echo "    the input is live"
echo; echo ">>> Bias check on the free plug, DC volts: tip to sleeve, then ring to sleeve."
read -rp "    Type both readings, or just press Enter if you have no meter: " v
echo "    bias readings: ${v:-not measured}"
put "Headset Mic Boost Volume" 0; put "Headphone Mic Boost Volume" 0
echo; echo ">>> Other computer: volume about 20%, playback PAUSED. Connect the cable, then play the file."
t=$(mktemp --suffix=.wav); ok=
for n in 1 2 3 4 5 6 7 8 9 10; do
	read -rp "    Press Enter to check the level: " _
	arecord -q -D hw:0,0 -f S32_LE -r 48000 -c 2 -d 1 "$t" || break
	l=$(level "$t"); echo "    left/right level: $l dBFS (left should be -20 to -8, right about 10 lower)"
	if [ "${l%% *}" -gt -8 ]; then echo "    too loud: turn the other computer down"
	elif [ "${l%% *}" -lt -20 ]; then echo "    too quiet: turn the other computer up"
	else ok=1; break; fi
done
rm -f "$t"; [ -n "$ok" ] || { echo "level never came into range; stopping"; exit 1; }
rm -f "$OUT"/03-timing-long-* "$OUT"/03-timing-reopen-*
echo; echo ">>> Level is good. Recording for about 2.5 minutes. Do not touch the cable or volume."
"$HERE/jack_rec" "$OUT/03-timing-long" 60 1 && echo "    long recording saved" &&
"$HERE/jack_rec" "$OUT/03-timing-reopen" 6 12 && echo "    12 reopen recordings saved" ||
	echo "    RECORDING FAILED"
echo; echo ">>> STOP playback and unplug the cable from the NUC."
read -rp "    Then press Enter: " _
exit 0
elif [ "${1:-taps}" = contacts ]; then
echo; echo ">>> PLUG IN the headset fully."
read -rp "    Wait 3 s, then press Enter: " _
engage || { echo "the input never connected; stopping"; exit 1; }
echo "    the input is live"
rec 6b-hpmic-quiet      2 "Stay quiet; do not touch the headset."
rec 7b-hpmic-mic-voice  2 "Say a loud 'aaah' at the MICROPHONE, close up. Best effort is fine."
rec 8b-hpmic-left-voice 2 "Same 'aaah' into the LEFT earpiece, almost touching."
rec 9b-hpmic-right-voice 2 "Same 'aaah' into the RIGHT earpiece, almost touching."
else
rec 1-unplugged-tap 1 "Headset UNPLUGGED. Tap its microphone steadily during the recording."
rec 2-headset-quiet 1 "PLUG IN the headset fully and wait 3 s. Stay quiet; do not touch it."
rec 3-headset-tap   1 "Headset plugged in. Tap its microphone the same way as before."
rec 4-hpmic-tap     2 "Same again on the second input. Tap the microphone the same way."
rec 5-internal-tap  0 "Last one, on the lid microphones. Tap the headset microphone the same way."
fi
echo; echo "Done. You can unplug the headset."
