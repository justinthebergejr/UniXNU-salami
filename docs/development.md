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
  *iOS* has everything on; *iOS (8GB)* and *iOS (12GB)* are the same with less memory; *old speed* turns off the three speed changes of 2026-12-30 (`sheng-membw=0 sheng-prime-core=0 block-pool=0`), to compare with *iOS (12GB)*; *NativeMetal graphics* is `sheng-gpu-native=1` (below); *old touch* is `sheng-touch-smooth=0`; *hardware touch bus* is `sheng-touch-geni=1` (QUP1 SE4 FIFO I²C with GPIO fallback); *no picture scaling* drops `fb-logical-w` and `fb-logical-h`; *record performance* is the capture under [Logs](#logs); *no Bluetooth audio* is
  `sheng-bt-audio=0`; *no app vibration* is `sheng-ios-haptics=0 sheng-product-id=0`; *all Apple services* drops `sheng-lite=1`, so no background service is turned off; *no iPhone sound* is `sheng-audio-hal=0`; *without the new
  features* turns the sound, vibration, slider, flashlight, shutdown fix, icon fix, picture fixes, Bluetooth audio and extra memory off; *old video and sound path* turns
  off the picture fixes and Core Audio's 19.2 MHz clock. Without an entry, for the boot line:
  `sheng-icon-reset=1` (clear the icon cache once), `sheng-icons=2` (icons drawn in software), `fb-logical-h=2946` (the old screen size), `sheng-salami-pmic=1` (PMIC probe), `sheng-audio-tfa=0`, `sheng-store=1`.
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
  `sheng-ios-taps` short vibrations as motor taps, `sheng-touch-smooth` touch read on its interrupt without outdated movement (`package/TouchPacing.h`), `sheng-product-id` the iPhone's product ID (VirtualAudio needs it), `sheng-membw` main memory speed from the CPU load (`package/MemoryVote.h`), `sheng-prime-core` the scheduler prefers the X3 core (`patches/xnu-12377/salami-prefer-core.patch`), `block-pool` the driver's reuse of freed memory (`block-pool=0`), `text-fixup0` Core Audio's clock and `text-fixup1` Swift's waits (`text-fixup0=off`, `text-fixup1=off`), `surface-use-command` video frames let go per command, `sheng-render-va` the extended address space for backboardd, `sheng-slider` alert slider (`sheng-slider=2` is OnePlus's order), `sheng-rtc=1` clock.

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

**Speed, in every start**: the kernel log has two rows that count since the start, so the difference between two of them gives any stretch of time.
`[cpu pace]` says how many 60 Hz refreshes each frame stayed (1 is on time), for all frames and for those under a finger, and how long the copies to the
screen took. `[cpu touch]` has the touch reports, the outdated ones dropped, read times, bus speed and spacing. The iOS log has a
`NativeAdrenoMetal pace` line every ten seconds. All of them time a frame when it goes to the display; none can see the panel itself.
*Smoothness > Run all* in Salami Test scrolls nine test pages by itself and times one under a finger; its report has the times to match.

**Speed rows**: `[memory vote]` shows the memory step now, votes sent and failed, the units the phone's own database gives, and the 16 ms windows at each step;
its last field is 1 when CPU 7 is preferred. `[dpu]` rows (`sheng-dpu=2`, in *record performance*) are the display hardware's registers, read once, a minute after start.

**CPU and latency capture**: pick *record performance* in the boot menu (`sheng-diag=1 sheng-diag-export=300`), keep the phone up at least 7 minutes after
the lock screen, then also pull the export region and unpack it with `read-sheng-log.py`'s `unpack_export`:

```sh
adb exec-out "dd if=/dev/block/sda15 bs=4096 skip=8314880 count=65536 2>/dev/null" > out/salami/logs/export.bin
```

`python3 scripts/sheng-latency-report.py --check DIR` says whether the capture is complete; `--frames-only DIR` gives the frame and touch times.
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

## NativeMetal (experiment)

UniXNU replaced AdrenoMetal with [NativeMetal](https://github.com/UniXNU/NativeMetal), which has no Vulkan layer. It can sit beside AdrenoMetal in one image and only loads
from its own boot menu entry (`sheng-gpu-native=1`). State on 2026-12-30: 2ff51c4 builds for iOS 27 with the Mesa revision we pin; on the phone it starts to the Home Screen and runs the
test app's *Run all*. Video, icons and third-party apps are not checked.

- It speaks the ABI of our pinned Adreno740 driver (version 2) and falls back to plain submission when the newer methods 19 to 21 are missing (read in its source).
- First start on the phone (2026-12-30): it loads and iOS runs, but the screen stays black (no Apple logo). The first frame never completes (`IOMobileFramebufferSwapWait
  took 5.00 seconds`), then `current 1, swapped 0` about 60 times a second. Cause: NativeMetal ignores `fb-bgra=1`, so
  QuartzCore picks a half-float screen, which the kernel's scaled copy refused. `drivers/patches/NativeMetal/0001` takes over AdrenoMetal's screen format code, and
  `GopFramebuffer/0003` scales half-float frames too. With both, the second start draws: no failed screen update,
  no crash report in the first minutes. The refused format itself was never logged, and which of the two fixes did it was not separated. The entry now has `log-display=1`, so a refused frame's format is in the kernel log.
- Seen in its log: `MTLBinaryArchive is unsupported` (once in each of four processes) and cubic filtering replaced by nearest pixel in iconservicesagent, so icons may look rougher.
- `Failed to create an IOGPUDevice... 0xE00002C7` in backboardd is expected: the kernel serves only the plugin's own connection type.
- Scaling: NativeMetal has none of its own, so at first the kernel shrank 1320x2868 to the 1080x2412 framebuffer on the CPU (nearest pixel). `drivers/patches/NativeMetal/0002` does
  it on the GPU, smoothly (bilinear), with AdrenoMetal's shader: a thread in backboardd takes each finished frame from the kernel and draws it into the framebuffer. If the
  shader or the framebuffer mapping fails, it never starts and the CPU path stays; a failed or half-float frame goes back to the CPU. Host test:
  `scripts/check-gpu-scale-host.py`, every pixel. On the phone (2026-12-30, one *Run all*): 5,400 frames, none failed, 2.0 ms a frame on average, 38 ms for the slowest. `native-gpu-scale=0` turns it off;
  that comparison was not run (it already felt better than the CPU version). The iOS log says `GPU scaling: serving 1080x2412`, then frame counts and times every 600 frames.
- Other SM8550 ports with NativeMetal (read in their sources, not measured here): Xiaomi 13 (fuxi), Xiaomi 13 Pro (nuwa) and Xiaomi Pad 6S Pro (sheng) copy no frame. The display
  hardware reads the 8-bit frame where NativeMetal drew it (`dpu-scanout=2 dpu-ubwc=2 dpu-vblank=1`), scales it if needed (QSEED4) and times 120 Hz. They too avoid half-float
  screens, which that path cannot read. It needs the newer GopFramebuffer with a panel backend (QcomDsiDcsDisplay) and this phone's own display registers; the
  Xiaomi panel values must not be copied. That is the step after GPU scaling.
- Freeze (2026-12-30): *Add New* on the lock screen (the wallpaper gallery) stopped the whole phone twice on *NativeMetal graphics*, each time within about 2 seconds of the
  KaleidoscopePoster, WeatherPoster and RhizomePoster processes starting. With AdrenoMetal on the same image it opened (one try). The kernel log has no panic, GPU hang, GPU fault or failed
  preemption; the cause is not known. Limiting each poster process to 30 frames a second (`drivers/patches/NativeMetal/0003`, `wallpaper-pace=0`: off) did not help.
  Now the poster extensions load AdrenoMetal and everything else NativeMetal (`unixnu-patches/Adreno740/0001`; `native-posters=1` gives them NativeMetal too). On the phone the gallery then opened
  and stayed open (one try), but its previews loaded slowly or not at all; not looked into.
- It refuses two private formats: 503 (640x640 surfaces in backboardd) and 543 (1078x1438 in videocodecd). What they show on screen is not checked.
- Of the fixes in `unixnu-patches/AdrenoMetal/`, the screen format (parts of 0001, 0004, 0005), scaling (0002) and wallpaper limit (0003) are in it. Icons, wallpapers, video, landscape apps and flicker have to be checked again.

Build: apply `drivers/patches/NativeMetal/*.patch` to the NativeMetal checkout, then UniXNU's `scripts/build-native-metal-plugin.py --target ios27 --no-seed-cache` with `--mesa-src` and `--mesa-arm64e` from a finished build tree. Copy the bundle to
`~/salami-build/nativemetal/` (or set `SALAMI_NATIVE_METAL`), and the next build packs it. Without it the image has only AdrenoMetal.
