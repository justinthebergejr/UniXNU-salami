#!/usr/bin/env bash
# Builds Salami Test. Without options: a signed IPA in $OUT (default ~/salami-build/testapp), with a wildcard development profile that is
# already on this Mac (nothing is registered with Apple). --install also puts it on the connected phone, --simulator builds for the simulator.
set -euo pipefail
DIR=$(cd "$(dirname "$0")" && pwd)
OUT=${OUT:-$HOME/salami-build/testapp}
ID=org.unixnu.salami.test
SDK=iphoneos TARGET=arm64-apple-ios17.0 PLATFORM=iPhoneOS
[ "${1:-}" != --simulator ] || { SDK=iphonesimulator TARGET=arm64-apple-ios17.0-simulator PLATFORM=iPhoneSimulator; }
APP=$OUT/$SDK/Payload/SalamiTest.app
mkdir -p "$APP"
xcrun --sdk "$SDK" swiftc -parse-as-library -O -target "$TARGET" -swift-version 5 "$DIR/SalamiTest.swift" -o "$APP/SalamiTest"
cat > "$APP/Info.plist" <<PLIST
<?xml version="1.0" encoding="UTF-8"?>
<!DOCTYPE plist PUBLIC "-//Apple//DTD PLIST 1.0//EN" "http://www.apple.com/DTDs/PropertyList-1.0.dtd">
<plist version="1.0"><dict>
<key>CFBundleIdentifier</key><string>$ID</string>
<key>CFBundleName</key><string>SalamiTest</string>
<key>CFBundleDisplayName</key><string>Salami Test</string>
<key>CFBundleExecutable</key><string>SalamiTest</string>
<key>CFBundlePackageType</key><string>APPL</string>
<key>CFBundleShortVersionString</key><string>1.0</string>
<key>CFBundleVersion</key><string>1</string>
<key>CFBundleSupportedPlatforms</key><array><string>$PLATFORM</string></array>
<key>DTPlatformName</key><string>$SDK</string>
<key>MinimumOSVersion</key><string>17.0</string>
<key>LSRequiresIPhoneOS</key><true/>
<key>UIDeviceFamily</key><array><integer>1</integer></array>
<key>UIRequiredDeviceCapabilities</key><array><string>arm64</string></array>
<key>UILaunchScreen</key><dict/>
<key>UIFileSharingEnabled</key><true/>
<key>LSSupportsOpeningDocumentsInPlace</key><true/>
<key>UISupportedInterfaceOrientations</key><array><string>UIInterfaceOrientationPortrait</string><string>UIInterfaceOrientationLandscapeLeft</string><string>UIInterfaceOrientationLandscapeRight</string></array>
<key>NSMicrophoneUsageDescription</key><string>Records five seconds to test the microphone.</string>
<key>NSBluetoothAlwaysUsageDescription</key><string>Looks for nearby devices to test Bluetooth.</string>
<key>NSMotionUsageDescription</key><string>Shows what the motion sensors report.</string>
<key>NSCameraUsageDescription</key><string>Checks which cameras iOS can see.</string>
</dict></plist>
PLIST
plutil -lint -s "$APP/Info.plist"
[ "$SDK" = iphoneos ] || { codesign -f -s - "$APP"; echo "$APP"; exit 0; }

# The newest unexpired wildcard development profile, and an identity whose certificate it lists.
python3 -I - "$APP/embedded.mobileprovision" "$OUT/entitlements.plist" "$OUT/identity" "$ID" <<'PY'
import datetime, glob, hashlib, os, plistlib, subprocess, sys
profile, entitlements, identity, bundle = sys.argv[1:]
owned = subprocess.run(['security', 'find-identity', '-v', '-p', 'codesigning'], capture_output=True, text=True).stdout
best = None
for folder in ('Library/Developer/Xcode/UserData/Provisioning Profiles', 'Library/MobileDevice/Provisioning Profiles'):
    for path in glob.glob(os.path.join(os.path.expanduser('~'), folder, '*.mobileprovision')):
        raw = subprocess.run(['security', 'cms', '-D', '-i', path], capture_output=True).stdout
        if not raw:
            continue
        d = plistlib.loads(raw)
        ent = d.get('Entitlements', {})
        name = ent.get('application-identifier', '')
        signer = next((h for c in d.get('DeveloperCertificates', []) if (h := hashlib.sha1(c).hexdigest().upper()) in owned), None)
        if 'iOS' in d.get('Platform', []) and name.endswith('.*') and ent.get('get-task-allow') and signer and \
                d['ExpirationDate'] > datetime.datetime.now() and (best is None or d['ExpirationDate'] > best[0]):
            best = (d['ExpirationDate'], path, name[:-1] + bundle, d['TeamIdentifier'][0], signer)
if not best:
    sys.exit('no wildcard iOS development profile with a matching certificate on this Mac')
_, path, app, team, signer = best
open(profile, 'wb').write(open(path, 'rb').read())
plistlib.dump({'application-identifier': app, 'com.apple.developer.team-identifier': team, 'get-task-allow': True,
               'keychain-access-groups': [app]}, open(entitlements, 'wb'))
open(identity, 'w').write(signer)
PY
xattr -cr "$APP"
codesign -f -s "$(cat "$OUT/identity")" --entitlements "$OUT/entitlements.plist" --generate-entitlement-der "$APP"
codesign --verify --strict "$APP"
(cd "$OUT/$SDK" && zip -qry ../SalamiTest.ipa Payload)
echo "$OUT/SalamiTest.ipa"
[ "${1:-}" != --install ] || ideviceinstaller install "$OUT/SalamiTest.ipa"
