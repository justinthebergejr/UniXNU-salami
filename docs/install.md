# Install guide

This puts iOS 27.0.1 on a OnePlus 11 5G (CPH2451, 16 GB) next to Android. Read it once before you start.

> [!CAUTION]
> Step 4 erases everything stored in Android. Back up the phone first. The partition numbers and firmware here belong to the CPH2451: don't
> use them on another model.

Run the commands on the Mac. "Recovery" is the ROM's own recovery, with ADB turned on there (**Advanced > Enable ADB**). Recovery turns ADB
off again after every restart.

## 1. Get everything onto the Mac

Install Xcode 27, then:

```sh
brew install --cask android-platform-tools
brew install llvm lld dtc mtools cmake ninja unifdef python@3.12 gh rustup libimobiledevice blacktop/tap/ipsw
```

The build script installs whatever else it needs.

Pick a folder that iCloud doesn't sync. iCloud can move large files off the Mac, and the build then hangs waiting for them. In that folder:

```sh
git clone https://github.com/UniXNU/UniXNU.git
git clone --recursive https://github.com/Project-Silicium/Mu-Silicium.git
git clone https://github.com/justinthebergejr/UniXNU-salami.git
curl -fLO https://updates.cdn-apple.com/2026FallFCS/3741bcd4-e0a6-43a7-bac1-74f363efb9ab/iPhone17,2_27.0.1_24A446_Restore.ipsw
```

The last line downloads iOS from Apple (12 GB). The four belong side by side.

Check the download. This should print `OK`:

```sh
echo "2b846dfd495f17eb074dacc6d892529df7f18587afdf930645747cd42286f538  iPhone17,2_27.0.1_24A446_Restore.ipsw" | shasum -a 256 -c
```

## 2. Build the boot image

Still in that folder:

```sh
cd Mu-Silicium
git checkout 147965d
git submodule update --init --recursive
git apply ../UniXNU-salami/firmware/mu-silicium-salami.patch
cd ../UniXNU-salami
tools/make-firmware-dtb.sh ../Mu-Silicium
cd ../UniXNU
git apply ../UniXNU-salami/unixnu-patches/0001-ios-27.0.1-24A446-iphone17-2.patch
./unixnu defconfig salami_ios27_defconfig -D ../UniXNU-salami
./unixnu build firmware --uefi ../Mu-Silicium
./unixnu bootimg --uefi ../Mu-Silicium --dtb ../UniXNU-salami/out/salami/firmware.dtb --ramdisk none -o ../ios.img
```

You now have `ios.img`, which starts iOS. If the build stops at `VfrLexer.cpp`, run this in `UniXNU` and try the firmware build again:

```sh
make -C out/feeds/mu_basecore-*/BaseTools/Source/C -j1
```

The remaining steps run from the `UniXNU-salami` folder:

```sh
cd ../UniXNU-salami
```

## 3. Copy two files from the phone

These belong to the phone's maker, so they aren't in this repository. With Android running and USB debugging on:

```sh
mkdir -p .cache/firmware/aston-gpu/qcom/sm8550/aston ~/salami-backup/audio
adb pull /vendor/firmware/a740_zap.mbn .cache/firmware/aston-gpu/qcom/sm8550/aston/a740_zap.mbn
adb pull /vendor/etc/firmware/tfa98xx.cnt ~/salami-backup/audio/tfa98xx.cnt
```

The first is the graphics firmware, and the build checks that it is the expected version (`scripts/data/aston-gpu-inputs.json`). The second holds the speaker settings. Without it the
speakers stay silent.

## 4. Make space for iOS (erases Android's data)

This takes 32 GB from the end of Android's storage and calls it `unixnu`. Start recovery, turn ADB on, and look at the plan first:

```sh
tools/rec.sh
python3 tools/salami-partition.py plan --unixnu ../UniXNU --output out/salami/partition-plan
```

Keep a copy of the original partition table. You need it to undo this:

```sh
cp out/salami/partition-plan/gpt-*.before ~/salami-backup/
```

Then apply it. It asks you to type a confirmation:

```sh
python3 tools/salami-partition.py apply --unixnu ../UniXNU --output out/salami/partition-applied
```

Now, in this order:

1. Restart into **recovery**, not Android.
2. Choose **Factory reset > Format data**.
3. Compare the `unixnu` numbers the tool printed with `first_lba` and `last_lba` under `[userdata]` in `board.toml`. If yours differ, put yours in.
4. Check that `unixnu` is `sda15`. The scripts refuse to write anywhere else.

## 5. Prepare the iOS files

Unpack the iOS images and make their verification tables:

```sh
(cd ../UniXNU && ./unixnu build userdata --dry-run)
python3 scripts/make-vroot-tables.py --unixnu ../UniXNU --policies scripts/policies/ios-27.0.1-24A446 --out out/salami/vroot \
  OS=../UniXNU/out/ipsw/24A446/043-69909-664.dmg SystemOS=../UniXNU/out/ipsw/24A446/043-68526-711.dmg
```

Download the Wi-Fi firmware:

```sh
(cd firmware/wcn7850 && for n in amss.bin m3.bin board-2.bin; do curl -fL -o $n "https://git.kernel.org/pub/scm/linux/kernel/git/firmware/linux-firmware.git/plain/ath12k/WCN7850/hw2.0/$n?h=20261019"; done)
```

Make up an identity for this installation. Do it once and keep the file: every later build has to use the same one, and it should stay private.

```sh
mkdir -p ~/salami-backup/seed && (umask 077 && openssl rand -hex 8 > ~/salami-backup/seed/chip-id)
```

## 6. Build, write and start iOS

```sh
SALAMI_BOOT_IMG=../ios.img tools/deploy.sh --full --mem 8
```

This builds everything, waits until the phone is in recovery with ADB on, writes iOS to the new space, checks what it wrote, and starts it. It
stops at the first problem, without starting a half-written system. A brand-new build reports one failed XNU link and carries on. That is expected.

**On the first start only**, choose *Install and boot > Erase Data, skip Hello, boot* in the boot menu. "Data" there is iOS's own storage, not
Android's. From then on the normal *iOS* entry starts by itself.

You're done. [Using it](../README.md#using-it) has the everyday part.

## Updating later

With the phone in recovery and ADB on:

```sh
SALAMI_BOOT_IMG=../ios.img tools/deploy.sh --mem 8
```

| Option | What it does |
| --- | --- |
| (none) | Builds, then writes only what changed |
| `--no-build` | Writes the last build again |
| `--full` | Writes everything, including iOS itself (16.6 GB). Needed the first time, or when the script says the windows changed |
| `--mem 8` | How much memory iOS gets, from 6 to 12 GB. The default is 12 |

## More memory (optional)

`ios.img` can give iOS up to 8 GB. For 12 GB, make `ios-12g.img` as [tools/loader](../tools/loader/README.md) describes. After that you can leave out
`SALAMI_BOOT_IMG` and `--mem`:

```sh
tools/deploy.sh
```

## If something goes wrong

- **`tools/rec.sh` says the phone isn't connected or isn't root:** turn ADB on again in recovery, and accept the prompt on the phone.
- **It stops with "no boot image":** add `SALAMI_BOOT_IMG=../ios.img`, as above.
- **iOS doesn't start:** try *iOS - without the new features* in the boot menu, then read the [log](development.md#logs).
- **The build hangs without an error:** if the files are in an iCloud folder, `ls -lO` shows `dataless` next to the ones iCloud moved away.
- **You want Android back:** restart the phone. iOS never replaces it.
