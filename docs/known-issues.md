# Known issues

The state on 28 December 2026. "Confirmed" means seen working on the phone, not only in a test on the Mac. The numbers are fixed, because source files
and notes refer to them.

**Open:** [23](#23-music-videos-turn-the-screen-black) · [25](#25-the-power-button-leaves-the-screen-black) · [9](#9-crash-at-the-end-of-shutdown) ·
[17](#17-slowdowns) · [6](#6-smoothness) · [18](#18-bluetooth-audio) · [26](#26-no-airpods-pairing-card) · [8](#8-vibration) · [11](#11-files-app) · [13](#13-work-and-school-wi-fi) ·
[4](#4-corner-radius) · [10](#10-appsync-pins) · [12](#12-starting-without-a-computer) · [19](#19-airdrop)

## Open

### 23. Music videos turn the screen black

For copy-protected video, CoreAnimation asks for protected screen buffers. The driver answered 0, so CoreAnimation dropped them and the whole screen went black.

- **Tried:** the render server now answers the protection options, and textures that read a protected surface are refused, so that only the video's own
  picture stays blank (`AdrenoMetal/0004`, `protected-screen=0` turns it off). The host test passes. On the phone the screen still goes black.
- **What the log shows:** 1643 refused 1320x2946 `&BGA` render targets, "NativeAdrenoMetal surface refused: step 2", which is the base address or size
  check. Most likely `IOSurfaceGetBaseAddress` is 0 for a protected surface (its row size reads 0 too), and the frontend imports by CPU address.
- **Next:** import such a surface without a CPU mapping, or have CoreAnimation not ask for protected buffers.

The video's own picture will stay blank either way: nothing here protects its pixels.

### 25. The power button leaves the screen black

iOS keeps running and sees every press. CoreBrightness's timed fades never advance on this phone, so the 0 to 1 fade on wake never reaches the
backlight. Older builds have the same stuck fade at startup.

- **Fix:** `BacklightMode.m` asks for the brightness without a fade (`unixnu-patches/0011`; `backlight-fade=1` brings the fade back). It passes its
  host test, and CoreBrightness's code applies a change without a fade at once. **It has not been in an image or on the phone yet.**
- **Until then:** the power button, and possibly auto-lock, can leave the screen black. Restart to recover.
- **Unknown:** why the fades stall.

### 9. Crash at the end of shutdown

The first unmount pass took away the SystemOS volume, which holds the shared cache launchd runs from. 6 ms later launchd's instruction fetch failed
(SIGBUS) and the kernel panicked, after the data was written. `salami-shutdown-keep-os.patch` keeps that read-only volume mounted (`sheng-keep-os=0`:
as before). Not tried on the phone.

### 17. Slowdowns

SpringBoard stalled 0.2 to 0.7 s at a time, and 4 s at the first unlock (2.7 s of it before one lock screen snapshot was loaded). Tried against it: the
reference board's CPU governor values, the full touch boost, and this development kernel's preemption and interrupt timing off
(`salami-speed-and-bt-audio.patch`; `validation_disables=0` turns the timing back on). The effect hasn't been measured. Animated cover art is decoded on
the CPU, 80 to 112 ms a frame. SpringBoard also retries the missing CommCenter once a second.

### 6. Smoothness

About 17 frames a second under a finger in the diagnostic capture, which included the keyboard loop of #3. Next: compare GENI and GPIO touch with the same
scroll (touch-thread CPU time, failures, frame timing). The GENI test needs I²C firmware and FIFO support on SE4.

### 18. Bluetooth audio

AirPods pair, but play no sound (confirmed 2026-12-28).

The stock BTAudioHALPlugin loops on `com.apple.BTAudioHALPluginAccessories` ("Operation already in progress", about 500 times a second), so the port's plug-in
directory disables it. `sheng-bt-audio=1` (boot menu: *iOS + Bluetooth audio*) leaves it on. Not tried, and it may loop again.

### 26. No AirPods pairing card

Opening an AirPods case near the phone does nothing (2026-12-28). Pairing from Settings works. The cause is unknown and no log has been taken yet. First
checks: whether bluetoothd receives the case's Bluetooth LE advertisements, and whether the services that `sheng-lite` turns off, such as
identityservicesd, are needed for the card.

### 8. Vibration

The driver works, and the alert slider's tap is confirmed. SpringBoard's own taps (long press, sliders, passcode) go through `kern.salami_haptic` and
AppSync's `Haptics.m` (`sheng-ui-haptics`). The sandbox refused those writes; `salami-user-apps.patch` allows them, and that hasn't been checked. Taps
inside other apps and ringtone vibration need `/product/haptics` in the device tree, which also makes backboardd wait for the haptic controller without
a limit.

### 11. Files app

Crashes with SIGSEGV when opened.

### 13. Work and school Wi-Fi

eduroam and other 802.1X (username and password) networks are listed but can't be joined: the driver takes open and WPA2-Personal networks only, and
iOS gives up before asking it.

### 4. Corner radius

The profile's 62 points (16 Pro Max) leave the wallpaper showing in the corners during app launch zooms. `board.toml` sets 36 as a first estimate, to be
tuned by eye.

### 10. AppSync pins

Learn mode accepts whatever the OS image holds. The iPhone17,2 hashes it prints should be pinned.

### 12. Starting without a computer

A shelved plan. The phone has separate `recovery_a` and `recovery_b` partitions, so a boot image flashed there would make "reboot to recovery" start iOS
while a normal boot stays Android. The costs: back up both recoveries first, `fastboot boot` the crDroid recovery for every deploy, and flash again after
ROM updates, which rewrite recovery and switch slots.

### 19. AirDrop

Needs Apple's peer-to-peer Wi-Fi (AWDL) or Wi-Fi Aware. Ath12kWifi has neither, and identityservicesd is off (`sheng-lite`).

## Solved, worth watching

| # | What it was | What fixed it |
| --- | --- | --- |
| 1 | Wi-Fi didn't rejoin by itself | iOS takes a network's age from `TIMESTAMP`, 8 bytes at 0x8d0 of the 2280-byte scan record. The driver filled 1164 bytes, so every network looked too old. Confirmed: it joins about 16 s into the first scan. `sheng-wifi-join=0` brings the old record back. Long sessions, and reconnecting after the access point goes away, aren't tested |
| 2 | No iOS sound | The device tree lacked `/product/audio` `acoustic-id`, which names the tuning set (`/Library/Audio/Tunings/AID8017`), so VirtualAudio stayed in `AllowOnlyNull`. board.toml sets it, with fuxi's seven VirtualAudio `text_fixups`. The kernel drives the two TFA9873 amps (`SalamiTfa9873.c`); `sheng-audio=19` plays a 2.5 s tone at boot. No speaker protection runs, so playback is kept 12 dB down (`sheng-audio-cap`). Confirmed. Calls and recording aren't tested |
| 3 | Keyboard laid itself out every 6 ms without Wi-Fi | A missing `Offline Dictation Status` preference (found by rootstockos/UniXNU). `package/SalamiKeyboardFix.c` sets it once at boot (`sheng-keyboard-fix=0` skips it). It has to run from `/usr/libexec`: the system policy refuses `/private/var`. Confirmed |
| 5 | More than 6 GB of memory | The bootstrap pool held 16 page tables and 8 GB needs up to 20; `salami-bootstrap-tables.patch` makes it 36, enough for 16 GB. More than 8 GB also needs the loader of `tools/loader`. 8 and 12 GB confirmed |
| 7 | Wrong time after a restart | `SalamiClock.c` sets the time before launchd from the PMK8550 seconds counter plus an offset in `/private/var/db/salami-rtc-offset`, saved within 30 s of the network or the user setting the clock (`sheng-rtc=0` turns it off). The first boot, and one after erasing Data, start at a fixed date. Confirmed after a restart; a cold boot isn't tested |
| 14 | Blank icons in Settings | iconservicesagent ran with `CI_ENABLE_METAL_GPU=0`, and iOS has no OpenGL ES to fall back on. `salami-icon-environment.patch` lets the boot choose: `sheng-icons=3` (default) without that variable, `2` software renderer, `1` as before. `package/IconCacheReset.c` clears the cache once per generation and renderer. Confirmed |
| 15 | Other apps crashed at launch | Two causes. arm64 processes share the arm64e shared region with key 0, which must leave pointers unsigned (`salami-arm64-apps.patch`, `sheng-arm64-apps=0`: as before). Then AppSync's trust cache entry made installed apps platform tasks, which got them killed with EXC_GUARD (`salami-user-apps.patch`). Confirmed with Refractify. Apps that need FairPlay still can't run |
| 16 | Lock Screen editor stuck | Customize: the port's wallpaper freeze parked every frame after the first. Posters now run at 30 fps instead (`AdrenoMetal/0003`, `wallpaper-freeze=1`: as before). "+": `sheng-lite` had disabled duetexpertd, which supplies the gallery (`sheng-gallery=0`: as before). Both confirmed. Watch the posters' memory |
| 20 | Buttons, flashlight, vibration and slider all missing on one boot | ButtonProbe's setup failed silently and the rest waited for it. Cause unknown. Setup now retries for 5 s and logs `[buttons]`, and the others start regardless |
| 21 | Green and black dashes in pictures, flicker | The CPU's drawing could still be in its cache when the GPU read the surface: `sys_dcache_flush` does nothing on iOS 27. The Metal frontend now cleans a changed surface first (`AdrenoMetal/0004`, `surface-clean=0` turns it off). Confirmed |
| 22 | Refused video frames | 234 ordinary `420v` frames refused in 20 s, reason unknown. No flicker seen since #21 was fixed, but the log wasn't checked again. Refusals now appear in the iOS log ("NativeAdrenoMetal surface refused") |
| 24 | Static in Refractify | Probably sound written late while the CPU decoded animated cover art. The reader stays 60 ms behind instead of 30 (`sheng-audio-lag`), and `[audio-ioa2] 10 s:` rows count holes, clipped frames and jumps. Confirmed gone |

The flashlight had two causes as well: AVFlashlight wouldn't start without a camera service, and SpringBoard's sandbox refused `kern.salami_torch`. Both are
fixed (`Flashlight.m`, `salami-user-apps.patch`), confirmed.
