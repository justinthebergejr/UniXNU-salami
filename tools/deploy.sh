#!/usr/bin/env bash
# One test cycle: build the kernel and payload, pack the root image with the payload, write what changed to unixnu (sda15) from
# recovery, and fastboot-boot the iOS image. Stops at the first failure, so an old payload is never written by accident.
#
#   tools/deploy.sh            full cycle (the phone must be in recovery with ADB on before the write step; the script waits)
#   tools/deploy.sh --no-build pack and write the current payload again
#   tools/deploy.sh --full     also write the OS and SystemOS windows (first install, or after the IPSW or the windows change)
# Options combine. Normally only the manifest and everything from the first data object on are written; that offset comes from the
# root image's layout (userdata-root.json), and the windows must match the last full write.
set -euo pipefail
BUILD=1 FULL=0
for a in "$@"; do
  case $a in --no-build) BUILD=0 ;; --full) FULL=1 ;; *) echo "unknown option $a"; exit 1 ;; esac
done
DEV=$(cd "$(dirname "$0")/.." && pwd)
TOP=$(dirname "$DEV")
UX=$TOP/UniXNU
WORK=${SALAMI_OUT:-$HOME/salami-build/out}/salami/ios-27.0.1-24A446/salami_ios27
IMG=$UX/out/salami/ios-27.0.1-24A446/salami_ios27/userdata/userdata-root.img
LAYOUT=${IMG%.img}.json
SEED=${SALAMI_SEED_DIR:-$HOME/salami-backup/seed}
WRITTEN=$SEED/written-windows.txt            # the windows (name, offset, size, sha256) of the last full write
say() { printf '\n== %s\n' "$*"; }

# The platform seed stays out of git: $SEED/chip-id (or UNIXNU_UNIQUE_CHIP_ID).
[ -n "${UNIXNU_UNIQUE_CHIP_ID:-}" ] || [ ! -f "$SEED/chip-id" ] || UNIXNU_UNIQUE_CHIP_ID=$(tr -d ' \n' < "$SEED/chip-id")
[ -n "${UNIXNU_UNIQUE_CHIP_ID:-}" ] || { echo "put your platform seed in $SEED/chip-id (or export UNIXNU_UNIQUE_CHIP_ID)"; exit 1; }
export UNIXNU_UNIQUE_CHIP_ID

if [ "$BUILD" = 1 ]; then
  say "build (kernel + payload)"
  start=$(date +%s)
  "$DEV/tools/build-local.sh"
  [ "$(stat -f %m "$WORK/payload/payload.img")" -ge "$start" ] || { echo "payload.img was not rebuilt; stopping"; exit 1; }
fi

say "boot menu switches"
# Each entry boots the same image with one more feature switched off (a KEY=0 on the command line beats the built-in argument), so a
# stacked build that misbehaves is narrowed down on the phone, without a rebuild.
# SALAMI_DEFAULT=<id> boots that entry unless another is picked (SALAMI_DEFAULT=v-quiet: the amplifier test without the boot tone).
python3 "$DEV/tools/salami-menu.py" "$WORK/payload/payload.img" --timeout 5 --default "${SALAMI_DEFAULT:-xnu}" \
  --variant 'v-noappsync|iOS - no AppSync (brightness)|appsync=0 !log-audio' \
  --variant 'v-nobacklight|iOS - no brightness driver|sheng-backlight=0 !log-audio' \
  --variant 'v-oldscan|iOS - old Wi-Fi scan|sheng-wifi-scan=0 !log-audio' \
  --variant 'v-quiet|iOS - silent speaker test|sheng-audio-atten=90 !log-wifi' \
  --variant 'v-notfa|iOS - no speaker amps|sheng-audio-tfa=0 !log-wifi' \
  --variant 'v-noaudio|iOS - no audio path|sheng-audio=0 !log-audio' \
  --variant 'v-safe|iOS - safe (no AppSync, brightness, Wi-Fi log, audio)|appsync=0 sheng-backlight=0 sheng-touch-us=3 sheng-wifi-scan=0 sheng-audio=0 !log-audio !log-wifi' \
  | tail -1

say "root image with the payload"
cd "$UX"
./unixnu build userdata --object OS.vroot="$DEV/out/salami/vroot/OS.vroot" --object SystemOS.vroot="$DEV/out/salami/vroot/SystemOS.vroot" \
  --object Payload="$WORK/payload/payload.img" | grep -v "flash it yourself"
[ "$(stat -f %m "$IMG")" -ge "$(stat -f %m "$WORK/payload/payload.img")" ] || { echo "root image older than the payload; stopping"; exit 1; }

say "layout"
[ "$(stat -f %m "$LAYOUT")" -ge "$(stat -f %m "$IMG")" ] || { echo "$LAYOUT is older than the root image; stopping"; exit 1; }
layout=$(python3 - "$LAYOUT" "$(stat -f %z "$IMG")" <<'PY'
import json, sys
d = json.load(open(sys.argv[1])); M = 1 << 20
assert d['image_bytes'] == int(sys.argv[2]), 'layout and root image sizes differ'
first = min(o['offset'] for o in d['objects'])
assert first % M == 0 and d['image_bytes'] % M == 0, 'objects or image end not MiB-aligned'
assert all(w['offset'] + w['size'] <= first for w in d['windows']), 'a window reaches into the data objects'
print(first // M, d['image_bytes'] // M, d['image_sha256'])
print(' '.join(f"{w['name']}:{w['offset']}:{w['size']}:{w['sha256']}" for w in d['windows']))
PY
)
read -r TAIL S IMGSHA <<<"$(sed -n 1p <<<"$layout")"
WIN=$(sed -n 2p <<<"$layout")
echo "objects from MiB $TAIL, image $S MiB"
if [ "$FULL" = 0 ]; then
  if [ ! -f "$WRITTEN" ]; then
    echo "no record of the last full write; assuming the phone holds these windows (run --full if unsure)"
    mkdir -p "$SEED" && printf '%s\n' "$WIN" > "$WRITTEN"
  fi
  [ "$(cat "$WRITTEN")" = "$WIN" ] || { echo "the OS/SystemOS windows changed since the last full write; run tools/deploy.sh --no-build --full"; exit 1; }
fi

say "phone: recovery with ADB on (Erweitert > ADB aktivieren)"
until "$DEV/tools/rec.sh" >/dev/null 2>&1; do printf '.'; sleep 3; done
echo " root ok"

G='test "$(readlink -f /dev/block/by-name/unixnu)" = /dev/block/sda15'
if [ "$FULL" = 1 ]; then
  say "write the whole root image ($S MiB)"
  dd if="$IMG" bs=1048576 2>/dev/null | adb exec-in "$G && dd of=/dev/block/sda15 bs=1048576 conv=notrunc && sync"
  got=$(adb shell "dd if=/dev/block/sda15 bs=1048576 count=$S 2>/dev/null | sha256sum" | cut -c1-64)
  [ "$got" = "$IMGSHA" ] || { echo "written image does not match ($got vs $IMGSHA); not booting"; exit 1; }
  printf '%s\n' "$WIN" > "$WRITTEN"
  echo "image verified ${IMGSHA:0:12}"
else
  say "write the manifest and the tail from MiB $TAIL"
  dd if="$IMG" bs=1048576 count=1 2>/dev/null | adb exec-in "$G && dd of=/dev/block/sda15 bs=1048576 conv=notrunc && sync"
  dd if="$IMG" bs=1048576 skip="$TAIL" 2>/dev/null | adb exec-in "$G && dd of=/dev/block/sda15 bs=1048576 seek=$TAIL conv=notrunc && sync"
  for part in "0 1 manifest" "$TAIL $((S - TAIL)) tail"; do
    read -r off cnt what <<<"$part"
    want=$(dd if="$IMG" bs=1048576 skip="$off" count="$cnt" 2>/dev/null | shasum -a 256 | cut -c1-64)
    got=$(adb shell "dd if=/dev/block/sda15 bs=1048576 skip=$off count=$cnt 2>/dev/null | sha256sum" | cut -c1-64)
    [ "$want" = "$got" ] || { echo "written $what does not match ($got vs $want); not booting"; exit 1; }
    echo "$what verified ${want:0:12}"
  done
fi

say "boot"
adb reboot bootloader
fastboot boot "$TOP/ios.img"
