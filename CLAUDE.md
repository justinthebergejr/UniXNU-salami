# CLAUDE.md (UniXNU-salami)

iOS 27.0.1 (24A446, iPhone17,2 identity) on the OnePlus 11 (salami, CPH2451, SM8550, 16 GiB). Read docs/known-issues.md first (the
current state), then docs/development.md. README.md is for users: keep it short and plain,
with no names or first person ("my", "our"), and put details in docs/. @AGENTS.md has the repository conventions (aston/sheng).

## Working style

- Concise, copy-pasteable command blocks; natural tone, not formal. No comments inside command blocks (zsh runs `#` lines).
- Every block that touches the phone starts with `tools/rec.sh` (root ADB in recovery) or the step that gets the phone there.
- Several features are stacked into one build. Keep each new feature behind a switch: a built-in boot argument in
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

- iCloud can offload big files here (`ls -lO` shows `dataless`): the IPSW extraction then hangs a build until it is downloaded again. The clean
  workspace is `~/salami-build/src`.

## Cycle

```
tools/rec.sh
tools/deploy.sh
```
build -> boot menu variants -> pack root image -> write `unixnu` (sda15) from recovery -> verify -> `fastboot boot ../ios-12g.img` (`SALAMI_BOOT_IMG`).
`--no-build` repacks and writes the current payload; iOS gets up to 14 GiB, less if no block is that big (`--mem 8` for 8). `--full` also writes the OS/SystemOS windows (needed when they change). `ASTON_WIFI=0` builds without the Wi-Fi stack.

Logs: kernel log from recovery (docs/development.md, Logs), iOS syslog with `idevicesyslog >> out/salami/logs/syslog.txt` started before
boot (paired with `idevicepair pair`), crash reports with `idevicecrashreport -e out/salami/logs/crashes`.

## Hard limits and gotchas

- Boot line: 1000 bytes (unixnu check; DarwinBoot rejects >= 1023). It is full (~988). New always-on args go in
  `PE_builtin_boot_args`; the command line overrides them.
- Package code reads `sheng-*` argument names (the pin predates the prefix removal).
- RAM: asks for 14 GiB (not tried; 12 and 8 work), set in the payload by `tools/deploy.sh` (`tools/salami-mem.py`); board.toml still says 6 GiB. Needs `salami-bootstrap-tables.patch`.
- A launchd job added by this port must run from `/usr/libexec` (addon `wifi-bin`); the system policy refuses `/private/var`.
- Never write Android's `userdata` (sda14); never run the `fastboot flash userdata` line unixnu prints. `unixnu` is sda15,
  LBA 52943616..61332223. Log window = last 8192 blocks (skip=8380416); diag export region skip=8314880, 65536 blocks.
- The audio overlay (`board.toml` audio_tool) is OFF: it made BTAudioHALPlugin loop its XPC listeners until audiomxd was killed,
  which also hid the keyboard. VirtualAudio needs `/product/audio` `acoustic-id` = 8017 (Known issues #2).
- AppSync is on (brightness needs its backboardd tweak) in learn mode (`UNIXNU_APPSYNC_LEARN=1`); pin the iPhone hashes it prints.
- Don't reuse aston's partition numbers, serial, panel or gauge constants (scripts/ASTON-ONLY.md).

## Next up (docs/known-issues.md)

1. Compare *Smoothness > Run all* on *iOS (12GB)* and *iOS (12GB) - old speed* (memory speed, fastest core, freed block cache; #6), then *old touch*. *NativeMetal graphics (test)* works and feels better (docs/development.md); check video, wallpapers and third-party apps on it. Also test short taps (#8), and that Home Screen taps aren't doubled.
   After that, the emoji key (#32).
2. Sensors (#28), from `tools/pull-sensor-files.sh`.
3. AirPods card (#26): read the distance limit sharingd sets.
4. Not tried yet: `sheng-keep-os` power-off.
5. Corner radius: `display-corner-radius` in board.toml is a 36 pt guess; tune by eye.
6. Set aside for later: iOS shows plugging in and unplugging more slowly than Android and SteamOS do; it should feel native. Compare with how SteamOS (slot B) detects it.

## iOSOnAnd tracker

After a phone boot or release, follow "iOSOnAnd tracker" in AGENTS.md and the `iosonand-tracker` skill.
