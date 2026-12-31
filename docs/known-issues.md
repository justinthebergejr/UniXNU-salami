# Known issues

The state on 29 December 2026. "Confirmed" means seen working on the phone, not only in a test on the Mac. The numbers are fixed, because source files
and notes refer to them.

**Open:** [18](#18-bluetooth-audio) · [8](#8-vibration-in-apps) · [9](#9-crash-at-the-end-of-shutdown) ·
[27](#27-microphone) · [28](#28-motion-and-light-sensors) · [17](#17-slowdowns) · [6](#6-smoothness) · [26](#26-no-airpods-pairing-card) · [13](#13-work-and-school-wi-fi) ·
[32](#32-emoji-key-off-screen) · [4](#4-corner-radius) · [10](#10-appsync-pins) · [12](#12-starting-without-a-computer) · [19](#19-airdrop)

## Open

### 27. Microphone

iOS listed a microphone that only gave silence, for three reasons: the setup used the reference board's input (AMIC3), it ran only with bit 4 of
`sheng-audio`, and its samples went to a buffer that the iPhone sound path doesn't read.

- **Fix:** the main microphone at the bottom, AMIC1 with bias supply 1 at 1.8 V, as OnePlus's device tree (project 22861) and this phone's SteamOS
  have it. It powers up at the first recording and is muted between recordings (`startMic` in `AudioProbe.cpp`; `sheng-audio-mic=0` leaves it silent).
  The capture code and its host test come from UniXNU-fuxi, which has the same codec. That test also found a parser mistake: the DSP's timestamp
  was read as an offset into the buffer.
- **Confirmed by ear** (2026-12-29): a 5 s recording in the test app plays back clearly. The first recording takes about half a second to start.
- **Not done:** the second microphone (AMIC4), noise reduction, calls.

### 33. Heat

The phone gets hot in ordinary use (2026-12-31; no temperature was measured). iOS has no temperature to act on: `thermalmonitord` finds no sensors ("no HID services"), and the
battery's temperature reads 2, which is not a real value. The processor's own limits still act: in one 2-minute start on 2026-12-30 the middle cores were held back in 2319 of
6518 busy intervals, down to 499 MHz (the log does not say whether for heat or current). What adds heat, from the source: the GPU never goes below level 4 of its
speed table, the L3 cache stays at its highest speed and the cores have no deep idle. Which matters most is not measured. Next: read the chip's temperature
sensors, log them, and slow the GPU and processor down before they get hot. The Xiaomi 13 port has a thermal driver to start from.

### 28. Motion and light sensors

No rotation, auto-brightness, proximity or compass. The sensors sit behind the audio DSP (ADSP). UniXNU's QcomQshSensors drives them on the Xiaomi 13 and can serve
as the base, but the DSP asks for the phone's own settings and calibration files. `tools/pull-sensor-files.sh` copies them from recovery to
`~/salami-backup/sensors`; they stay out of the repository. OnePlus's part is in `/odm/etc/sensor` (no "s"), which the pack script has to include.
The parts for project 22861: accelerometer and gyroscope icm4x6xx or bmi26x, compass ak0991x or mmc56x3x, light and proximity tcs3701. The driver isn't ported yet.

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

Scrolling the test app's grid of shadowed, animated tiles looks laggy (2026-12-29), although the app itself gets 60 updates a second. About 17 frames a second under
a finger in the diagnostic capture of 2026-12-04, which included the keyboard loop of #3. Read again with a report that knows the GPU copy path: 43% of
its frames were on time, and the late ones waited mostly before the render server sent work to the GPU (27 ms, against 15), less in the GPU (10 ms, against 6).

Waiting in apps, found with the new test pages on 2026-12-30: Swift's `Task.sleep` never came back. Its library has Apple's 24 MHz clock built in and this phone's
runs at 19.2 MHz, so a wait ended late by a quarter of the time since the start. `text-fixup1` (built-in boot argument) corrects the conversion; confirmed
on the phone the same day (never before, 0.8 s after, for half a second asked). *Waiting half a second* in Salami Test checks it each time the app opens.

*Run all*, first run (2026-12-30, 14 GB entry, new touch), frames handed to the display per second: turning symbols, shadows, glass and full screen 60; plain list,
flat tiles and gradients 54 to 57; symbols 46; dragging 50; *Everything* (turning symbols with shadows, under glass) 18. The app itself was on time on all pages. During
*Everything* half the copies took under 8 ms and the GPU was busy about half the time. A *record performance* start (2026-12-30) showed why: 196 render passes and
669 draws a frame at 17.8 frames per second, the GPU 41% busy, and the render server's encoding thread working without a break. About a third of that thread's
samples sat at the first write to a new page or in `madvise`: iOS's allocator returns freed 4 to 32 KiB blocks to the kernel at once, and each pass asks for the
same sizes again. The driver now keeps up to 12 MB of such blocks (3 MB in an app) for reuse (`block-pool=0` turns it off); with it
*Everything* runs at a steady 20.0 (kernel frame counts, 2026-12-30, 39 of 41 frames held for exactly three refreshes). Two more changes were on the phone for one
*Run all* on 2026-12-30: most pages held 60, *Everything* gave 17.5 to 18 (single runs, the earlier one after much longer use, so no change is proven). Memory was at the highest step and
no request was refused; the fastest core was preferred but only 7% busy, and the middle cores, 59% busy, averaged 1.8 GHz: why they do not run faster is the next question. The changes: that thread ran on the middle
cores while the fastest one was mostly idle, so the scheduler now prefers that core (`sheng-prime-core`); and nothing asked for main memory speed, so the CPU
governor now does (`sheng-membw`). Whether slow memory held anything back is a guess until *old speed* and *iOS (12GB)* are compared. The kernel log's clock was 23 to 24 s behind the app's (matched through the ten-second frame counts). Touch over the whole
start: 6889 reports, 1.8 ms to read one, at most 0.4 ms from interrupt to read, none dropped, no bus errors, none more than 12 ms apart.

Installed 2026-12-30, not yet compared with the old touch: touch is read as soon as the controller has a report instead of every 8 ms, outdated movement is dropped, and
one bus error no longer leaves the bus slow until the restart (`sheng-touch-smooth`; boot menu: *old touch*). Frame and touch times are now counted in every
start ([development notes](development.md#logs)). The first counts, right after a start: 7 of 227 and
5 of 83 copies to the screen took longer than a refresh, and cleaning CPU-drawn surfaces took 28 to 60 ms in ten seconds. Next: the same *Run all* with the new
and old touch at 12 GB, then the hardware touch bus.

The display hardware may be able to do the scaling to 1080x2412 instead of the GPU, which would save a copy of every frame. It would not be sharper: the phone's own
device tree lists 1080x2412 (60, 90 and 120 Hz) and 1440x3216 as separate panel modes, 60 Hz at 1080x2412 marked as the default, and in the smaller mode the panel enlarges
the picture itself. A sharper picture needs the panel switched to 1440x3216, with OnePlus's own commands. One DSI link, DSC 1.1 with two slices, 8 bits per pixel; the
default layout uses two mixers. Which mode really runs is read from the `[dpu]` rows, not known yet.

### 18. Bluetooth audio

AirPods play and switch between transparency, adaptive and noise cancellation (confirmed 2026-12-29). Three `text_fixups` in board.toml made that work: two stop the
plug-in from restarting a failed listener without end, one stops it from announcing "hearing settings changed" after every route change, which had
iOS rebuild the route twice a second until its watchdog killed the audio server. Changes to the AirPods' hearing settings may only apply at the next connection.

The volume works too (confirmed 2026-12-29). It was stuck at 100%: iOS sent the volume to the AirPods, and also told them that it would lower the sound itself, which it can't here ("software volume command
  expired"). A fourth fixup makes the plug-in answer that it has no software volume.
Still open: the pairing card ([#26](#26-no-airpods-pairing-card)).

### 26. No AirPods pairing card

Opening an AirPods case near the phone shows no card. Pairing from Settings works. The phone's log of 2026-12-28 shows that the radio part works: sharingd
receives the case's broadcasts and hands each to its distance estimator, which never reports "close". Two things may hold it back, and neither is proven:

- Signal. iOS's general limit for "close" is -45 dBm, averaged over 16 broadcasts. The strongest of 160 readings here was -44, and most were -46 to -58.
- Count. Only 5 broadcasts reached sharingd between opening the case and the AirPods connecting by themselves. A connected pair shows no card.

Next: read the limit sharingd sets for AirPods (its binary is on the OS volume), and try with the AirPods forgotten in Settings. An app can't see these
broadcasts, because iOS keeps Apple's own to itself.

### 8. Vibration in apps

The driver works: the alert slider and SpringBoard's own taps (volume buttons, long press) are confirmed on the phone (2026-12-29). They go through
`kern.salami_haptic` and AppSync's `Haptics.m` (`sheng-ui-haptics`).

Apps now see the motor (confirmed 2026-12-29), but couldn't move it, and tapping the test button repeatedly froze the app: `com.apple.audio.hapticd` stopped at
once ("Could not find haptics VAD"), so each request waited about six seconds. VirtualAudio didn't know which iPhone this is, because `/product` had no `product-id`.

`board.toml` now sets the iPhone17,2's own `product-id`, and iOS makes the haptics device and starts its engine. The first image with it crashed: with the model known, iOS
also takes the phone for one whose microphone and camera dot is drawn by secure hardware. QuartzCore refuses that layer (`CASecureIndicatorLayer`), SpringBoard
crashed until iOS ran `devicerecoverytool`, and the phone restarted (crash report 2026-12-29 00:50).

Two more `text_fixups` answer "no secure indicator" in SpringBoard and QuartzCore, so the ordinary dot is drawn; `scripts/check-text-fixups.py` checks all fixups
against the iOS files. Confirmed: no more crash, the dot shows while recording, tapping quickly doesn't freeze the app, and **the ringtone and long vibrations work.**

Light, strong and error taps did nothing. The iOS log shows that they are sent; they are over before the motor, driven as a stream at 1.7 V, has moved.

**Fix to try:** a pulse shorter than 46 ms becomes one of the motor's own taps (`QcomPmicHapticsActuator.h`, `sheng-ios-taps=0`: as before), and AppSync's stand-in for SpringBoard's
taps is then off. `scripts/check-haptics-host.py` passes. **Not tried on the phone.** The kernel log prints "iOS tap" with the strength.

### 13. Work and school Wi-Fi

eduroam and other 802.1X (username and password) networks are listed but can't be joined: the driver takes open and WPA2-Personal networks only, and
iOS gives up before asking it.

### 32. Emoji key off screen

The keyboard's emoji key is always half off the left edge, its center at the edge itself. The black bars in Discord were a separate problem, solved by giving iOS the
16 Pro Max's own screen size (440x956 points instead of 440x982; the old size is `fb-logical-h=2946`), confirmed 2026-12-29. The key didn't move with it, so the size isn't its cause.

**Next:** see how iOS places that key. Its inset comes out as 0; the corner radius that board.toml sets ([#4](#4-corner-radius)) is one thing to check, not proven.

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
| 5 | More than 6 GB of memory | The bootstrap pool held 16 page tables and 8 GB needs up to 20; `salami-bootstrap-tables.patch` makes it 36, enough for 16 GB. More than 8 GB also needs the loader of `tools/loader`. 8 and 12 GB confirmed. The default now asks for 14, not tried: the phone's 16 GB are two banks, 2 GB and the rest, and iOS needs one block. The loader takes less when 14 doesn't fit |
| 7 | Wrong time after a restart | `SalamiClock.c` sets the time before launchd from the PMK8550 seconds counter plus an offset in `/private/var/db/salami-rtc-offset`, saved within 30 s of the network or the user setting the clock (`sheng-rtc=0` turns it off). The first boot, and one after erasing Data, start at a fixed date. Confirmed after a restart; a cold boot isn't tested |
| 11 | File browser crashed on opening | iOS could not make a reference to `/`: the kernel's disk list gave the SystemOS volume the root volume's number, while its files report their own. `salami-union-mount-list.patch` puts the real number in the list. Confirmed |
| 14 | Blank icons in Settings | iconservicesagent ran with `CI_ENABLE_METAL_GPU=0`, and iOS has no OpenGL ES to fall back on. `salami-icon-environment.patch` lets the boot choose: `sheng-icons=3` (default) without that variable, `2` software renderer, `1` as before. `package/IconCacheReset.c` clears the cache once per generation and renderer. Confirmed |
| 15 | Other apps crashed at launch | Two causes. arm64 processes share the arm64e shared region with key 0, which must leave pointers unsigned (`salami-arm64-apps.patch`, `sheng-arm64-apps=0`: as before). Then AppSync's trust cache entry made installed apps platform tasks, which got them killed with EXC_GUARD (`salami-user-apps.patch`). Confirmed with Refractify. Apps that need FairPlay still can't run |
| 16 | Lock Screen editor stuck | Customize: the port's wallpaper freeze parked every frame after the first. Posters now run at 30 fps instead (`AdrenoMetal/0003`, `wallpaper-freeze=1`: as before). "+": `sheng-lite` had disabled duetexpertd, which supplies the gallery (`sheng-gallery=0`: as before). Both confirmed. Watch the posters' memory |
| 20 | Buttons, flashlight, vibration and slider all missing on one boot | ButtonProbe's setup failed silently and the rest waited for it. Cause unknown. Setup now retries for 5 s and logs `[buttons]`, and the others start regardless |
| 21 | Green and black dashes in pictures, flicker | The CPU's drawing could still be in its cache when the GPU read the surface: `sys_dcache_flush` does nothing on iOS 27. The Metal frontend now cleans a changed surface first (`AdrenoMetal/0004`, `surface-clean=0` turns it off). Confirmed |
| 22 | Refused video frames | 234 ordinary `420v` frames refused in 20 s, reason unknown. No flicker seen since #21 was fixed, but the log wasn't checked again. Refusals now appear in the iOS log ("NativeAdrenoMetal surface refused") |
| 24 | Static in Refractify | Probably sound written late while the CPU decoded animated cover art. The reader stayed 60 ms behind instead of 30 (`sheng-audio-lag`; now more, #31), and `[audio-ioa2] 10 s:` rows count holes, clipped frames and jumps. Confirmed gone |
| 25 | Power button left the screen black | CoreBrightness's timed fades never advance on this phone, so the fade on wake never reached the backlight. `BacklightMode.m` asks for the brightness without a fade (`unixnu-patches/0011`, `backlight-fade=1`: as before). Confirmed; the button needs a split-second hold. Why the fades stall is unknown |
| 30 | Apps read the brightness as 0% | Not looked into; the test app read 70% on the next image |
| 23, 29 | Video flickered to black, full screen froze the phone and closed the app | Video used up the memory: backboardd held 9 GB in 7669 regions (crash report 2026-12-29 00:16). Two faults in the Metal frontend, fixed together in `AdrenoMetal/0007`: a frame's second plane left its import in an autorelease pool that may never empty (`scripts/check-surface-pool-host.py`), and a surface counted as in use as long as its texture lived (now per command buffer, after AdrenoMetal 397283c07; `surface-use-command=0`: as before). Which one did it isn't known. Full screen also needed `AdrenoMetal/0006`, and copy-protected video `AdrenoMetal/0005` so that it doesn't black out the screen; its own picture stays blank. Confirmed. The iOS log has a "NativeAdrenoMetal surfaces:" line every ten seconds: "made" minus "released" should stay level |
| 31 | Choppy sound for two seconds after it starts | Core Audio has a 24 MHz counter built in, and this phone has 19.2 MHz, so it dropped about ten buffers per start while it corrected itself. `text-fixup0` (built-in boot argument) changes the number (`text-fixup0=off`: as before), and `AudioProbe.cpp` then reports real time. `scripts/check-audio-start-host.py` models it. Confirmed |

The flashlight had two causes as well: AVFlashlight wouldn't start without a camera service, and SpringBoard's sandbox refused `kern.salami_torch`. Both are
fixed (`Flashlight.m`, `salami-user-apps.patch`), confirmed.
