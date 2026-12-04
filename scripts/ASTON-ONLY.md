# Scripts that must not run on the OnePlus 11

These came over from UniXNU-aston and write to a phone or hardcode another board's layout: the Ace 3's adb serial (`868b7abb`),
its `unixnu` partition (`/dev/block/sda15`, LBA 115424000, 32 GiB) or the Xiaomi Pad's whole-`userdata` flash. Each one now stops
at its first line. Make a salami version (new serial check, this phone's partition numbers from `tools/salami-collect.sh`) before
using any of them, and keep the guard until then.

| Script | What it does on aston |
| --- | --- |
| `flash-aston-boot-a.py` | Flashes the Ace 3 boot image to `boot_a` |
| `flash-unixnu-image.py` | Writes the iOS root image to the Ace 3's `sda15` |
| `pull-aston-data.py` | Reads the Ace 3's Data store from `sda15` |
| `make-unixnu-payload-image.py` | Sizes images for the Ace 3's 32 GiB `sda15` |
| `build-sheng-payload.py` | Builds the Xiaomi Pad image that is flashed over the whole `userdata` |

`build-flash-image.sh` and `build-userdata-root-image.py` only build files and print commands; read the printed commands before
running any of them. The salami path in the README uses `fastboot boot` (RAM only, nothing flashed) for every boot test.
