#!/usr/bin/env bash
# Copies this phone's own sensor settings and calibration from recovery, for the motion and light sensors (docs/known-issues.md, #28).
# Only reads from the phone. The files describe one phone and stay outside the repository, in $OUT (default ~/salami-backup/sensors).
# SLOT is the slot of the Android system installed last (default b: on the phone this was written for, its images overwrote part of slot A's).
#   tools/rec.sh, then tools/pull-sensor-files.sh
set -euo pipefail
OUT=${OUT:-$HOME/salami-backup/sensors} SLOT=${SLOT:-b}
DIR=$(cd "$(dirname "$0")" && pwd)
"$DIR/rec.sh"
mkdir -p "$OUT/soc0" "$OUT/persist"
TMP=$(mktemp -d "$OUT/tmp.XXXXXX")
trap 'rm -f "$TMP"/*.img; rmdir "$TMP"' EXIT

# "start count" in 4 KiB blocks of a slice of Android's super partition, from super's own table. This recovery can neither map the slices nor
# read through a loop device, so they are copied to the Mac and read here.
slice() {
  adb exec-out 'dd if=/dev/block/by-name/super bs=4096 count=64 2>/dev/null' | python3 -I -c '
import struct, sys
d, name = sys.stdin.buffer.read(), sys.argv[1]
assert struct.unpack_from("<I", d, 4096)[0] == 0x616c4467, "no partition table in super"
o = 12288 + struct.unpack_from("<I", d, 4136)[0] * (name[-1] == "b")
assert struct.unpack_from("<I", d, o)[0] == 0x414C5030, "no table for this slot"
b, t = o + struct.unpack_from("<I", d, o + 8)[0], [struct.unpack_from("<III", d, o + 80 + 12 * i) for i in range(2)]
for i in range(t[0][1]):
    found, _, first, count, _ = struct.unpack_from("<36sIIII", d, b + t[0][0] + t[0][2] * i)
    if found.rstrip(b"\0").decode() == name:
        assert count == 1, "in more than one piece"
        sectors, kind, start, _ = struct.unpack_from("<QIQI", d, b + t[1][0] + t[1][2] * first)
        assert kind == 0
        print(start // 8, sectors // 8)
        sys.exit()
sys.exit("no " + name)' "$1"
}
take() {
  local name=$1 path=$2 range start count
  range=$(slice "${name}_$SLOT")
  read -r start count <<<"$range"
  echo "$name: copying $((count / 256)) MiB"
  adb exec-out "dd if=/dev/block/by-name/super bs=4096 skip=$start count=$count 2>/dev/null" > "$TMP/$name.img"
  python3 -I "$DIR/erofs-extract.py" "$TMP/$name.img" "$path" "$OUT/$name"
}
take vendor etc/sensors
take odm etc/sensor

adb shell 'mkdir -p /tmp/sensor-persist; mount -t ext4 -o ro,noload /dev/block/by-name/persist /tmp/sensor-persist'
adb exec-out 'cd /tmp/sensor-persist/sensors && tar -cf - .' | tar -C "$OUT/persist" -xf -
adb shell umount /tmp/sensor-persist
echo "persist: $(find "$OUT/persist" -type f | wc -l | tr -d ' ') files"
for f in soc_id hw_platform platform_subtype platform_subtype_id platform_version revision family machine; do
  adb shell "cat /sys/devices/soc0/$f 2>/dev/null" > "$OUT/soc0/$f"
done
echo "saved in $OUT"
