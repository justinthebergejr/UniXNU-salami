# Development notes

For people changing or debugging the port. To only install it, use the [install guide](install.md).

Device support for the OnePlus 11 5G (CPH2451, board `salami`, project 22861), Qualcomm SM8550-AB, for
[UniXNU](https://github.com/UniXNU/UniXNU). It runs iOS 27.0.1 (24A446) with the iPhone17,2 identity.

It is derived from [UniXNU-aston](https://github.com/MoyuZJ912/UniXNU-aston) (OnePlus Ace 3, the same SM8550), itself from
[UniXNU-sheng](https://github.com/UniXNU/UniXNU-sheng) (Xiaomi Pad 6S Pro, the reference board). Like aston, the package keeps the kit name `sheng`,
the `sheng-*` boot arguments and aston's source names (`aston-*`, `Aston*.c`), because the shared scripts and drivers address them by those names. aston's
own README is kept as [README-aston.md](../README-aston.md).

## How it starts

`fastboot boot` loads the boot image into memory: Mu-Silicium's UEFI firmware (`salamiPkg`) with UniXNU's loader. The GKI boot loader drops the boot
image's ramdisk, so `SalamiPayloadDxe` reads the kernel and boot menu from the `unixnu` partition instead. That partition also holds the OS and SystemOS
images, checked against Apple's signed policies, and iOS's 14 GiB Data volume.

iOS draws 1320x2868 (440x956 points, the 16 Pro Max's screen) and the GPU scales it to the 1080x2412 scanout.

## Boot switches and packages

- **Built-in boot arguments.** The boot line has a 1000-byte limit and is full. Board-wide switches live in
  `PE_builtin_boot_args` (`package/BootWatchdogPolicy.c`): `appsync=1 sheng-backlight=2 sheng-gpu-dcvs-min=4
  sheng-gpu-dcvs-boost-ms=1000 sheng-aks-sls=3 ...`. An argument on the boot line wins, so `name=0` there turns one off.
- **Boot menu switches.** `tools/deploy.sh` runs `tools/salami-menu.py`, which adds diagnostic entries for the same image.
  *iOS* has everything on; *iOS (8GB)* and *iOS (12GB)* are the same with less memory; *old screen size* is `fb-logical-h=2946`; *no Bluetooth audio* is
  `sheng-bt-audio=0`; *no app vibration* is `sheng-ios-haptics=0 sheng-product-id=0`; *all Apple services* drops `sheng-lite=1`, so no background service is turned off; *no iPhone sound* is `sheng-audio-hal=0`; *without the new
  features* turns the sound, vibration, slider, flashlight, shutdown fix, icon fix, picture fixes, Bluetooth audio and extra memory off; *old video and sound path* turns
  off the picture fixes and Core Audio's 19.2 MHz clock. Without an entry, for the boot line:
  `sheng-icon-reset=1` (clear the icon cache once), `sheng-icons=2` (icons drawn in software), `sheng-touch-geni=1` (QUP1 SE4 FIFO I²C with GPIO fallback), `sheng-salami-pmic=1` (PMIC probe), `sheng-audio-tfa=0`, `sheng-store=1`.
- **AppSync** (UniXNU `scripts/appsync`) is on for its `BacklightMode.m`: with `vmm-present`, CoreBrightness otherwise selects
  VMBLControl and drops every brightness request. It is pinned to the iPadOS binaries; `UNIXNU_APPSYNC_LEARN=1`
  (`unixnu-patches/0005`, set by `tools/build-local.sh`) takes the iPhone17,2 ones of the same build and prints their hashes.
  It also lets unsigned user apps install.
- **Wi-Fi firmware** comes from linux-firmware (`firmware/wcn7850/manifest.json`; the blobs are fetched, not committed: [install guide](install.md#5-prepare-the-ios-files)).
  Bluetooth's comes from the reference board's pins (`firmware/bluetooth/manifest.json`, fetched by the build).
- **Changes to UniXNU** are patches applied to the `../UniXNU-ci` worktree: `unixnu-patches/000*.patch` (iOS 27 profile, AppSync
  pins), `unixnu-patches/GopFramebuffer/` (logical display size), `unixnu-patches/AdrenoMetal/0002` (the GPU scaling kernel).
  Changes to the driver checkouts are in `drivers/patches/` (QcomDwc3: take over the firmware's SMMU stream match), applied by
  `scripts/fetch-aston-drivers.sh`. A worktree prepared before a patch was added needs it applied by hand (or a fresh `--setup`).

- **Hardware switches** (built in; `name=0` on the boot line turns one off): `sheng-adsp=2` battery and charging, `sheng-backlight=2` brightness,
  `sheng-audio-hal=3` iOS sound, `sheng-flash` flashlight (holding both volume buttons for 0.6 s also lights it), `sheng-haptics` vibration, `sheng-ios-haptics` the motor declared to apps,
  `sheng-ios-taps` short vibrations as motor taps, `sheng-product-id` the iPhone's product ID (VirtualAudio needs it), `text-fixup0` Core Audio's clock (`text-fixup0=off`), `surface-use-command` video frames let go per command, `sheng-render-va` the extended address space for backboardd, `sheng-slider` alert slider (`sheng-slider=2` is OnePlus's order), `sheng-rtc=1` clock.

## Hardware

| Part | OnePlus 11 (test phone) |
| --- | --- |
| SoC, RAM, storage | SM8550-AB, 16 GiB, UFS 4.0 |
| Panel | Samsung AMB670YF07, 1440x3216, the firmware framebuffer is 1080x2412. OnePlus's 22811 files describe a Pixelworks Iris bridge; the CPH2451 (project 22861) has none, according to this phone's SteamOS port. The kernel only uses the framebuffer |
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

## Logs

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
idevicesyslog >> out/salami/logs/syslog.txt      # start it before the phone boots; it connects when it can
idevicecrashreport -e out/salami/logs/crashes
```

**CPU and latency capture**: put `sheng-diag=1 sheng-diag-export=300` on the boot line, keep the phone up at least 7 minutes after
the lock screen, then also pull the export region and unpack it with `read-sheng-log.py`'s `unpack_export`:

```sh
adb exec-out "dd if=/dev/block/sda15 bs=4096 skip=8314880 count=65536 2>/dev/null" > out/salami/logs/export.bin
```

It holds per-process CPU time (`kernel.ptime.bin`), CPU occupancy, main-thread samples and the GPU and swap rings.

**App probe.** The [CoreFP Darwin probe](../tools/corefp-darwin/README.md) builds an iOS test app from a local Apple Music ARM64 split APK.
It checks Mach-O loading and the Android library's JNI entry point in the app process.

## What a deploy writes

`tools/build-local.sh` compares the UniXNU worktree with `unixnu-patches/` before each build and stops when a patch is missing or an edit has no patch
(`--verify-patches` only checks; `SALAMI_PATCH_CHECK=0` builds anyway). `tools/deploy.sh` prints the length of every menu entry's boot line; 1000 bytes is the limit.

`testapp/build.sh --install` puts *Salami Test* on the phone: automatic checks plus a page for the microphone, sound, Bluetooth, vibration, sensors, video,
smoothness and files. It signs with a wildcard profile already on the Mac. Its results are in `Documents/report.txt`:
`afcclient --documents org.unixnu.salami.test get /Documents/report.txt report.txt`.

`tools/deploy.sh` builds the kernel and payload (`tools/build-local.sh`), packs the root image (OS, SystemOS, both `.vroot` tables and the payload), waits
for recovery, writes the changed parts of `unixnu`, verifies them by hash and boots. The changed parts are the manifest and everything from the first data
object on, at the offset `userdata-root.json` gives. The OS and SystemOS windows are only written by `--full`, and a normal run stops if they differ from the
last full write (`~/salami-backup/seed/written-windows.txt`).

No TWRP decrypts this phone's `/data` on Android 17, so `tools/salami-partition.py` writes the GPT from the ROM's recovery and Android's data is formatted
afterwards. It writes the backup GPT, then the primary, and reads both back. It reuses UniXNU's `scripts/dual_sys/gpt.py` for validation and the split.

## Sources and licenses

- NativeIOA2Audio, QcomPmicHaptics and QcomPmicFlash (UniXNU contributors) and the icon cache reset (UniXNU-asteroids, rootstockos contributors):
  BSD-2-Clause-Patent.
- UniXNU and UniXNU-sheng (UniXNU contributors), UniXNU-aston (MoyuZJ912): BSD-2-Clause-Patent. The UniXNU device records (fuxi, OnePlus 13T, pong) gave
  the ADSP, VirtualAudio and TFA leads.
- Mu-Silicium `salamiPkg`: Degdag, Robotix.
- The S3908 command order and report layout follow hangkiki/hackios-xnu-kernel `martini_synaptics.c` (OnePlus 9RT, APSL 2.0).
- The touch wiring is from degdag/tcmkbd, and the alert slider's register use from OnePlus's kernel source: hardware facts only, no GPL code copied.
- The AppSync add-ons in `unixnu-patches/` (`Flashlight.m`, `Haptics.m`, `BacklightMode.m`) are GPL-3.0-or-later, like UniXNU's AppSync.
