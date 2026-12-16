# CoreFP Darwin probe

This prototype builds a Mach-O wrapper around a local copy of the AArch64 Android
`libCoreFP.so`. The wrapper preserves the original virtual offsets between code
and data. The Darwin linker and dyld handle the imported pointers and image
rebases. The build signs the resulting Mach-O files with an ad hoc signature.

Pass the original Apple Music ARM64 split APK or an extracted `libCoreFP.so`.
The APK and the generated binaries belong in local storage.

## macOS

Run from the salami checkout on an Apple silicon Mac with Xcode.

```sh
apk="/path/to/split_config.arm64_v8a.apk"
bash tools/corefp-darwin/build.sh macos "$apk" out/corefp-darwin/macos
out/corefp-darwin/macos/corefp-smoke \
  "$PWD/out/corefp-darwin/macos/libCoreFPDarwin.dylib" --probe-jni
```

For the supplied Apple Music 7.1.0 beta ARM64 split, the probe resolves
`JNI_OnLoad` and returns `0x00010006` (`JNI_VERSION_1_6`) with zero
`GetEnv` calls. The probe supplies only the JNI invocation table and reports
that a Java environment is unavailable if the library asks for one.

```sh
bash tools/corefp-darwin/test.sh
```

The synthetic fixture also requires `ld.lld`. It builds its own AArch64 ELF,
checks code execution and a data rebase, and exercises an Android property
import.

## Salami

```sh
bash tools/corefp-darwin/build.sh ios "$apk" out/corefp-darwin/ios
```

The build produces `out/corefp-darwin/ios/CoreFPProbe.ipa` for salami's
arm64e iOS 27 profile.
Its ad hoc signature includes the probe's `application-identifier` entitlement
for installation through the port's AppSync workflow. USB installation and
registration of `org.unixnu.salami.corefp-probe` passed on salami.
The plain arm64 app hit a pointer-authentication fault during dyld startup.
The arm64e build launched on salami, loaded both dylibs and displayed
`JNI_OnLoad returned 0x00010006`.

Open **CoreFP Probe** and tap **Run CoreFP probe** to see the load result, JNI
version and `GetEnv` request count. The app also emits the result to the device
log with the tag `[CoreFPProbe]`.

The ABI shim translates common clocks, `gettimeofday`, Android's once flag,
errno and absent Android properties. File, network, dynamic loading and
unsupported pthread operations return a diagnostic error. The probe runs
in its own app process.

## Stock App Store test

The **App Store service test** boot entry sets `sheng-store=1`, which restores
the original iOS 27.0.1 `com.apple.fairplayd.H2` and `com.apple.adid` jobs
under the light boot policy. The default iOS entry uses the normal light
policy. The experiment uses the original Apple launchd jobs, services and
authorization flow.

The 24A446 IPSW defines the daemon at `/usr/sbin/fairplayd.H2`. Its launchd
job owns the FairPlay Mach services, and the executable imports IOKit,
Security, AuthKit and MobileGestalt. The Android library's `JNI_OnLoad` test
confirms entry-point execution. The daemon client interface and device
dependencies still need runtime evidence before connecting the bridge.

Verify Safari can reach the internet on Wi-Fi and the phone's date is current.
Then use the stock App Store to acquire a free app with an authorized account.
Record the storefront, installation and launch as separate checkpoints.
On the first baseline boot, App Store reported `NSURLErrorDomain -1009`
and `No network route` before acquisition. After Wi-Fi connected and the
clock synchronized, Safari loaded apple.com. The App Store still displayed
**Cannot Connect**, and both App Store processes logged that they could
not obtain the hardware platform. The stock-service test entry is available
in the rebuilt payload. It awaits a recovery deployment and device boot.
