#!/usr/bin/env bash
# One test cycle: build the kernel and payload, pack the root image with the payload, write what changed to unixnu (sda15) from
# recovery, and fastboot-boot the iOS image. Stops at the first failure, so an old payload is never written by accident.
#
#   tools/deploy.sh            full cycle (the phone must be in recovery with ADB on before the write step; the script waits)
#   tools/deploy.sh --no-build pack and write the current payload again
#   tools/deploy.sh --no-start leave the phone in fastboot instead of starting iOS
#   tools/deploy.sh --full     also write the OS and SystemOS windows (first install, or after the IPSW or the windows change)
#   tools/deploy.sh --mem 8    give iOS 8 GiB instead of 14 (6 to 14; for this payload, no rebuild). More than 8 needs SALAMI_BOOT_IMG with the
#                              tools/loader changes (default ../ios-12g.img), which take less when there is no such block
# Options combine. Normally only the manifest and everything from the first data object on are written (tools/root-tail.py makes just
# those, without the OS images); the windows are the ones of the last full write. --full builds and writes the whole root image.
set -euo pipefail
BUILD=1 FULL=0 MEM=14
while [ $# -gt 0 ]; do
  case $1 in --no-build) BUILD=0 ;; --full) FULL=1 ;; --no-start) START=0 ;; --mem) MEM=${2:-}; shift ;; *) echo "unknown option $1"; exit 1 ;; esac
  shift
done
case $MEM in 6|7|8|9|10|11|12|13|14) ;; *) echo "--mem takes 6 to 14"; exit 1 ;; esac
DEV=$(cd "$(dirname "$0")/.." && pwd)
TOP=$(dirname "$DEV")
BOOT=${SALAMI_BOOT_IMG:-$TOP/ios-12g.img}
[ -f "$BOOT" ] || { echo "no boot image $BOOT (tools/loader/README.md)"; exit 1; }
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
# SALAMI_DEFAULT=<id> boots that entry unless another is picked (SALAMI_DEFAULT=v-audio: the audio test).
# The phone's screen shows about five entries after iOS: keep the list that short (switches without an entry still work on the line).
python3 "$DEV/tools/salami-menu.py" "$WORK/payload/payload.img" --timeout 5 --default "${SALAMI_DEFAULT:-xnu}" \
  --variant 'v-8g|iOS (8GB)|darwinboot-mem=8' \
  --variant 'v-12g|iOS (12GB)|darwinboot-mem=12' \
  --variant 'v-oldspeed|iOS (12GB) - old speed|darwinboot-mem=12 sheng-membw=0 sheng-prime-core=0 block-pool=0' \
  --variant 'v-perf|iOS (12GB) - record performance|darwinboot-mem=12 !log-sys !log-wifi !log-audio log-input=1 log-display=1 sheng-dpu=2 sheng-diag=1 sheng-diag-export=300' \
  --variant 'v-native|iOS (12GB) - NativeMetal graphics (test)|darwinboot-mem=12 !log-sys !log-wifi !log-audio log-display=1 log-gpu=1 sheng-gpu-native=1' \
  --variant 'v-oldtouch|iOS (12GB) - old touch|darwinboot-mem=12 sheng-touch-smooth=0' \
  --variant 'v-hwtouch|iOS (12GB) - hardware touch bus (test)|darwinboot-mem=12 sheng-touch-geni=1' \
  --variant 'v-noscale|iOS (12GB) - no picture scaling (test)|darwinboot-mem=12 !fb-logical-w !fb-logical-h' \
  --variant 'v-nobt|iOS - no Bluetooth audio|sheng-bt-audio=0' \
  --variant 'v-nohaptic|iOS - no app vibration|sheng-ios-haptics=0 sheng-product-id=0' \
  --variant 'v-full|iOS + all Apple services (test)|!sheng-lite' \
  --variant 'v-oldvideo|iOS - old video and sound path|surface-clean=0 surface-use-command=0 protected-screen=0 text-fixup0=off !log-wifi' \
  --variant 'v-nosound|iOS - no iPhone sound|sheng-audio-hal=0 !log-wifi' \
  --variant 'v-nonew|iOS - without the new features|darwinboot-mem=8 salami-safe=1 wallpaper-freeze=1 surface-clean=0 protected-screen=0 !log-wifi !log-audio' \
  | tail -2

say "memory"
python3 "$DEV/tools/salami-mem.py" "$WORK/payload/payload.img" "$MEM"

if [ "$FULL" = 0 ]; then
  say "manifest and data objects"
  [ -f "$WRITTEN" ] || { echo "no record of the windows on the phone ($WRITTEN); run tools/deploy.sh --no-build --full"; exit 1; }
  PART=$WORK/root-tail
  read -r TAIL S <<<"$(python3 "$DEV/tools/root-tail.py" "$WRITTEN" "$PART" OS.vroot="$DEV/out/salami/vroot/OS.vroot" \
    SystemOS.vroot="$DEV/out/salami/vroot/SystemOS.vroot" Payload="$WORK/payload/payload.img")"
  [ -n "$S" ] || { echo "root-tail.py failed"; exit 1; }
else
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
fi
echo "objects from MiB $TAIL, image $S MiB"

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
  dd if="$PART/manifest.bin" bs=1048576 2>/dev/null | adb exec-in "$G && dd of=/dev/block/sda15 bs=1048576 conv=notrunc && sync"
  dd if="$PART/tail.bin" bs=1048576 2>/dev/null | adb exec-in "$G && dd of=/dev/block/sda15 bs=1048576 seek=$TAIL conv=notrunc && sync"
  for part in "0 1 manifest" "$TAIL $((S - TAIL)) tail"; do
    read -r off cnt what <<<"$part"
    want=$(shasum -a 256 "$PART/$what.bin" | cut -c1-64)
    got=$(adb shell "dd if=/dev/block/sda15 bs=1048576 skip=$off count=$cnt 2>/dev/null | sha256sum" | cut -c1-64)
    [ "$want" = "$got" ] || { echo "written $what does not match ($got vs $want); not booting"; exit 1; }
    echo "$what verified ${want:0:12}"
  done
fi

say "boot"
adb reboot bootloader
# SALAMI_SLOT=b: the ADB recovery is on slot A, SteamOS on slot B; make B the normal power-on slot again. iOS boots from either.
[ -z "${SALAMI_SLOT:-}" ] || fastboot set_active "$SALAMI_SLOT"
if [ "${START:-1}" = 1 ]; then fastboot boot "$BOOT"
else echo "not started; start with: fastboot boot $BOOT"; fi
