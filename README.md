# UniXNU salami: iOS on the OnePlus 11

Device support for the **OnePlus 11 5G (CPH2451, board `salami`, project 22861)**, Qualcomm SM8550-AB, 16 GiB / 256 GiB, for
[UniXNU](https://github.com/UniXNU/UniXNU). It targets **iOS 27.0.1 (24A446)** with the iPhone17,2 identity.

It is a port of [UniXNU-aston](https://github.com/MoyuZJ912/UniXNU-aston) (OnePlus Ace 3, the same SM8550, which reaches SpringBoard
with touch), which is itself derived from [UniXNU-sheng](https://github.com/UniXNU/UniXNU-sheng) (Xiaomi Pad 6S Pro, the reference
board with the Adreno 740 Metal driver). Like aston, the package keeps the reference kit name `sheng`, the `sheng-*` boot arguments
and aston's own source names (`aston-*`, `Aston*.c`), because the shared scripts and drivers address them by those names.
aston's own README is kept as `README-aston.md`.

**Status: milestones 1, 2 and 3 reached (2026-12-04): iOS 27.0.1 runs on this CPH2451 with touch (S3908), the Adreno 740 GPU and Metal, the buttons and persistent Data; no Wi-Fi, audio, battery or brightness yet.** Experimental. iOS here runs with Apple's security model largely switched off; keep nothing
personal on the phone.

## What carries over from aston, and what doesn't

| Area | OnePlus 11 (salami) | Status here |
| --- | --- | --- |
| SoC, CPU topology, UFS, RAM | SM8550-AB, 16 GiB, UFS 4.0: same as the 16 GiB Ace 3 | Kept from aston |
| UEFI firmware | Mu-Silicium `salamiPkg` (display, UFS, side buttons, USB device mode work) | `firmware/mu-silicium-salami.patch` adds the UniXNU modules |
| Firmware DTB | Mu-Silicium `Resources/DTBs/salami.dtb`; splash 0xB8000000 + 0x2B00000, same as aston | `tools/make-firmware-dtb.sh` |
| Display | Firmware framebuffer 1080x2412 (the GOP; the panel is 1440x3216 behind a Pixelworks iris bridge) | CPU display path, scale 3 = 360x804 points |
| Panel | **This unit: Samsung AMB670YF07** (`qcom,mdss_dsi_panel_samsung_amb670yf07_fs_1440_3216_dsc_cmd`, collected 2026-12-03). Mu-Silicium captured AMB670YF08; another salami port lists AA536 | Backlight (DCS) off |
| Touch | Synaptics **S3908**, TouchComm **v1** (`A5` framing), **I2C 0x4B** on QUP1 SE4, gpio44/45 fn 1. Reset gpio24, ATTN gpio25, VDD gpio10, VCC ldob4: the same pins and rails as aston | **Off.** aston's S3910 is TouchComm v2 over SPI on the same engine: needs an I2C transport and a v1 protocol layer (milestone 2) |
| Keys | PMK8550 PON (power), PM8550 GPIO (volume), same PMICs as aston | On; up/down may be swapped (`sheng-buttons-swap=0`) |
| GPU | Adreno 740, same as sheng and aston; needs this phone's own ZAP image | Off until milestone 3 |
| Battery, ADSP, Wi-Fi, Bluetooth, audio, USB | aston's gauge, DSP offsets and Wi-Fi board data are aston's | Off |
| iOS partition | `unixnu`, carved from the end of `userdata` | **Your phone's LBAs go in `board.toml` [userdata]** |

## What you need on the Mac

```sh
xcode-select --install
brew install --cask android-platform-tools
brew install llvm dtc mtools cmake ninja unifdef python@3.12
```

Clone these side by side:

```sh
mkdir ~/salami && cd ~/salami
git clone https://github.com/UniXNU/UniXNU.git
git clone --recursive https://github.com/Project-Silicium/Mu-Silicium.git
git clone https://github.com/<you>/UniXNU-salami.git
```

## Steps

Steps marked **PHONE** touch the OnePlus 11. Every boot test uses `fastboot boot`, which loads the image into RAM only: nothing is
flashed, and a normal reboot returns to Android. Only step 5 writes to the phone.

### 1. Collect this phone's facts (PHONE, read only)

Boot Android, enable USB debugging, plug in, then:

```sh
cd ~/salami/UniXNU-salami
tools/salami-collect.sh
```

It reads the model, RAM, panel, touch chip, partition table and the Adreno ZAP image, and writes nothing to the phone. Root (Magisk)
adds the partition start/end and the live device tree. Paste its summary back into the chat.

### 2. Build the firmware and a menu-only boot image (Mac only)

```sh
cd ~/salami/Mu-Silicium && git apply ../UniXNU-salami/firmware/mu-silicium-salami.patch
cd ~/salami/UniXNU-salami && tools/make-firmware-dtb.sh ../Mu-Silicium
cd ~/salami/UniXNU
git apply ../UniXNU-salami/unixnu-patches/000*.patch   # adds the iOS 27 (iPhone17,2) profile; checked on UniXNU 1377404
./unixnu defconfig salami_ios27_defconfig -D ../UniXNU-salami
./unixnu build firmware --uefi ../Mu-Silicium
./unixnu bootimg --uefi ../Mu-Silicium --dtb ../UniXNU-salami/out/salami/firmware.dtb --ramdisk none -o ~/salami/menu.img
```

The patch was made against Mu-Silicium `147965d`. If `git apply` fails on a newer checkout, `git checkout 147965d` first.

### 3. First test: the UniXNU menu (PHONE, RAM only)

```sh
adb reboot bootloader
fastboot boot ~/salami/menu.img
```

**Milestone 0:** the UniXNU boot menu on the panel. It has no iOS entry yet, because there is no payload. Hold power to reboot back to
Android. If the screen stays black or shows a green bar, see UniXNU `docs/guide/debugging.md`.

### 4. Build the kernel and payload on GitHub (free macOS runner)

1. Push this repository to GitHub as `UniXNU-salami`.
2. Add the repository secret `UNIXNU_UNIQUE_CHIP_ID`, the platform seed (UniXNU `docs/concepts/payload.md`).
3. Run the **package** workflow with `init_data` checked. Download `kernel.macho`, `payload.img`, `payload.json` and the seed, then
   delete the run (the artifacts are tied to your seed).
4. Set `CONFIG_XNU_OWNER_DATA_VOLUME_UUID` in `configs/salami_ios27_defconfig` from the new seed, as the comment there explains.

### 5. Make the iOS partition and write the root image (PHONE, wipes Android data)

This is the one step that changes the phone. Follow UniXNU `docs/porting/dual-system-partition.md`: from a compatible recovery with
root adb, `scripts/dual_sys/partition.py` shrinks `userdata` and creates a 32 GiB `unixnu` partition at its end.

1. `python3 ../UniXNU/scripts/dual_sys/partition.py inspect`, then the create step with 32 GiB. Read the guide first.
2. Run `tools/salami-collect.sh` again with root. Copy the `unixnu` `first_lba` / `last_lba` into `board.toml` [userdata].
3. `./unixnu build userdata --ipsw <iPhone17,2_27.0.1_24A446_Restore.ipsw> --dry-run`, check the capacity, then build it. Write it
   with the command its report prints, **after checking that the command names `unixnu`, never `userdata`**. Set
   `[payload.adt] root_match_volume_uuid` as UniXNU `docs/guide/userdata.md` explains.

Do not use aston's `flash-unixnu-image.py` or `flash-aston-boot-a.py`: they carry the Ace 3's serial and partition numbers, and now
stop at their first line (`scripts/ASTON-ONLY.md`).

### 6. Boot iOS (PHONE, RAM only)

```sh
./unixnu bootimg --uefi ../Mu-Silicium --dtb ../UniXNU-salami/out/salami/firmware.dtb --ramdisk <payload.img> -o ~/salami/ios.img
fastboot boot ~/salami/ios.img
```

Pick the iOS entry. **Milestone 1:** the boot screen, the kernel log, then SpringBoard at 360x804 points, drawn by the CPU, without
touch. aston's first boot looked like this.

## What the first boot actually needed (2026-12-04)

The steps above are the scaffold's plan; the boot that reached the lock screen differed in these places:

- **UniXNU checkout.** Apply `unixnu-patches/000*.patch` to UniXNU before `defconfig` (they add the iOS 27 profile). The firmware builds on
  UniXNU main; the kernel builds on the CI pin `00f47f6`, where the ArmCpu and AdrenoMetal patches also apply (`tools/build-local.sh`
  makes that worktree as `../UniXNU-ci`, or `.github/workflows/package.yml` on GitHub).
- **Partition.** No TWRP decrypts salami's `/data` on Android 17, so `tools/salami-partition.py plan|apply` (UniXNU `gpt.py`, wipe variant)
  wrote the GPT from crDroid recovery (`adb root` works there), then *Format data*. `unixnu` is sda15, LBA 52943616..61332223.
- **Payload delivery.** The GKI ABL drops the boot image ramdisk, so the payload lives in `unixnu` as the SHNGROOT object `Payload`, and
  `SalamiPayloadDxe` (in `firmware/mu-silicium-salami.patch`) publishes it to the menu. Boot with `bootimg --ramdisk none`.
- **Root image.** The header-only root policies need their tables in the image: `scripts/make-vroot-tables.py` makes `OS.vroot` and
  `SystemOS.vroot`, then
  `./unixnu build userdata --object OS.vroot=... --object SystemOS.vroot=... --object Payload=<payload.img>` (16.56 GB).
  Write it from recovery with `tools/rec.sh` first, never with the `fastboot flash userdata` line the build prints.
  After a kernel rebuild only the manifest (MiB 0) and the tail from MiB 15495 change.
- **GPU.** This phone's ZAP is `/vendor/firmware/a740_zap.mbn` (12088 bytes, sha256 d099257a…): `adb pull` it to
  `.cache/firmware/aston-gpu/qcom/sm8550/aston/a740_zap.mbn` (pinned in `scripts/data/aston-gpu-inputs.json`). aston's seven GPU
  arguments and `gpu_addon = true` are in `board.toml`; the stock iOS wallpaper and the glass clock render with them.
- **Touch.** The S3908 runs on bit-banged I2C over gpio44/45 (`sheng-touch-chip=3908` in `package/TouchProbe.cpp`), with aston's power,
  ATTN interrupt and HID path. The command order and report layout come from hangkiki/hackios-xnu-kernel `martini_synaptics.c`
  (OnePlus 9RT, the same S3908, APSL 2.0); the implementation is independent. `log-input=1` adds the `TCH S3908` row to the log.
- **Local build.** `tools/build-local.sh` clears the extended attributes that macOS puts on files under `~/Documents`, which `codesign`
  otherwise refuses ("resource fork, Finder information, or similar detritus").
- **First boot.** Pick *Install and boot* > *Erase Data, skip Hello, boot*: the Data store window is blank on a new install, and
  RamBlock refuses a 14 GiB Data volume until the store is made.

## Milestones after the first boot

| # | Goal | Work |
| --- | --- | --- |
| 1 | SpringBoard, no touch | This scaffold + your partition numbers |
| 2 | Touch (done, bit-banged I2C) | GENI I2C on QUP1 SE4 (aston's `AstonGaugeBus.c` drives the same engine type on QUP2 SE0) + a TouchComm v1 layer for the S3908 (`A5 code len payload`; IDENTIFY 0x10, GET_APPLICATION_INFO 0x20, ENABLE_REPORT 0x05, reports 0x11) |
| 3 | GPU and Metal | This phone's `a740_zap.mbn` (step 1) as the `ASTON_A740_ZAP_B64` secret, then aston's GPU arguments back in `board.toml` |
| 4 | Brightness | DCS for this unit's panel (AMB670YF08 or AA536) |
| 5 | Battery, Wi-Fi | Measure this board's fuel gauge and WCN7850 wiring |

## Credits

UniXNU and UniXNU-sheng (UniXNU contributors), UniXNU-aston (MoyuZJ912), Mu-Silicium `salamiPkg` (Degdag, Robotix), and the salami
touch wiring from degdag/tcmkbd (hardware facts only; its GPL code is not copied here). BSD-2-Clause-Patent, as the upstream
repositories.
