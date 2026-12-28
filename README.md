# UniXNU salami: iOS on the OnePlus 11

Device support for the **OnePlus 11 5G (CPH2451, board `salami`, project 22861)**, Qualcomm SM8550-AB, 16 GiB / 256 GiB, for
[UniXNU](https://github.com/UniXNU/UniXNU). It runs **iOS 27.0.1 (24A446)** with the iPhone17,2 identity.

It is a port of [UniXNU-aston](https://github.com/MoyuZJ912/UniXNU-aston) (OnePlus Ace 3, the same SM8550), itself derived from
[UniXNU-sheng](https://github.com/UniXNU/UniXNU-sheng) (Xiaomi Pad 6S Pro, the reference board). Like aston, the package keeps the
kit name `sheng`, the `sheng-*` boot arguments and aston's source names (`aston-*`, `Aston*.c`), because the shared scripts and
drivers address them by those names. aston's own README is kept as `README-aston.md`.

**Experimental.** iOS here runs with Apple's security model largely switched off. Use a spare phone and keep nothing personal on it.

## Status (2026-12-05)

iOS boots to the home screen and is usable by touch. Apps open, Settings works, Wi-Fi browses, Bluetooth accessories pair, the
battery shows its level, the Mac pairs over USB, and Data persists across boots.

| Area | State | Notes |
| --- | --- | --- |
| Boot (firmware, menu, kernel) | Works | Mu-Silicium `salamiPkg` + UniXNU, `fastboot boot` (RAM only); the menu carries switch-off entries (below) |
| Root filesystem, Data | Works | OS and SystemOS windows on `unixnu`, verified against the signed policies; Data 14 GiB, persistent |
| RAM | Works, 12 GiB | Of 16. `tools/deploy.sh` asks for 12 (`--mem 8` for 8); the loader of `tools/loader` steps down 1 GiB at a time when there is no such block, and the menu entry *iOS (8GB)* asks for 8 (Known issues #5) |
| GPU and Metal | Works | Adreno 740 with this phone's own ZAP shader; GPU floor 401 MHz, 1 s touch boost |
| Display geometry | Works | iOS draws 1320x2946 (440x982 points, the 16 Pro Max width) and the GPU scales it to the 1080x2412 scanout |
| Touch | Works | Synaptics S3908 on bit-banged I2C (1 us half period, falls back to 3 us on any error), multi-touch |
| Buttons | Partly | Volume up/down work. The power button turns the screen off, but in the installed image it does not come back on (Known issues #25: fix written, not tried on the phone) |
| Battery, charging | Works | ADSP battery manager over PMIC GLINK (`sheng-adsp=2`); charging shows after a short delay |
| USB | Works | DWC3 at USB 2.0 (the 11 has no SuperSpeed retimer); the Mac asks to trust the phone; `idevicesyslog` works |
| Wi-Fi | Works | WCN7850 (ath12k): scans, joins from Settings, browses, rejoins a known network by itself after a boot (Known issues #1) |
| Bluetooth | Works | WCN7850 on UART14: AirPods pair (AAC-ELD stream set up), mouse works (through AssistiveTouch, as on any iPhone) |
| Brightness | Works | DCS 0x51 to the AMB670YF07 over DSI0 (`sheng-backlight=2`) + AppSync's backboardd tweak (below) |
| Keyboard | Works | Steady with Wi-Fi off too, since the dictation preference is set at boot (2026-12-28) |
| Audio | Works | iOS plays through the speakers (confirmed 2026-12-28): `sheng-audio-hal=3`, kernel IOAudio2 devices and the TFA9873 amps, 12 dB down because no speaker protection runs (Known issues #2). Not tried: calls, recording, Bluetooth headphones |
| Shutdown | Testing | Used to panic at the very end, after the data was written (`initproc exited ... subcode 0xa`); fix below, not tried on the phone yet |
| Real-time clock | Works | Right after a restart, before Wi-Fi (2026-12-28); a cold boot is not tried yet |
| Flashlight | Works | Control Center button lights it and sets its brightness (confirmed 2026-12-28). PM8550 driver from UniXNU/QcomPmicFlash (`sheng-flash`): hold both volume buttons 0.6 s, or the Control Center button, which AppSync's `Flashlight.m` connects to `kern.salami_torch` instead of the camera service. The button did nothing on 2026-12-28 (AVFlashlight's init returned nil without a service object); fixed. Then the button worked but the light stayed dark: SpringBoard's sandbox refuses `sysctl-write kern.salami_torch` (phone log 2026-12-28); `salami-user-apps.patch` lets SpringBoard alone write it, not tried yet |
| Alert slider | Works | Two MXM1120 Hall sensors (`sheng-slider`); iOS takes it as the ring/silent switch (confirmed 2026-12-28, `function-button_ringerab` in the device tree). From the top: ring, vibrate, silent; `sheng-slider=2` is OnePlus's order. iOS knows only ring and silent, so silent is vibrate with the motor held still. The new order is not tried yet |
| Vibration | Partly | PM8550B haptics at this motor's 130 Hz (`sheng-haptics`): the slider's tap works (2026-12-28). SpringBoard's own taps (long press, sliders, passcode) go to it through `kern.salami_haptic` and AppSync's `Haptics.m` (`sheng-ui-haptics`); the sandbox refused those writes too on 2026-12-28, same fix, not tried yet. Taps inside other apps and ringtone vibration are a later step |
| System icons | Works | SF Symbols inside icons (Settings) draw since `sheng-icons=3` (2026-12-28, Known issues #14) |
| Sideloaded and App Store style apps | Testing | A normal app is `arm64`, not `arm64e`; every one died at its first instruction in dyld (Known issues #15). `salami-arm64-apps.patch` (`sheng-arm64-apps`), not tried yet. Apps that need FairPlay still cannot run |
| Camera, cellular | No | |

## What runs where

- **Built-in boot arguments.** The boot line has a 1000-byte limit and is full. Board-wide switches live in
  `PE_builtin_boot_args` (`package/BootWatchdogPolicy.c`): `appsync=1 sheng-backlight=2 sheng-gpu-dcvs-min=4
  sheng-gpu-dcvs-boost-ms=1000 sheng-aks-sls=3 ...`. An argument on the boot line wins, so `name=0` there turns one off.
- **Boot menu switches.** `tools/deploy.sh` runs `tools/salami-menu.py`, which adds diagnostic entries for the same image.
  *iOS* has everything on; *iOS (8GB)* is the same with 8 GiB; *redraw all icons* clears the icon cache on that boot
  (`sheng-icon-reset=1`); *icons drawn in software* is `sheng-icons=2`; *no iPhone sound* is `sheng-audio-hal=0`; *without the new
  features* turns the sound, vibration, slider, flashlight, shutdown fix, icon fix and 12 GiB off. Without an entry, for the boot line:
  `sheng-touch-geni=1` (QUP1 SE4 FIFO I²C with GPIO fallback), `sheng-salami-pmic=1` (PMIC probe), `sheng-audio-tfa=0`, `sheng-store=1`.
- **AppSync** (UniXNU `scripts/appsync`) is on for its `BacklightMode.m`: with `vmm-present`, CoreBrightness otherwise selects
  VMBLControl and drops every brightness request. It is pinned to the iPadOS binaries; `UNIXNU_APPSYNC_LEARN=1`
  (`unixnu-patches/0005`, set by `tools/build-local.sh`) takes the iPhone17,2 ones of the same build and prints their hashes.
  It also lets unsigned user apps install.
- **Wi-Fi firmware** comes from linux-firmware (`firmware/wcn7850/manifest.json`; the blobs are fetched, not committed):
  ```sh
  cd firmware/wcn7850 && for n in amss.bin m3.bin board-2.bin; do
    curl -fL -o $n "https://git.kernel.org/pub/scm/linux/kernel/git/firmware/linux-firmware.git/plain/ath12k/WCN7850/hw2.0/$n?h=20261019"; done
  ```
  Bluetooth's comes from the reference board's pins (`firmware/bluetooth/manifest.json`, fetched by the build).
- **Changes to UniXNU** are patches applied to the `../UniXNU-ci` worktree: `unixnu-patches/000*.patch` (iOS 27 profile, AppSync
  pins), `unixnu-patches/GopFramebuffer/` (logical display size), `unixnu-patches/AdrenoMetal/0002` (the GPU scaling kernel).
  Changes to the driver checkouts are in `drivers/patches/` (QcomDwc3: take over the firmware's SMMU stream match), applied by
  `scripts/fetch-aston-drivers.sh`. A worktree prepared before a patch was added needs it applied by hand (or a fresh `--setup`).

## Hardware

| Part | OnePlus 11 (this unit) |
| --- | --- |
| SoC, RAM, storage | SM8550-AB, 16 GiB, UFS 4.0 |
| Panel | Samsung AMB670YF07, 1440x3216, behind a Pixelworks iris bridge (the firmware framebuffer is 1080x2412) |
| Touch | Synaptics S3908, TouchComm v1, I2C 0x4B on gpio44 SDA / gpio45 SCL; reset gpio24, ATTN gpio25, AVDD gpio10, VCC ldob4 |
| GPU | Adreno 740; ZAP `/vendor/firmware/a740_zap.mbn`, 12088 bytes, sha256 `d099257a…` |
| Keys | PMK8550 PON (power), PM8550 GPIO (volume) |
| Wi-Fi, Bluetooth | WCN7850: PCIe0 with WL_EN gpio80; UART14 (QUP2 SE6) with BT_EN gpio81 (Qualcomm's kalama wiring, unchanged) |
| Battery | 2S pack, gauge behind the ADSP (no gauge on an apps I2C bus, unlike the Ace 3's bq28z610) |
| Audio | WCD938x codec; two NXP TFA9873 amps at 0x34 (reset gpio50) and 0x35 (reset gpio173) on QUP1 SE6 (0xa98000, gpio48/49), ldob15 1.8 V; secondary MI2S on gpio121-124, SD1 to the amps |
| Firmware partition | `modem_a`: FAT16 that claims 320 MiB inside a 300 MiB partition (`package/FatVolume.c` accepts it) |
| iOS partition | `unixnu` = sda15, LBA 52943616..61332223 (32 GiB, 4 KiB blocks); `userdata` = sda14, 185.8 GiB |

Run `tools/salami-collect.sh` on Android to record the installed panel and touch selection. The OnePlus 11 has multiple panel variants.
The collector also records Android's wall-clock epoch alongside the RTC name and epoch when Android exposes them.

## What you need

On the Mac: Xcode (27.x works; CI pins 26.6), Android platform tools, and:

```sh
brew install --cask android-platform-tools
brew install llvm lld dtc mtools cmake ninja unifdef python@3.12 gh libimobiledevice blacktop/tap/ipsw
```

`tools/build-local.sh` installs the rest (Mesa and Rust tools) on its first run.

Side by side in one folder:

```sh
git clone https://github.com/UniXNU/UniXNU.git
git clone --recursive https://github.com/Project-Silicium/Mu-Silicium.git
git clone https://github.com/justinthebergejr/UniXNU-salami.git
```

Plus the iPhone 16 Pro Max IPSW, `iPhone17,2_27.0.1_24A446_Restore.ipsw` (sha256 `2b846dfd…f538`), next to them.

The phone: bootloader unlocked, a custom ROM with a recovery where `adb root` works (crDroid's does), USB debugging on.

## First-time setup

### 1. Firmware and boot image (Mac)

```sh
cd Mu-Silicium && git checkout 147965d && git submodule update --init --recursive
git apply ../UniXNU-salami/firmware/mu-silicium-salami.patch
cd ../UniXNU-salami && tools/make-firmware-dtb.sh ../Mu-Silicium
cd ../UniXNU
git apply ../UniXNU-salami/unixnu-patches/000*.patch          # the iOS 27 (iPhone17,2) profile
./unixnu defconfig salami_ios27_defconfig -D ../UniXNU-salami
./unixnu build firmware --uefi ../Mu-Silicium
./unixnu bootimg --uefi ../Mu-Silicium --dtb ../UniXNU-salami/out/salami/firmware.dtb --ramdisk none -o ../ios.img
```

The firmware patch adds the UniXNU modules and `SalamiPayloadDxe`: the GKI boot loader drops the boot image's ramdisk, so the
iOS payload is read from the `unixnu` partition instead. The boot image carries no ramdisk (`--ramdisk none`).

If BaseTools fails on `VfrLexer.cpp`, build it once serially: `make -C out/feeds/mu_basecore-*/BaseTools/Source/C -j1`.

### 2. The GPU's ZAP shader

With Android booted:

```sh
cd UniXNU-salami
mkdir -p .cache/firmware/aston-gpu/qcom/sm8550/aston
adb pull /vendor/firmware/a740_zap.mbn .cache/firmware/aston-gpu/qcom/sm8550/aston/a740_zap.mbn
```

It must match the pin in `scripts/data/aston-gpu-inputs.json`. It stays out of git (`.cache/`).

### 3. The `unixnu` partition (wipes Android's data)

No TWRP decrypts this phone's `/data` on Android 17, so `tools/salami-partition.py` writes the GPT from the ROM's recovery and
Android's data is formatted afterwards. It reuses UniXNU's `scripts/dual_sys/gpt.py` for validation and the split.

Boot recovery, turn ADB on (Advanced > Enable ADB), then:

```sh
tools/rec.sh                                                   # root ADB in recovery
python3 tools/salami-partition.py plan  --unixnu ../UniXNU --output out/salami/partition-plan
cp out/salami/partition-plan/gpt-*.before ~/salami-backup/     # the original GPT
python3 tools/salami-partition.py apply --unixnu ../UniXNU --output out/salami/partition-applied
```

`apply` asks for a typed confirmation, writes the backup GPT then the primary, and reads both back. Then **reboot to recovery
before Android** and run Factory reset > Format data. Put the printed `unixnu` LBAs in `board.toml` `[userdata]`.

### 4. Root image tables and seed

```sh
python3 scripts/make-vroot-tables.py --unixnu ../UniXNU --policies scripts/policies/ios-27.0.1-24A446 --out out/salami/vroot \
  OS=../UniXNU/out/ipsw/24A446/043-69909-664.dmg SystemOS=../UniXNU/out/ipsw/24A446/043-68526-711.dmg
```

(Run `./unixnu build userdata --dry-run` in UniXNU first if the decrypted `.dmg` files are not there yet.)

Pick a platform seed once and keep it: every build of this installation uses the same one. It stays out of git, in
`~/salami-backup/seed/chip-id` (`UNIXNU_UNIQUE_CHIP_ID` overrides it; CI reads the GitHub secret of that name):

```sh
mkdir -p ~/salami-backup/seed && (umask 077 && openssl rand -hex 8 > ~/salami-backup/seed/chip-id)
```

### 5. Build, write, boot

```sh
tools/deploy.sh
```

It builds the kernel and payload (`tools/build-local.sh`), packs the root image (OS, SystemOS, both `.vroot` tables and the
payload), waits for the phone in recovery with ADB on, writes the changed parts of `unixnu`, verifies them by hash and
`fastboot boot`s `ios.img`. It stops at the first failure. The changed parts are the manifest and everything from the first data
object on, at the offset `userdata-root.json` gives; the OS and SystemOS windows are only written by `--full`, and a normal run
stops if they differ from the last full write (`~/salami-backup/seed/written-windows.txt`).

The first build creates the installation seed. On the **first boot**, pick *Install and boot* > *Erase Data, skip Hello, boot*:
the Data store is blank on a new install and RamBlock refuses a 14 GiB Data volume until it exists. Later boots use the normal
iOS entry.

`tools/deploy.sh --no-build` writes and boots the current payload again. The first root image (16.56 GB), and any whose OS or
SystemOS window changed, has to be written whole once:

```sh
tools/deploy.sh --full
```

Never run the `fastboot flash userdata …` line that `unixnu build userdata` prints: on this phone `userdata` is Android.

## Build notes

- **Two UniXNU checkouts.** The firmware builds on UniXNU main. The kernel builds on the CI pin `00f47f6`, where the ArmCpu and
  AdrenoMetal patches in `unixnu-patches/` apply; `tools/build-local.sh` makes that worktree as `../UniXNU-ci`.
- **Build output outside `~/Documents`.** With iCloud "Desktop & Documents", files there get extended attributes while they are
  written and `codesign` refuses the Metal plugin ("resource fork, Finder information, or similar detritus"). The build writes to
  `~/salami-build/out` (`SALAMI_OUT` to change it) and links the IPSW extraction and the source feeds.
- **Speakers.** `package/SalamiTfa9873.c` configures the amps from the phone's own `tfa98xx.cnt` (vendor `etc/firmware`, inside
  `super`). `tools/build-local.sh` turns it into `package/SalamiTfaConfig.h` (`scripts/prepare-salami-tfa.py`; both stay out of git) from
  `~/salami-backup/audio/tfa98xx.cnt`. Without it the amps are only identified, and the speakers stay silent.
- **The first build** of a fresh tree fails one XNU link on purpose (the bootstrap pass without the board drivers) and continues.
- **CI** (`.github/workflows/package.yml`) builds the same kernel and payload on a macOS runner; download its `salami-ios27` and
  `installation-seed` artifacts.
  CI has not caught up with 2026-12-04's changes: it does not fetch the Wi-Fi firmware blobs, set `ASTON_WIFI` or
  `UNIXNU_APPSYNC_LEARN`, or run `tools/salami-menu.py`. Build locally until it does.

## Diagnostics

The [CoreFP Darwin probe](tools/corefp-darwin/README.md) builds an iOS test app from a local Apple Music ARM64 split APK.
It checks Mach-O loading and the Android library's JNI entry point in the app process.

**Kernel log**, kept in the last 8192 blocks of `unixnu`. From recovery:

```sh
tools/rec.sh && adb exec-out "dd if=/dev/block/sda15 bs=4096 skip=8380416 count=8192 2>/dev/null" > out/salami/logs/log.bin
python3 scripts/read-sheng-log.py --decode out/salami/logs/log.bin --out out/salami/logs
```

Rows by group include `log-sys` (USB, Bluetooth, storage), `log-power` (`[battery]`, `[charger]`, `[rtc]`, `[haptics]`, CPU and GPU
governors), `log-wifi`, `log-audio` (`[adsp]`), `log-input` (touch), `log-display` and `log-gpu`. The `TCH bus=` row records the selected
touch transport and the GENI setup or transfer error if the driver fell back to GPIO.

**iOS system log** over USB (pair once with `idevicepair pair` and tap Trust; needs `sheng-aks-sls=3`, which is built in):

```sh
brew install libimobiledevice
idevicesyslog >> out/salami/logs/syslog.txt      # start it before the phone boots; it connects when it can
idevicecrashreport -e out/salami/logs/crashes
```

**CPU and latency capture**: put `sheng-diag=1 sheng-diag-export=300` on the boot line, keep the phone up at least 7 minutes after
the lock screen, then also pull the export region and unpack it with `read-sheng-log.py`'s `unpack_export`:

```sh
adb exec-out "dd if=/dev/block/sda15 bs=4096 skip=8314880 count=65536 2>/dev/null" > out/salami/logs/export.bin
```

It holds per-process CPU time (`kernel.ptime.bin`), CPU occupancy, main-thread samples and the GPU and swap rings.

## Known issues and next steps

| # | Goal | Where it stands |
| --- | --- | --- |
| 1 | Wi-Fi auto-join | Works on the phone (2026-12-28: joined by itself about 16 s into the first scan). iOS takes a network's age from `TIMESTAMP`, 8 bytes at 0x8d0 of the 2280-byte scan record; this driver filled 1164 bytes, so every age was the uptime and auto-join (10 s at most) dropped them all. `sheng-wifi-join=0` brings the old record back. Not tried yet: long sessions, reconnecting after the access point goes away |
| 2 | Audio | Speakers: the kernel drives the two TFA9873s (SalamiTfa9873.c, ported from UniXNU-asteroids, whose 3a has the same amps); `[audio]` and `[amps]` in the kernel log show each step, `sheng-audio=19` plays a 2.5 s tone at boot. iOS's own sound (phone log 2026-12-28): VirtualAudio saw the Speaker, Receiver and Actuator devices, but its start-up threw "Need valid DSPConfig for webcam recording", so it stayed in `AllowOnlyNull` and MediaExperience had no audio device. The device tree lacked `/product/audio` `acoustic-id`, which names the tuning set (`/Library/Audio/Tunings/AID8017`); UniXNU-fuxi describes the same failure. board.toml now sets it, with fuxi's seven VirtualAudio `text_fixups` (speaker protection, IsVirtualDevice). No speaker protection runs, so playback is kept 12 dB down (`sheng-audio-cap`). With both, the start-up ends normally and the speaker, receiver and microphone ports exist (2026-12-28); sound confirmed by ear the same day. The BTAudio shadow probably leaves Bluetooth headphones without sound |
| 3 | Keyboard before Wi-Fi | Every on-screen keyboard re-lays itself out every ~6 ms while dictation's network check answers no (syslog: `_AFDictationLanguageForKeyboardLanguageAndConfiguration`). The cause is a missing `Offline Dictation Status` preference (found by rootstockos/UniXNU): a boot job, `package/SalamiKeyboardFix.c`, sets it once (`sheng-keyboard-fix=0` skips it). The first version never ran: the system policy refuses to start a job from `/private/var`; it now runs from `/usr/libexec`. To confirm with Wi-Fi off |
| 4 | Corner radius | The profile's 62 points (16 Pro Max) leave the wallpaper showing in the corners during app launch zooms; `board.toml` sets 36 as a first estimate, to tune by eye |
| 5 | More RAM | 8 GiB works (2026-12-28). It used to stop before the first kernel message: the native 4 KiB bootstrap pool held 16 page tables and 8 GiB needs up to 20; `salami-bootstrap-tables.patch` makes it 36, enough for 16 GiB. 12 GiB needs the changed loader in `ios-12g.img` (`tools/loader`): host tests pass, not booted yet |
| 6 | Smoothness | About 17 frames a second under a finger in the diag capture, which included the keyboard loop. Compare GENI and GPIO using the same scroll, measuring touch-thread CPU time, report failures and frame timing. The GENI test requires I²C firmware and FIFO support on SE4 |
| 7 | Real-time clock | `sheng-rtc=1` (built in; `sheng-rtc=0` turns it off) sets the time before launchd from the PMK8550 seconds counter plus an offset in `/private/var/db/salami-rtc-offset`, and saves the offset within 30 s of the network or the user setting the clock (`SalamiClock.c`; the PMIC is only read). The first boot, and one after erasing Data, still start at the fixed date. The time was right after a restart on 2026-12-28; a cold boot is not tried yet |
| 8 | Vibration | The driver plays taps itself. iOS drives a motor only with `/product/haptics` in the device tree, which also makes backboardd wait for the haptic controller without a limit, so that comes after the sound devices work |
| 9 | Shutdown panic | The first unmount pass took away the SystemOS volume, which holds the shared cache launchd runs from; 6 ms later launchd's instruction fetch at 0x2384a91e4 failed (SIGBUS) and the kernel panicked (log 2026-12-28). `salami-shutdown-keep-os.patch` keeps that read-only volume mounted (`sheng-keep-os=0`: as before). Not tried on the phone yet |
| 10 | AppSync pins | Learn mode accepts whatever the OS image holds; pin the printed iPhone17,2 hashes |
| 11 | Files app | Crashes with SIGSEGV on open |
| 12 | Boot without a PC / dual boot | Shelved plan: the 11 has dedicated `recovery_a`/`recovery_b` partitions, so `ios.img` flashed there makes "reboot to recovery" start iOS while a normal boot stays Android. Costs: back up both recoveries first, `fastboot boot` the crDroid recovery image for deploys, re-flash after ROM updates (they rewrite recovery and switch slots) |
| 13 | Enterprise Wi-Fi | eduroam and other 802.1X (username and password) networks are listed but cannot join: the station takes open and WPA2-Personal only, and iOS gives up before it asks the driver |
| 14 | System icons | iconservicesagent ran with `CI_ENABLE_METAL_GPU=0`, and iOS has no OpenGL ES: "Metal disabled via CI_ENABLE_METAL_GPU envar", "No OpenGLES renderer available", then `_CUIGraphicVariantVectorGlyph: failed to produce foreground layer` (syslog 2026-12-28), and the cache kept the empty icons. `salami-icon-environment.patch` lets the boot choose: `sheng-icons=3` (default) without that variable, `2` software renderer, `1` as before. `package/IconCacheReset.c` clears the cache once per generation and renderer. AdrenoMetal's 16-byte IOSurface alignment fix (e0d8c3c) is not needed: the pinned metal2vulkan (963f0e6) already answers 16. Control Center and the lock screen draw their symbols in SpringBoard, which logs none of these errors, so they may have another cause |
| 15 | arm64 apps | Refractify, the first CoreFP probe and Apple's STExtractionService crashed in `lldb_image_notifier` with a signed pointer (crash reports 2026-12-02 and 2026-12-28). arm64 processes share the arm64e shared region through private pagers with key 0, which must leave pointers unsigned, and they run with the PAC keys off. `zzzz-sheng-ipados27-bringup.patch` had removed the key 0 checks, from the time when arm64e processes had key 0 too; `native-pac-keys.patch` gives those key 1 now, so `salami-arm64-apps.patch` puts the checks back (`sheng-arm64-apps=0`: as before). On the phone that got Refractify past dyld into its own code (2026-12-28). It then died with EXC_GUARD `SET_EXCEPTION_BEHAVIOR` in `task_swap_exception_ports`: AppSync's trust cache entry made it a platform task, with the Mach rules of Apple's own processes. `salami-user-apps.patch` takes that mark from the task of installed apps and keeps their code trusted; not tried yet. Refractify opens, logs in and plays, confirmed 2026-12-28 |
| 16 | Lock screen editor | Customize showed no options and "+" loaded forever (phone log 2026-12-28). Customize: our wallpaper freeze parked every frame after the first, the editor waited in `waitUntilScheduled` and iOS killed MercuryPosterExtension after 10 s; posters are now paced to 30 fps instead (`unixnu-patches/AdrenoMetal/0003`, `wallpaper-freeze=1`: as before). "+": `sheng-lite` disabled duetexpertd, which supplies the gallery; kept now (`sheng-gallery=0`: as before). Built, not tried on the phone; watch the posters' memory. Both confirmed on the phone 2026-12-28 |
| 17 | Slowdowns | SpringBoard stalled 0.2 to 0.7 s at a time, and 4 s at the first unlock (2.7 s of it before one lock screen snapshot was loaded). Tried against it: the reference board's CPU governor values and the full touch boost, and this development kernel's preemption and interrupt timing off (`salami-speed-and-bt-audio.patch`, `validation_disables=0`: on). Effect not measured yet. SpringBoard also retries the missing CommCenter once a second |
| 18 | Bluetooth audio | The stock BTAudioHALPlugin loops on `com.apple.BTAudioHALPluginAccessories` ("Operation already in progress", ~500 times a second), so our plug-in directory disables it. `sheng-bt-audio=1` (boot menu "iOS + Bluetooth audio") leaves the stock plug-in on, now that sound no longer needs the directory; not tried, may loop again |
| 19 | AirDrop | Needs Apple's peer to peer Wi-Fi (AWDL) or Wi-Fi Aware; Ath12kWifi has neither, and identityservicesd is off (`sheng-lite`) |
| 20 | Keys, light, motor, slider off | On one boot (2026-12-28) ButtonProbe's setup failed without a message, and the flashlight, vibration and slider, started after it, never came up. Cause unknown; setup is now retried for 5 s, logs `[buttons]` with the step, and the other three start regardless |
| 21 | Dashes and flicker in pictures | Short green and black dashes over animated cover art, flicker in apps (phone 2026-12-28). The GPU runtime maps every shared surface writable, the kernel leaves such an import alone after the map, and on iOS 27 `sys_dcache_flush` does nothing: what the CPU drew later could reach the GPU with lines still in the caches. The Metal frontend now cleans a surface whose seed changed before the commit that uses it (`AdrenoMetal/0004`, `surface-clean=0` turns it off). Host test passes; not tried on the phone Phone 2026-12-28: dashes and flicker gone. |
| 22 | Refused video frames | 234 textures over ordinary H.264 1080x1920 `420v` frames were refused in 20 s, each a missing frame. The reason is not known; refusals now go to the unified log ("NativeAdrenoMetal surface refused") No flicker seen any more on 2026-12-28; the log was not checked again. |
| 23 | Black screen under a music video | For copy-protected video CoreAnimation asks for protected screen buffers and dropped ours, which answered 0: the whole screen went black. The render server now answers the options, and textures that read a protected surface are refused, so the interface stays and the protected picture is left empty. Such a video will not show: nothing here protects its pixels. `protected-screen=0` turns it off. Host test passes; not tried on the phone **Not fixed**: phone 2026-12-28, the screen still goes completely black. The log of that moment: 1643 refused 1320 x 2946 `&BGA` render targets, "NativeAdrenoMetal surface refused: step 2", which is the base address or size check: most likely `IOSurfaceGetBaseAddress` is 0 for a protected surface (its row size reads 0 too), and the frontend imports by CPU address. Next: import such a surface without a CPU mapping, or have CoreAnimation not ask for protected buffers |
| 24 | Static in Refractify | Rough noise while a song plays there, not in Safari. Cause not proven. Suspected: sound written late while the CPU decodes animated cover art (80 to 112 ms a frame). The reader now stays 60 ms behind instead of 30 (`sheng-audio-lag`), and `[audio-ioa2] 10 s:` rows count holes, clipped frames and jumps Phone 2026-12-28: static gone, sound clean. |
| 25 | Power button leaves the screen black | iOS kept running and saw every press, but CoreBrightness's timed fades never advance here, so the wake fade 0 -> 1 never reached the backlight (log of 2026-12-28; older builds have the same stuck fade at startup, their buttons did not work). `BacklightMode.m` now asks for the factor without a fade (`backlight-fade=1` brings the fade back). Host tested, and in CoreBrightness's code a factor with no fade is applied at once, without the timer; **not in the installed image, not tried on the phone**. Until then the screen can stay black after the power button or auto-lock; why the fades stall is open |

## Credits

NativeIOA2Audio, QcomPmicHaptics and QcomPmicFlash (UniXNU contributors), the icon cache reset (UniXNU-asteroids, rootstockos contributors), all
BSD-2-Clause-Patent. The alert slider's register use is from OnePlus's kernel source (hardware facts only, no GPL code copied).
UniXNU and UniXNU-sheng (UniXNU contributors), UniXNU-aston (MoyuZJ912), the UniXNU device records (fuxi, OnePlus 13T, pong) for the ADSP, VirtualAudio and TFA leads, Mu-Silicium `salamiPkg` (Degdag, Robotix). The S3908
command order and report layout follow hangkiki/hackios-xnu-kernel `martini_synaptics.c` (OnePlus 9RT, APSL 2.0); the touch wiring
is from degdag/tcmkbd (hardware facts only, no GPL code copied). BSD-2-Clause-Patent, as the upstream repositories.
