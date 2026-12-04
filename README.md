# UniXNU salami: iOS on the OnePlus 11

Device support for the **OnePlus 11 5G (CPH2451, board `salami`, project 22861)**, Qualcomm SM8550-AB, 16 GiB / 256 GiB, for
[UniXNU](https://github.com/UniXNU/UniXNU). It runs **iOS 27.0.1 (24A446)** with the iPhone17,2 identity.

It is a port of [UniXNU-aston](https://github.com/MoyuZJ912/UniXNU-aston) (OnePlus Ace 3, the same SM8550), itself derived from
[UniXNU-sheng](https://github.com/UniXNU/UniXNU-sheng) (Xiaomi Pad 6S Pro, the reference board). Like aston, the package keeps the
kit name `sheng`, the `sheng-*` boot arguments and aston's source names (`aston-*`, `Aston*.c`), because the shared scripts and
drivers address them by those names. aston's own README is kept as `README-aston.md`.

**Experimental.** iOS here runs with Apple's security model largely switched off. Use a spare phone and keep nothing personal on it.

## Status (2026-12-04)

iOS boots to the home screen and is usable by touch. Apps open, Settings works, Data persists across boots, shutdown works.

| Area | State | Notes |
| --- | --- | --- |
| Boot (firmware, menu, kernel) | Works | Mu-Silicium `salamiPkg` + UniXNU, `fastboot boot` (RAM only) |
| Root filesystem | Works | OS and SystemOS windows on `unixnu`, verified block by block against the signed policies |
| Data volume | Works | 14 GiB, persistent in the `unixnu` store window |
| GPU and Metal | Works | Adreno 740 with this phone's own ZAP shader; stock wallpaper, glass UI |
| Touch | Works | Synaptics S3908 on bit-banged I2C, multi-touch, full panel range |
| Buttons | Works | Power, volume up/down (not swapped) |
| Shutdown | Works | Restart lands in Android (the iOS image is only in RAM) |
| Display geometry | Partial | 1080x2412 firmware framebuffer at 3x = 360x804 points; no status bar clock, small widgets (see below) |
| Brightness | No | Panel stays at the boot loader's level |
| Wi-Fi, Bluetooth, audio, battery, USB | No | Off in this build |
| Real-time clock | No | Date and time start at a fixed value |

## Hardware

| Part | OnePlus 11 (this unit) |
| --- | --- |
| SoC, RAM, storage | SM8550-AB, 16 GiB, UFS 4.0 |
| Panel | Samsung AMB670YF07, 1440x3216, behind a Pixelworks iris bridge (the firmware framebuffer is 1080x2412) |
| Touch | Synaptics S3908, TouchComm v1, I2C 0x4B on gpio44 SDA / gpio45 SCL; reset gpio24, ATTN gpio25, AVDD gpio10, VCC ldob4 |
| GPU | Adreno 740; ZAP `/vendor/firmware/a740_zap.mbn`, 12088 bytes, sha256 `d099257a…` |
| Keys | PMK8550 PON (power), PM8550 GPIO (volume) |
| iOS partition | `unixnu` = sda15, LBA 52943616..61332223 (32 GiB, 4 KiB blocks); `userdata` = sda14, 185.8 GiB |

## What you need

On the Mac: Xcode (27.x works; CI pins 26.6), Android platform tools, and:

```sh
brew install --cask android-platform-tools
brew install llvm lld dtc mtools cmake ninja unifdef python@3.12 gh blacktop/tap/ipsw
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

Pick a platform seed once (`openssl rand -hex 8`) and keep it: every build of this installation uses the same one. It goes in
`UNIXNU_UNIQUE_CHIP_ID` (and the GitHub secret of the same name if you use CI).

### 5. Build, write, boot

```sh
tools/deploy.sh
```

It builds the kernel and payload (`tools/build-local.sh`), packs the root image (OS, SystemOS, both `.vroot` tables and the
payload), waits for the phone in recovery with ADB on, writes the changed parts of `unixnu`, verifies them by hash and
`fastboot boot`s `ios.img`. It stops at the first failure.

The first build creates the installation seed. On the **first boot**, pick *Install and boot* > *Erase Data, skip Hello, boot*:
the Data store is blank on a new install and RamBlock refuses a 14 GiB Data volume until it exists. Later boots use the normal
iOS entry.

`tools/deploy.sh --no-build` writes and boots the current payload again. The first full root image (16.56 GB) has to be written
whole once:

```sh
tools/rec.sh && cat ../UniXNU/out/salami/ios-27.0.1-24A446/salami_ios27/userdata/userdata-root.img | \
  adb exec-in 'test "$(readlink -f /dev/block/by-name/unixnu)" = /dev/block/sda15 && dd of=/dev/block/sda15 bs=1048576 && sync'
```

Never run the `fastboot flash userdata …` line that `unixnu build userdata` prints: on this phone `userdata` is Android.

## Build notes

- **Two UniXNU checkouts.** The firmware builds on UniXNU main. The kernel builds on the CI pin `00f47f6`, where the ArmCpu and
  AdrenoMetal patches in `unixnu-patches/` apply; `tools/build-local.sh` makes that worktree as `../UniXNU-ci`.
- **Build output outside `~/Documents`.** With iCloud "Desktop & Documents", files there get extended attributes while they are
  written and `codesign` refuses the Metal plugin ("resource fork, Finder information, or similar detritus"). The build writes to
  `~/salami-build/out` (`SALAMI_OUT` to change it) and links the IPSW extraction and the source feeds.
- **The first build** of a fresh tree fails one XNU link on purpose (the bootstrap pass without the board drivers) and continues.
- **CI** (`.github/workflows/package.yml`) builds the same kernel and payload on a macOS runner; download its `salami-ios27` and
  `installation-seed` artifacts.

## Diagnostics

The kernel keeps a log in the last 8192 blocks of `unixnu`. From recovery:

```sh
tools/rec.sh && adb exec-out "dd if=/dev/block/sda15 bs=4096 skip=8380416 count=8192 2>/dev/null" > out/salami/logs/log.bin
python3 scripts/read-sheng-log.py --decode out/salami/logs/log.bin --out out/salami/logs
```

`log-sys=1 log-power=1 log-input=1` in `board.toml` add the system, power and touch rows (`TCH S3908`, `[touch]`, `[hid]`).
Failures in storage bring-up name their window, stage and verifier status in the panic text itself.

## Known issues and next steps

| # | Goal | Work |
| --- | --- | --- |
| 1 | Display geometry | The 2868 class (440x956 points) does not fit 360x804. `board.toml` tries subtype 2436 (375x812, notch); better, but the status bar clock is still missing and widgets look small. The real fix is the panel's native 1440x3216 (480x1072 points) through its own display path. |
| 2 | Brightness | DCS for the AMB670YF07 |
| 3 | Wi-Fi | WCN7850 wiring and board data; restore `wifi_tool` in `board.toml` |
| 4 | Battery, audio | This board's fuel gauge and ADSP |
| 5 | Real-time clock | PMIC RTC |
| 6 | Boot without a PC | Flash `ios.img` to a boot slot instead of `fastboot boot` |

## Credits

UniXNU and UniXNU-sheng (UniXNU contributors), UniXNU-aston (MoyuZJ912), Mu-Silicium `salamiPkg` (Degdag, Robotix). The S3908
command order and report layout follow hangkiki/hackios-xnu-kernel `martini_synaptics.c` (OnePlus 9RT, APSL 2.0); the touch wiring
is from degdag/tcmkbd (hardware facts only, no GPL code copied). BSD-2-Clause-Patent, as the upstream repositories.
