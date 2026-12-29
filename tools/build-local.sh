#!/usr/bin/env bash
# Local macOS build of the salami kernel and payload: the same steps as .github/workflows/package.yml, on this Mac.
#
#   tools/build-local.sh            build kernel + payload (reuses the saved installation seed)
#   tools/build-local.sh --setup    only prepare the UniXNU-ci worktree, drivers and patches, then stop
#   tools/build-local.sh --verify-patches  only check that the worktree holds every patch of unixnu-patches/
#
# Layout (siblings of this repository):
#   ../UniXNU        your UniXNU checkout (main; used for the firmware). Its git objects back the worktree below.
#   ../UniXNU-ci     a git worktree of it at the CI pin 00f47f6, where all unixnu-patches apply.
#   ../Mu-Silicium   only Font.h of FrameBufferSerialPortLib is read here.
# The IPSW extraction of ../UniXNU/out/ipsw is shared (symlink), so the OS images are not unpacked twice.
#
# Needs: Xcode (xcodebuild), UNIXNU_UNIQUE_CHIP_ID (the platform seed), the installation seed from the first CI run
# (data.dbr + inputs.json, default ~/salami-backup/seed), and UNIXNU_IPSW or the IPSW next to the repositories.
set -euo pipefail

PIN=00f47f6875749dec49bb782718dff1de28006856      # = .github/workflows/package.yml
AKS_FALLBACK=58e5461ed3b751e4c91426b72d8686419abe9550
DEV=$(cd "$(dirname "$0")/.." && pwd)
TOP=$(dirname "$DEV")
UX=$TOP/UniXNU
CI=$TOP/UniXNU-ci
MU=$TOP/Mu-Silicium
SEED=${SALAMI_SEED_DIR:-$HOME/salami-backup/seed}
# Build output lives outside ~/Documents: with iCloud "Desktop & Documents" the files there get extended attributes while they are
# written, and codesign refuses the Metal plugin ("resource fork, Finder information, or similar detritus"). UNIXNU_OUT moves the whole
# output root (tree, logs, runtime, payload); the IPSW extraction and the source feeds stay where they are and are linked.
OUT=${SALAMI_OUT:-$HOME/salami-build/out}
WORK=$OUT/salami/ios-27.0.1-24A446/salami_ios27
say() { printf '\n== %s\n' "$*"; }
die() { printf 'build-local: %s\n' "$*" >&2; exit 1; }

say "tools"
export PATH="$HOME/.cargo/bin:/opt/homebrew/opt/llvm/bin:/opt/homebrew/opt/lld/bin:/opt/homebrew/opt/bison/bin:$PATH"
need=(dtc llvm lld cmake mtools ninja glslang shaderc spirv-tools bison pkgconf rustup)
missing=(); for f in "${need[@]}"; do brew list --formula "$f" >/dev/null 2>&1 || missing+=("$f"); done
command -v ipsw >/dev/null || missing+=(blacktop/tap/ipsw)
if [ ${#missing[@]} -gt 0 ]; then echo "brew install ${missing[*]}"; brew install "${missing[@]}"; fi
rustup toolchain list | grep -q '^1.98.0' || rustup toolchain install 1.98.0 --profile minimal --component rust-src
ok=1
for t in clang xcodebuild make git ninja cmake dtc fdtget fdtput aea compression_tool mformat mcopy mtype ipsw lld-link llvm-nm llvm-objcopy; do
  command -v "$t" >/dev/null || { echo "missing tool: $t"; ok=0; }
done
[ -f "$MU/Silicon/Silicium/SiliciumPkg/Library/FrameBufferSerialPortLib/Font.h" ] || { echo "missing Font.h in $MU"; ok=0; }
[ "$ok" = 1 ] || die "install the missing tools above"
xcodebuild -version | sed -n 1p   # not head: under pipefail its early close fails the pipe

say "UniXNU worktree at ${PIN:0:7}"
[ -d "$UX/.git" ] || die "no UniXNU checkout at $UX"
if [ ! -e "$CI/.git" ]; then
  git -C "$UX" fetch -q origin "$PIN" || true
  git -C "$UX" worktree add --detach "$CI" "$PIN"
fi
[ "$(git -C "$CI" rev-parse HEAD)" = "$PIN" ] || die "$CI is not at $PIN"

if [ ! -f "$CI/.salami-prepared" ]; then
  say "UniXNU submodules"
  for p in $(git -C "$CI" config -f .gitmodules --get-regexp '^submodule\..*\.path$' | awk '{print $2}'); do
    [ "$p" = drivers/AppleKeyStoreState ] && continue
    git -C "$CI" submodule update --init --recursive -- "$p"
  done
  if ! git -C "$CI" submodule update --init --recursive -- drivers/AppleKeyStoreState; then
    git -C "$CI/drivers/AppleKeyStoreState" fetch -q origin "$AKS_FALLBACK"
    git -C "$CI/drivers/AppleKeyStoreState" checkout -q --detach "$AKS_FALLBACK"
    git -C "$CI" update-index --cacheinfo "160000,$AKS_FALLBACK,drivers/AppleKeyStoreState"
    echo "AppleKeyStoreState at ${AKS_FALLBACK:0:7} instead of the unfetchable pin"
  fi

  say "driver checkouts"
  git config --global core.sparseCheckoutCone false
  bash "$DEV/scripts/fetch-aston-drivers.sh" "$DEV"

  say "upstream Mesa patch"
  python3 "$DEV/scripts/fix-upstream-mesa-patch.py" "$CI"

  say "iOS 27 profile and component patches"
  for p in "$DEV"/unixnu-patches/*.patch; do echo "apply $(basename "$p")"; git -C "$CI" apply "$p"; done
  for d in "$DEV"/unixnu-patches/*/; do
    c=$(basename "$d"); path=drivers/$c
    [ -d "$CI/$path" ] || path=kits/$c
    [ -d "$CI/$path" ] || die "no component checkout for $c"
    for p in "$d"*.patch; do echo "apply $c/$(basename "$p")"; git -C "$CI/$path" apply "$p"; done
  done
  cp "$DEV/scripts/fileset-24A446-d94ap-symbols.json" "$CI/kits/XnuPrelink/fixtures/"

  # Share the IPSW extraction (decrypted OS/SystemOS images, kernelcache) with the main checkout.
  mkdir -p "$CI/out" "$UX/out/ipsw"
  [ -e "$CI/out/ipsw" ] || ln -s "$UX/out/ipsw" "$CI/out/ipsw"
  touch "$CI/.salami-prepared"
fi
# A tree prepared earlier does not get patches added since, so compare it with unixnu-patches/ before every build. SALAMI_PATCH_CHECK=0
# builds anyway (while editing the tree, before the patch is written).
say "patches"
if ! python3 "$DEV/tools/verify-patches.py" "$CI"; then
  [ "${SALAMI_PATCH_CHECK:-1}" = 0 ] || die "$CI does not match unixnu-patches/. Apply the missing patch there with git apply, or save your edit as a patch"
fi
[ "${1:-}" = "--verify-patches" ] && exit 0
[ "${1:-}" = "--setup" ] && { say "setup done: $CI"; exit 0; }

# Local macOS only: files under ~/Documents carry extended attributes that codesign refuses ("resource fork, Finder information, or
# similar detritus not allowed"); clear them on the Metal plugin bundle before it is signed. CI runners never need this.
f="$CI/scripts/build-adreno-metal-plugin.py"
if ! grep -q "'xattr', '-cr'" "$f"; then
  python3 - "$f" <<'PY'
import sys
p = sys.argv[1]; s = open(p).read()
old = "subprocess.run(['codesign', '--force', '--sign', '-', '--pagesize', '4096', '--identifier', 'org.blu-sharky.NativeAdrenoMetal',"
assert s.count(old) == 1
open(p, 'w').write(s.replace(old, "subprocess.run(['xattr', '-cr', bundle], check=True)\n" + old))
PY
fi

f="$CI/scripts/build-boot-runtime.py"
if ! grep -q "detritus" "$f"; then
  python3 - "$f" <<'PY'
import sys
p = sys.argv[1]; s = open(p).read()
old = "def run(*command, **kwargs):\n    subprocess.run([str(part) for part in command], check=True, **kwargs)\n"
new = ("def run(*command, **kwargs):\n"
       "    # Local macOS build: clear the extended attributes codesign refuses as detritus on every path it is given.\n"
       "    if command and str(command[0]) == 'codesign':\n"
       "        for part in command[1:]:\n"
       "            if not str(part).startswith('-') and Path(str(part)).exists():\n"
       "                subprocess.run(['xattr', '-cr', str(part)], check=False)\n"
       "    subprocess.run([str(part) for part in command], check=True, **kwargs)\n")
assert s.count(old) == 1
open(p, 'w').write(s.replace(old, new))
PY
fi

say "output root $OUT"
mkdir -p "$OUT"
for d in ipsw feeds; do
  if [ ! -e "$OUT/$d" ]; then mkdir -p "$CI/out/$d"; ln -s "$CI/out/$d" "$OUT/$d"; fi
done
export UNIXNU_OUT="$OUT"
# aston scripts find the UniXNU checkout four levels above the tree, which only holds for out/ inside the checkout.
export UNIXNU_ROOT="$CI"
OLD="$CI/out/salami/ios-27.0.1-24A446/salami_ios27/runtime"

say "platform seed and installation seed"
[ -n "${UNIXNU_UNIQUE_CHIP_ID:-}" ] || [ ! -f "$SEED/chip-id" ] || UNIXNU_UNIQUE_CHIP_ID=$(tr -d ' \n' < "$SEED/chip-id")
[ -n "${UNIXNU_UNIQUE_CHIP_ID:-}" ] || die "put your platform seed in $SEED/chip-id (or export UNIXNU_UNIQUE_CHIP_ID)"
export UNIXNU_UNIQUE_CHIP_ID
mkdir -p "$WORK/runtime"
if [ ! -f "$WORK/runtime/data.dbr" ] && [ -f "$OLD/data.dbr" ]; then
  cp "$OLD/data.dbr" "$WORK/runtime/"                      # the seed of the earlier builds under ~/Documents
  [ -f "$OLD/inputs.json" ] && cp "$OLD/inputs.json" "$WORK/runtime/"
fi
if [ ! -f "$WORK/runtime/data.dbr" ]; then
  # The artifact may keep its runtime/ directory: take data.dbr wherever it is below $SEED. inputs.json (only a sha256
  # record of the seed) is optional; runtime.py binds the seed's Data UUID into the kernel configuration itself.
  dbr=$(find "$SEED" -name data.dbr -type f 2>/dev/null | sed -n 1p)
  [ -n "$dbr" ] || die "no installation seed (data.dbr) under $SEED: gh run download 47268324283 -n installation-seed -D $SEED"
  cp "$dbr" "$WORK/runtime/"
  [ -f "$(dirname "$dbr")/inputs.json" ] && cp "$(dirname "$dbr")/inputs.json" "$WORK/runtime/"
fi
shasum -a 256 "$WORK/runtime/data.dbr"

say "speaker amplifier settings"
# package/SalamiTfaConfig.h from the vendor TFA container (docs/development.md "Speakers"); without it the amplifiers are only identified.
python3 "$DEV/scripts/prepare-salami-tfa.py"

say "kernel and payload"
cd "$CI"
export UNIXNU_DEVICE="$DEV" UNIXNU_UEFI="$MU" UNIXNU_SEED_FIRST_BOOT_MIGRATION=1
# The kernel's Wi-Fi stack (scripts/build-gop-legacy-display-27.py). ASTON_WIFI=0 tools/build-local.sh builds without it, for
# example if the link reports "Native code would collide with collection data" (the iPhone17,2 fileset leaves little room).
export ASTON_WIFI="${ASTON_WIFI:-1}"
# AppSync (for its backboardd brightness tweak) is pinned to the iPadOS binaries; take the iPhone17,2 ones of the same build
# (unixnu-patches/0005). The learned hashes are printed in the runtime log.
export UNIXNU_APPSYNC_LEARN=1
[ -n "${UNIXNU_IPSW:-}" ] || { [ -f "$TOP/iPhone17,2_27.0.1_24A446_Restore.ipsw" ] && export UNIXNU_IPSW="$TOP/iPhone17,2_27.0.1_24A446_Restore.ipsw"; }
start=$(date +%s)
./unixnu defconfig salami_ios27_defconfig -D "$DEV"
./unixnu fetch -D "$DEV"
./unixnu ipsw fetch -D "$DEV"
./unixnu build kernel payload -D "$DEV"
say "done in $(( ($(date +%s) - start) / 60 )) min"
ls -la "$WORK/kernel/kernel.macho" "$WORK/payload/payload.img"
echo "boot image: cd $UX && ./unixnu bootimg --uefi $MU --dtb $DEV/out/salami/firmware.dtb --ramdisk $WORK/payload/payload.img -o $TOP/ios.img"
