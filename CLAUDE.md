# CLAUDE.md (UniXNU-salami)

iOS 27.0.1 (24A446, iPhone17,2 identity) on Justin's OnePlus 11 (salami, CPH2451, SM8550, 16 GiB). Read README.md first: its
Status, "What runs where" and "Known issues" tables are the current state. @AGENTS.md has the repository conventions (aston/sheng).

## How Justin works

- Concise, copy-pasteable command blocks; natural tone, not formal. No comments inside command blocks (zsh runs `#` lines).
- Every block that touches the phone starts with `tools/rec.sh` (root ADB in recovery) or the step that gets the phone there.
- He likes stacking several features into one build. Keep each new feature behind a switch: a built-in boot argument in
  `package/BootWatchdogPolicy.c` (`PE_builtin_boot_args`) plus a `--variant` entry in `tools/deploy.sh` (boot menu, `name=0` wins).
- Give tests as a short numbered yes/no list, and say exactly which logs to pull afterwards.

## Layout (all in ~/Documents/GitHub)

- `UniXNU-salami` (this repo), `UniXNU` (main, firmware builds), `UniXNU-ci` (git worktree of UniXNU at the CI pin 00f47f6, kernel
  builds; prepared once by `tools/build-local.sh --setup`, marker `.salami-prepared`), `Mu-Silicium` (147965d + salamiPkg patch),
  `ios.img` (UEFI boot image), the iPhone17,2 IPSW.
- Build output: `~/salami-build/out` (outside iCloud Documents; codesign refuses xattrs). Runtime log:
  `~/salami-build/out/salami/ios-27.0.1-24A446/salami_ios27/logs/runtime.log`.
- Edits to UniXNU go into the UniXNU-ci worktree directly AND as a patch in `unixnu-patches/` (top level, or `<Component>/` for a
  submodule). Edits to driver checkouts (`drivers/QcomDwc3` etc., gitignored) go in `drivers/patches/<Checkout>/`.

## Cycle

```
tools/rec.sh
tools/deploy.sh
```
build -> boot menu variants -> pack root image -> write `unixnu` (sda15) from recovery -> verify -> `fastboot boot ../ios.img`.
`--no-build` repacks and writes the current payload. `--full` also writes the OS/SystemOS windows (needed when they change). `ASTON_WIFI=0` builds without the Wi-Fi stack.

Logs: kernel log from recovery (README Diagnostics), iOS syslog with `idevicesyslog >> out/salami/logs/syslog.txt` started before
boot (paired with `idevicepair pair`), crash reports with `idevicecrashreport -e out/salami/logs/crashes`.

## Hard limits and gotchas

- Boot line: 1000 bytes (unixnu check; DarwinBoot rejects >= 1023). It is full (~988). New always-on args go in
  `PE_builtin_boot_args`; the command line overrides them.
- Package code reads `sheng-*` argument names (the pin predates the prefix removal).
- RAM: `owned_memory_size = 0x180000000` (6 GiB). 8 GiB stalls the kernel right after the DarwinBoot hand-off.
- Never write Android's `userdata` (sda14); never run the `fastboot flash userdata` line unixnu prints. `unixnu` is sda15,
  LBA 52943616..61332223. Log window = last 8192 blocks (skip=8380416); diag export region skip=8314880, 65536 blocks.
- The audio overlay (`board.toml` audio_tool) is OFF: it made BTAudioHALPlugin loop its XPC listeners until audiomxd was killed,
  which also hid the keyboard. VirtualAudio stays in AllowOnlyNull (see Known issues #2).
- AppSync is on (brightness needs its backboardd tweak) in learn mode (`UNIXNU_APPSYNC_LEARN=1`); pin the iPhone hashes it prints.
- Don't reuse aston's partition numbers, serial, panel or gauge constants (scripts/ASTON-ONLY.md).

## Next up (README Known issues)

1. Wi-Fi auto-join: wifid's background scans get no fresh results (only its saved cache from the previous boot, all dropped by
   maxAge). Compare how its background scan reads results vs Settings' scan (`package/WifiNet.cpp`, Ath12kWifi `nw_mainline.c`).
2. Audio: get VirtualAudio past AllowOnlyNull (13T port: haptics settings for the model), then the TFA98xx speaker driver.
3. Corner radius: `display-corner-radius` in board.toml is a 36 pt guess; tune by eye.
