#!/usr/bin/env bash
set -euo pipefail

if [ "$#" -lt 3 ]; then
    echo "usage: $0 macos|ios INPUT.so|ARM64_SPLIT.apk OUTPUT_DIR [ELF_EXPORT ...]" >&2
    exit 2
fi
case "$1" in
    macos) sdk=macosx; target=arm64-apple-macos14.0 ;;
    ios) sdk=iphoneos; target=arm64e-apple-ios27.0 ;;
    *) echo "unknown platform: $1" >&2; exit 2 ;;
esac
input=$2
out=$3
shift 3
if [ "$#" = 0 ]; then set -- JNI_OnLoad; fi
here=$(cd "$(dirname "$0")" && pwd)
mkdir -p "$out"
temp=$(mktemp -d)
trap 'rm -rf "$temp"' EXIT
case "$input" in
    *.apk)
        python3 - "$input" "$temp/input.so" <<'PY'
import sys
from pathlib import Path
from zipfile import ZipFile

entry = "lib/arm64-v8a/libCoreFP.so"
with ZipFile(sys.argv[1]) as archive:
    matches = [item for item in archive.infolist() if item.filename == entry]
    if len(matches) != 1 or matches[0].file_size > 64 * 1024 * 1024:
        sys.exit(f"expected one bounded {entry} in the Android split APK")
    Path(sys.argv[2]).write_bytes(archive.read(matches[0]))
PY
        input="$temp/input.so"
        ;;
esac
flags=(-target "$target" -isysroot "$(xcrun --sdk "$sdk" --show-sdk-path)")
exports=()
for symbol in "$@"; do exports+=(--export "$symbol"); done

python3 "$here/convert.py" "$input" "$temp/image.S" "${exports[@]}"
xcrun --sdk "$sdk" clang "${flags[@]}" -std=c11 -D_DARWIN_C_SOURCE -Wall -Wextra -Werror -dynamiclib \
    "$here/android-abi.c" -install_name @loader_path/libCoreFPAndroidABI.dylib -o "$temp/libCoreFPAndroidABI.dylib"
xcrun --sdk "$sdk" clang "${flags[@]}" -dynamiclib "$temp/image.S" "$temp/libCoreFPAndroidABI.dylib" \
    -install_name @loader_path/libCoreFPDarwin.dylib -o "$temp/libCoreFPDarwin.dylib"
python3 "$here/convert.py" "$input" "$temp/image.S" --verify "$temp/libCoreFPDarwin.dylib"
xcrun --sdk "$sdk" clang "${flags[@]}" -std=c11 -D_DARWIN_C_SOURCE -Wall -Wextra -Werror \
    "$here/smoke.c" "$here/probe.c" -o "$temp/corefp-smoke"
for product in libCoreFPAndroidABI.dylib libCoreFPDarwin.dylib corefp-smoke; do
    codesign --force --sign - "$temp/$product"
    codesign --verify --strict "$temp/$product"
    cp "$temp/$product" "$out/$product"
done

if [ "$sdk" = iphoneos ]; then
    app="$temp/Payload/CoreFPProbe.app"
    mkdir -p "$app/Frameworks"
    cp "$here/Info.plist" "$app/Info.plist"
    cp "$temp/libCoreFPDarwin.dylib" "$temp/libCoreFPAndroidABI.dylib" "$app/Frameworks/"
    xcrun --sdk "$sdk" clang "${flags[@]}" -D_DARWIN_C_SOURCE -fobjc-arc -Wall -Wextra -Werror \
        "$here/app.m" "$here/probe.c" -framework UIKit -framework Foundation -o "$app/CoreFPProbe"
    bundle_id=$(plutil -extract CFBundleIdentifier raw -o - "$app/Info.plist")
    plutil -create xml1 "$temp/Entitlements.plist"
    plutil -insert application-identifier -string "UNIXNUDEV1.$bundle_id" "$temp/Entitlements.plist"
    codesign --force --sign - --entitlements "$temp/Entitlements.plist" --generate-entitlement-der "$app"
    codesign --verify --deep --strict "$app"
    (cd "$temp" && zip -q -r CoreFPProbe.ipa Payload)
    cp "$temp/CoreFPProbe.ipa" "$out/CoreFPProbe.ipa"
fi
