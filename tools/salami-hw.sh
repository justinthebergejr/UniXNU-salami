#!/usr/bin/env bash
# Reads, and only reads, from the ADB recovery what the flashlight, vibration, alert slider, sensor and modem work needs: the live device
# tree (with the overlays the bootloader chose for this phone), the drivers bound to it, and iOS's kernel log of the last boots.
#
#   tools/salami-hw.sh        output: collect/hw-<date>/ (ignored by git)
set -euo pipefail
REPO=$(cd "$(dirname "$0")/.." && pwd)
"$REPO/tools/rec.sh" >/dev/null
OUT=$REPO/collect/hw-$(date +%Y%m%d-%H%M%S)
mkdir -p "$OUT"
adb exec-out 'cat /sys/firmware/fdt' > "$OUT/live.dtb"
[ "$(xxd -p -l 4 "$OUT/live.dtb")" = d00dfeed ] || { echo "no device tree read"; exit 1; }
dtc -q -I dtb -O dts "$OUT/live.dtb" -o "$OUT/live.dts" 2>/dev/null || echo "dtc missing or failed: live.dtb kept"
adb shell 'dmesg' > "$OUT/dmesg.txt" 2>&1 || true
adb shell 'cat /proc/interrupts; echo ==input; cat /proc/bus/input/devices; echo ==iomem; cat /proc/iomem; echo ==modules; cat /proc/modules' > "$OUT/proc.txt" 2>&1 || true
adb shell 'for d in /sys/bus/i2c/devices/*; do echo "$d $(cat $d/name 2>/dev/null) driver=$(basename "$(readlink $d/driver)")"; done
echo ==leds; ls -l /sys/class/leds; for l in /sys/class/leds/*; do echo "$l max=$(cat $l/max_brightness 2>/dev/null)"; done
echo ==thermal; for t in /sys/class/thermal/thermal_zone*; do echo "$(cat $t/type 2>/dev/null) $(cat $t/temp 2>/dev/null)"; done
echo ==slider; ls /proc/tristatekey 2>/dev/null; cat /proc/tristatekey/tri_state 2>/dev/null' > "$OUT/sys.txt" 2>&1 || true
adb exec-out 'dd if=/dev/block/sda15 bs=4096 skip=8380416 count=8192 2>/dev/null' > "$OUT/log.bin"
ls -l "$OUT"
echo "$OUT"
