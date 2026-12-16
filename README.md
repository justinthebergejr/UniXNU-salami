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
| RAM | 6 GiB | `owned_memory_size = 0x180000000`. 8 GiB passed DarwinBoot but the kernel stalled right after the hand-off |
| GPU and Metal | Works | Adreno 740 with this phone's own ZAP shader; GPU floor 401 MHz, 1 s touch boost |
| Display geometry | Works | iOS draws 1320x2946 (440x982 points, the 16 Pro Max width) and the GPU scales it to the 1080x2412 scanout |
| Touch | Works | Synaptics S3908 on bit-banged I2C (1 us half period, falls back to 3 us on any error), multi-touch |
| Buttons | Works | Power, volume up/down |
| Battery, charging | Works | ADSP battery manager over PMIC GLINK (`sheng-adsp=2`); charging shows after a short delay |
| USB | Works | DWC3 at USB 2.0 (the 11 has no SuperSpeed retimer); the Mac asks to trust the phone; `idevicesyslog` works |
| Wi-Fi | Partial | WCN7850 (ath12k): scans, joins from Settings, browses. Does not rejoin known networks on its own yet |
| Bluetooth | Works | WCN7850 on UART14: AirPods pair (AAC-ELD stream set up), mouse works (through AssistiveTouch, as on any iPhone) |
| Brightness | Works | DCS 0x51 to the AMB670YF07 over DSI0 (`sheng-backlight=2`) + AppSync's backboardd tweak (below) |
| Keyboard | Partial | Types normally once Wi-Fi is up; before that it re-lays itself out every few ms (dictation's network check) |
| Audio | Testing | Kernel speaker path: the TFA9873 amps and a test tone at boot (`sheng-audio=19`). iOS has no route yet: VirtualAudio never finishes starting (`AllowOnlyNull`) and the audio overlay is off (below) |
| Shutdown | Partial | Panics at the very end (`initproc exited ... subcode 0xa`); hold power |
| Real-time clock, haptics, camera, cellular | No | |

## What runs where

- **Built-in boot arguments.** The boot line has a 1000-byte limit and is full. Board-wide switches live in
  `PE_builtin_boot_args` (`package/BootWatchdogPolicy.c`): `appsync=1 sheng-backlight=2 sheng-gpu-dcvs-min=4
  sheng-gpu-dcvs-boost-ms=1000 sheng-aks-sls=3 ...`. An argument on the boot line wins, so `name=0` there turns one off.
- **Boot menu switches.** `tools/deploy.sh` runs `tools/salami-menu.py`, which adds diagnostic entries for the same image.
  *GENI touch test* sets `sheng-touch-geni=1` to try QUP1 SE4 FIFO I²C with GPIO fallback. *RTC and haptics probe* sets
  `sheng-salami-pmic=1` to log the PMK8550 hardware counter and PM8550B peripheral IDs through the SPMI observer.
  *App Store service test* sets `sheng-store=1` to start the stock `fairplayd.H2` and `adid` jobs.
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
| 1 | Wi-Fi auto-join | Background scans used to cover every channel, including passive DFS and 6 GHz, ran past the module's 12 s deadline and handed wifid the previous list, so it never saw live results. `sheng-wifi-scan=1` (built in; boot menu *old Wi-Fi scan* turns it off) labels 6 GHz (flag 0x2000) and DFS channels, lists them, scans only the channels wifid asks for (up to 64; its full scans ask for 84 and still cover everything) and hands out what was heard so far at the deadline (`drivers/patches/Ath12kWifi/0001`). Scans now return fresh results; auto-join itself is not verified yet |
| 2 | Audio | Speakers: the kernel drives the two TFA9873s (SalamiTfa9873.c, ported from UniXNU-asteroids, whose 3a has the same amps) and plays a 2.5 s tone at boot through the DSP (`sheng-audio=19`; menu "no speaker amps", "no audio"); `[audio]` and `[amps]` in the kernel log show each step. iOS's own sounds need the audio server plug-in, which is off: with the audio overlay on, BTAudioHALPlugin restarted its XPC listeners ~500 times a second until audiomxd was killed, which hid the keyboard (`board.toml` `audio_tool`), and VirtualAudio stays in `AllowOnlyNull` ("PlugIn is not initialized yet") |
| 3 | Keyboard before Wi-Fi | Every on-screen keyboard re-lays itself out every ~6 ms while dictation's network check answers no (syslog: `_AFDictationLanguageForKeyboardLanguageAndConfiguration` thousands of times a minute). Fixed by #1 in practice; otherwise turn dictation off underneath |
| 4 | Corner radius | The profile's 62 points (16 Pro Max) leave the wallpaper showing in the corners during app launch zooms; `board.toml` sets 36 as a first estimate, to tune by eye |
| 5 | More RAM | 6 GiB now. Next: find where 8 GiB breaks (7, 7.5 ...), then port the macOS path that adopts free memory outside the window (12 GiB or more) |
| 6 | Smoothness | About 17 frames a second under a finger in the diag capture, which included the keyboard loop. Compare GENI and GPIO using the same scroll, measuring touch-thread CPU time, report failures and frame timing. The GENI test requires I²C firmware and FIFO support on SE4 |
| 7 | Real-time clock | Each boot starts at a fixed date until the network sets it. Compare the read-only PMK8550 counter with stock Android across a cold boot to establish the epoch before using it as XNU wall time |
| 8 | Haptics / vibration | Compare the probe's PM8550B peripheral IDs with stock and confirm the active unit's voltage, LRA period and calibration before adding playback |
| 9 | Shutdown panic | Since Wi-Fi/Bluetooth: `initproc exited -- exit reason namespace 2 subcode 0xa` (launchd SIGBUS). Suspect: the merged launchd job cache (`wifi_launchd_cache`) lives in the addon, which is gone by then |
| 10 | AppSync pins | Learn mode accepts whatever the OS image holds; pin the printed iPhone17,2 hashes |
| 11 | Files app | Crashes with SIGSEGV on open |
| 12 | Boot without a PC / dual boot | Shelved plan: the 11 has dedicated `recovery_a`/`recovery_b` partitions, so `ios.img` flashed there makes "reboot to recovery" start iOS while a normal boot stays Android. Costs: back up both recoveries first, `fastboot boot` the crDroid recovery image for deploys, re-flash after ROM updates (they rewrite recovery and switch slots) |
| 13 | Enterprise Wi-Fi | eduroam and other 802.1X (username and password) networks are listed but cannot join: the station takes open and WPA2-Personal only, and iOS gives up before it asks the driver |

## Credits

UniXNU and UniXNU-sheng (UniXNU contributors), UniXNU-aston (MoyuZJ912), the UniXNU device records (fuxi, OnePlus 13T, pong) for the ADSP, VirtualAudio and TFA leads, Mu-Silicium `salamiPkg` (Degdag, Robotix). The S3908
command order and report layout follow hangkiki/hackios-xnu-kernel `martini_synaptics.c` (OnePlus 9RT, APSL 2.0); the touch wiring
is from degdag/tcmkbd (hardware facts only, no GPL code copied). BSD-2-Clause-Patent, as the upstream repositories.
