#!/usr/bin/env bash
# Makes out/salami/firmware.dtb, the DTB that `./unixnu bootimg` packs into the boot image (board.toml [bootimg] dtb).
# Source: Mu-Silicium Resources/DTBs/salami.dtb (a OnePlus 11's live DTB). The Android bootloader rewrites /chosen at boot and adds
# the real initrd range of the payload, so the stale linux,initrd-start/-end of the captured DTB are removed (as aston's firmware.dtb).
# Needs dtc/fdtput: brew install dtc
# usage: tools/make-firmware-dtb.sh [path/to/Mu-Silicium]
set -euo pipefail
MU=${1:-../Mu-Silicium}
REPO=$(cd "$(dirname "$0")/.." && pwd)
SRC="$MU/Resources/DTBs/salami.dtb"
DST="$REPO/out/salami/firmware.dtb"
[ -f "$SRC" ] || { echo "missing $SRC (clone Project-Silicium/Mu-Silicium next to this repo)" >&2; exit 1; }
command -v fdtput >/dev/null || { echo "fdtput not found: brew install dtc" >&2; exit 1; }
mkdir -p "$(dirname "$DST")"
cp "$SRC" "$DST"
for prop in linux,initrd-start linux,initrd-end; do
  fdtput -d "$DST" /chosen "$prop" 2>/dev/null || true
done
# The splash range board.toml [bootimg] dtb_node expects: Mu-Silicium salamiPkg "Display Reserved" 0xB8000000 + 0x2B00000.
echo "wrote $DST ($(wc -c < "$DST") bytes)"
fdtget -t x "$DST" /chosen linux,initrd-start >/dev/null 2>&1 && { echo "initrd keys still present" >&2; exit 1; } || true
