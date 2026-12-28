# DarwinBoot with a larger RAM window

`darwinboot-window.patch` changes UniXNU's DarwinBoot so that iOS can get more than 8 GiB: the limit is 16 GiB, `darwinboot-mem=N` on the
boot line replaces the device tree's size for one menu entry, and a size with no free block steps down 1 GiB at a time to 6 GiB.

Only the loader changes. `build.py DRIVER_DIR OUT_DIR` rebuilds it from the generated makefile of the last Mu-Silicium build, and
`pack.py IN.img DarwinBoot.efi OUT.img` puts it into a copy of the boot image (`img.py` reads and writes the image):

```sh
python3 tools/loader/pack.py ../ios.img OUT_DIR/DarwinBoot.efi ../ios-12g.img
```

Keep `ios.img`: `SALAMI_BOOT_IMG=../ios.img tools/deploy.sh --mem 8` is the way back.
