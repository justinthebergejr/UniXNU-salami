#!/usr/bin/env bash
set -euo pipefail

here=$(cd "$(dirname "$0")" && pwd)
temp=$(mktemp -d)
trap 'rm -rf "$temp"' EXIT
cat > "$temp/fixture.c" <<'C'
extern int __system_property_get(const char *, char *);
static int input = 37;
static int *volatile pointer = &input;

int fixture(void)
{
    char property[92];
    property[0] = 1;
    if (__system_property_get("synthetic.absent", property) != 0 || property[0]) return -1;
    return *pointer + 5;
}
C
xcrun clang -target aarch64-linux-android28 -fPIC -ffreestanding -fno-stack-protector -fno-builtin \
    -c "$temp/fixture.c" -o "$temp/fixture.o"
ld.lld --hash-style=sysv -z max-page-size=0x4000 --no-rosegment -shared "$temp/fixture.o" -o "$temp/fixture.so"
bash "$here/build.sh" macos "$temp/fixture.so" "$temp/result" fixture
"$temp/result/corefp-smoke" "$temp/result/libCoreFPDarwin.dylib" --fixture

if python3 "$here/convert.py" "$temp/fixture.o" "$temp/invalid.S" 2>"$temp/invalid.log"; then
    echo "ELF relocatable object should have been refused" >&2
    exit 1
fi
grep -q 'expected an AArch64 little-endian ELF shared object' "$temp/invalid.log"
echo "ELF loader, rebasing, Android import and invalid-input checks passed"
