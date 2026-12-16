#!/usr/bin/env bash
# Collects the OnePlus 11 (salami) facts the port needs, READ ONLY. Run on your Mac with Android booted and USB debugging on.
#
#   tools/salami-collect.sh [adb]
#
# Nothing on the phone is written, flashed or changed: every command is a getprop, cat, ls or adb pull. Root (Magisk `su`) is
# optional; with it the script also reads the partition geometry and the live device tree, still read only.
# Output: collect/<date>/ in this repository (ignored by git) and a summary printed at the end. Paste the summary back to Claude.
set -uo pipefail
ADB=${1:-${ADB:-adb}}
REPO=$(cd "$(dirname "$0")/.." && pwd)
OUT="$REPO/collect/$(date +%Y%m%d-%H%M%S)"
mkdir -p "$OUT"
say() { printf '%s\n' "$*" | tee -a "$OUT/summary.txt"; }
sh_() { "$ADB" shell "$@" 2>/dev/null | tr -d '\r'; }

command -v "$ADB" >/dev/null || { echo "adb not found: brew install --cask android-platform-tools" >&2; exit 1; }
[ "$("$ADB" get-state 2>/dev/null)" = "device" ] || { echo "No phone in adb 'device' state: boot Android, enable USB debugging, accept the prompt." >&2; exit 1; }

say "== salami-collect $(date -u +%FT%TZ)"
# 1. Identity: must be a OnePlus 11 (salami / project 22861) before anything else is trusted.
model=$(sh_ getprop ro.product.model); device=$(sh_ getprop ro.product.device); board=$(sh_ getprop ro.product.board)
prj=$(sh_ getprop ro.boot.prjname); build=$(sh_ getprop ro.build.display.id); serial=$("$ADB" get-serialno 2>/dev/null)
say "model        $model"
say "device       $device   board $board   project ${prj:-?}"
say "build        $build"
say "adb serial   $serial"
case "$device$board$model" in
  *salami*|*OP594DL1*|*CPH2449*|*CPH2451*|*PHB110*|*CPH2447*) ;;
  *) say "WARNING: this does not look like a OnePlus 11 (salami). Stop and check before using these numbers." ;;
esac
sh_ getprop > "$OUT/getprop.txt"

# 2. RAM (16 GiB expected on CPH2451 16/256).
mem=$(sh_ cat /proc/meminfo | awk '/MemTotal/{print $2}')
say "MemTotal     ${mem:-?} kB (~$(( (${mem:-0} + 524288) / 1048576 )) GiB usable; 16 GiB units show ~15)"

# 3. Panel and touch: OnePlus 11 units ship with different panels; the port's backlight and display work depends on which.
for f in /proc/devinfo/lcd /proc/devinfo/tp /proc/touchpanel/tp_fw_version; do
  v=$(sh_ cat "$f"); [ -n "$v" ] && { say "$(printf '%-13s' "$(basename "$f")")$(echo "$v" | tr '\n' ' ')"; echo "$v" > "$OUT/$(basename "$f").txt"; }
done
cmd=$(sh_ cat /proc/cmdline)
[ -z "$cmd" ] && cmd=$(sh_ su -c cat /proc/cmdline)
chosen=$(sh_ cat /proc/device-tree/chosen/bootargs | tr -d '\000')
[ -z "$chosen" ] && chosen=$(sh_ su -c "cat /proc/device-tree/chosen/bootargs" | tr -d '\000')
if [ -n "$cmd" ]; then
  echo "$cmd" > "$OUT/cmdline.txt"
  say "ddr_info     $(echo "$cmd" | tr ' ' '\n' | grep '^device_info.ddr_info=' | cut -d= -f2-)"
fi
[ -n "$chosen" ] && printf '%s\n' "$chosen" > "$OUT/chosen-bootargs.txt"
# Android's exported command line can omit the display choice. Check the live DT's chosen node next.
panel=$(printf '%s\n%s\n' "$cmd" "$chosen" | tr ' ' '\n' | awk -F= '/^msm_drm.dsi_display0=/{print $2; exit}')
touch=$(printf '%s\n%s\n' "$cmd" "$chosen" | tr ' ' '\n' | awk -F: '/^oplus_bsp_tp_custom.dsi_display0=/{print $NF; exit}')
say "panel        ${panel:-unknown (see /proc/devinfo above)}"
say "touch        ${touch:-unknown (see /proc/devinfo above)}"

wall=$(sh_ date +%s)
rtc_name=$(sh_ cat /sys/class/rtc/rtc0/name)
rtc_epoch=$(sh_ cat /sys/class/rtc/rtc0/since_epoch)
say "clock        wall_epoch=${wall:-unknown} rtc0=${rtc_name:-unknown} rtc_epoch=${rtc_epoch:-unavailable}"

# 4. Partitions (names and sizes need no root; start sectors need root).
sh_ cat /proc/partitions > "$OUT/partitions.txt"
sh_ ls -l /dev/block/by-name > "$OUT/by-name.txt"
[ -s "$OUT/by-name.txt" ] || sh_ su -c "ls -l /dev/block/by-name" > "$OUT/by-name.txt"
ud=$(grep -o 'userdata -> [^ ]*' "$OUT/by-name.txt" | awk '{print $3}')
ux=$(grep -o 'unixnu -> [^ ]*' "$OUT/by-name.txt" | awk '{print $3}')
say "userdata     ${ud:-? (needs root to list by-name)}"
say "unixnu       ${ux:-not created yet}"
rooted=no; [ "$(sh_ su -c id -u)" = "0" ] && rooted=yes
say "root (su)    $rooted"
if [ "$rooted" = yes ]; then
  for p in ${ud:+$ud} ${ux:+$ux}; do
    n=$(basename "$p"); disk=$(echo "$n" | sed 's/[0-9]*$//')
    start=$(sh_ su -c "cat /sys/class/block/$n/start"); size=$(sh_ su -c "cat /sys/class/block/$n/size")
    lbs=$(sh_ su -c "cat /sys/block/$disk/queue/logical_block_size")
    # /sys reports 512-byte units; convert to the disk's logical blocks (4096 on this UFS).
    if [ -n "$start" ] && [ -n "$size" ] && [ -n "$lbs" ]; then
      f=$(( lbs / 512 )); first=$(( start / f )); last=$(( (start + size) / f - 1 ))
      say "$n  logical_block=$lbs  first_lba=$first  last_lba=$last  bytes=$(( size * 512 ))"
    fi
  done
  "$ADB" exec-out su -c "cat /sys/firmware/fdt" > "$OUT/live.dtb" 2>/dev/null
  [ -s "$OUT/live.dtb" ] && say "live dtb     $OUT/live.dtb ($(wc -c < "$OUT/live.dtb") bytes)"
  [ -s "$OUT/live.dtb" ] && command -v dtc >/dev/null && dtc -I dtb -O dts -q -o "$OUT/live.dts" "$OUT/live.dtb" 2>/dev/null
fi

# 5. Adreno 740 ZAP shader (milestone 3). No root needed; written under .cache (ignored by git).
if bash "$REPO/scripts/pull-aston-gpu-firmware.sh" "$ADB" > "$OUT/zap.txt" 2>&1; then
  say "ZAP          $(grep '^pin' "$OUT/zap.txt" | cut -c8-)"
else
  say "ZAP          not found ($(tail -1 "$OUT/zap.txt"))"
fi

say "== files in $OUT"
echo
echo "Paste everything between the two '==' lines above back into the chat."
