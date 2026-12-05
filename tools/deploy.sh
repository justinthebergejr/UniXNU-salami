#!/usr/bin/env bash
# One test cycle: build the kernel and payload, pack the root image with the payload, write what changed to unixnu (sda15) from
# recovery, and fastboot-boot the iOS image. Stops at the first failure, so an old payload is never written by accident.
#
#   tools/deploy.sh            full cycle (the phone must be in recovery with ADB on before the write step; the script waits)
#   tools/deploy.sh --no-build pack and write the current payload again
set -euo pipefail
DEV=$(cd "$(dirname "$0")/.." && pwd)
TOP=$(dirname "$DEV")
UX=$TOP/UniXNU
WORK=${SALAMI_OUT:-$HOME/salami-build/out}/salami/ios-27.0.1-24A446/salami_ios27
IMG=$UX/out/salami/ios-27.0.1-24A446/salami_ios27/userdata/userdata-root.img
say() { printf '\n== %s\n' "$*"; }

: "${UNIXNU_UNIQUE_CHIP_ID:=619783f399870470}"
export UNIXNU_UNIQUE_CHIP_ID

if [ "${1:-}" != "--no-build" ]; then
  say "build (kernel + payload)"
  start=$(date +%s)
  "$DEV/tools/build-local.sh"
  [ "$(stat -f %m "$WORK/payload/payload.img")" -ge "$start" ] || { echo "payload.img was not rebuilt; stopping"; exit 1; }
fi

say "boot menu switches"
# Each entry boots the same image with one more feature switched off (a KEY=0 on the command line beats the built-in argument), so a
# stacked build that misbehaves is narrowed down on the phone, without a rebuild.
python3 "$DEV/tools/salami-menu.py" "$WORK/payload/payload.img" --timeout 5 \
  --variant 'v-noappsync|iOS - no AppSync (brightness)|appsync=0 !log-audio' \
  --variant 'v-nobacklight|iOS - no brightness driver|sheng-backlight=0 !log-audio' \
  --variant 'v-safe|iOS - safe (no AppSync, brightness, Wi-Fi log)|appsync=0 sheng-backlight=0 sheng-touch-us=3 !log-audio !log-wifi' \
  | tail -1

say "root image with the payload"
cd "$UX"
./unixnu build userdata --object OS.vroot="$DEV/out/salami/vroot/OS.vroot" --object SystemOS.vroot="$DEV/out/salami/vroot/SystemOS.vroot" \
  --object Payload="$WORK/payload/payload.img" | grep -v "flash it yourself"
[ "$(stat -f %m "$IMG")" -ge "$(stat -f %m "$WORK/payload/payload.img")" ] || { echo "root image older than the payload; stopping"; exit 1; }

say "phone: recovery with ADB on (Erweitert > ADB aktivieren)"
until "$DEV/tools/rec.sh" >/dev/null 2>&1; do printf '.'; sleep 3; done
echo " root ok"

say "write the manifest and the tail from MiB 15495"
G='test "$(readlink -f /dev/block/by-name/unixnu)" = /dev/block/sda15'
dd if="$IMG" bs=1048576 count=1 2>/dev/null | adb exec-in "$G && dd of=/dev/block/sda15 bs=1048576 conv=notrunc && sync"
dd if="$IMG" bs=1048576 skip=15495 2>/dev/null | adb exec-in "$G && dd of=/dev/block/sda15 bs=1048576 seek=15495 conv=notrunc && sync"
S=$(( $(stat -f %z "$IMG") / 1048576 ))
want=$(dd if="$IMG" bs=1048576 skip=15495 count=$((S - 15495)) 2>/dev/null | shasum -a 256 | cut -c1-64)
got=$(adb shell "dd if=/dev/block/sda15 bs=1048576 skip=15495 count=$((S - 15495)) 2>/dev/null | sha256sum" | cut -c1-64)
[ "$want" = "$got" ] || { echo "written tail does not match ($got vs $want); not booting"; exit 1; }
echo "tail verified ${want:0:12}"

say "boot"
adb reboot bootloader
fastboot boot "$TOP/ios.img"
