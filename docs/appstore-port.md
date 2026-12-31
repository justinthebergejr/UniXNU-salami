# App Store / FairPlay port (salami)

Goal: get the stock iOS 27 App Store past "Cannot Connect" so an authorized Apple account can acquire apps. Derived from
brunostjohn's ios-on-switch-lmao (`drivers/SwitchFairPlay`, `drivers/SwitchAppleID`), which does the same on iPadOS 27.

## What works signed out

On the phone (CPH2451, iOS 27.0.1, 2026-12-31), without an Apple Account: Maps, News and iTunes load and work. Weather is not installed. The App Store itself
was not checked again.

## Why it fails today

The App Store needs two things salami did not provide:

1. **Hardware platform** — MobileGestalt `HardwarePlatform`. **Fixed (2026-12-15):** `platform-name = "t8140"` in the profile
   `[adt].root.string` (`unixnu-patches/0001`). A runtime setProperty raced AMS, which cached it empty; the ADT value is read
   when IOPlatformExpertDevice is built, so no empty window.
2. **Anisette / device identity** — `akd` logs `ADIGetIDMSRouting failed -45017` and `no active account`. Every storefront and
   sign-in request needs an anisette token (OTP + machine ID) minted by `adid`/`fairplayd` from Apple hardware we lack. **This is
   the remaining blocker.** No shortcut: the token path must be stood up.

## How Bruno solves it (and what carries to salami)

| Bruno component | What it does | salami plan |
| --- | --- | --- |
| `sapd` + Bionic loader (`BionicLoader.c`, `BionicADI.c`) | Loads Android `libCoreFP.so` under Darwin, runs its ADI to mint anisette; serves it over XPC `com.apple.…`-shadowing Mach service | Port the daemon. ChatGPT's `tools/corefp-darwin` already loads `libCoreFP.so` and runs `JNI_OnLoad` on salami (arm64e) — that's the loader half proven. |
| `modern/` ADI backend (Go + Unicorn) | Alternative ADI via emulated macOS StoreAMD | Fallback only; prefer the Android `libCoreFP.so` path (no Go/Unicorn toolchain in salami's build). |
| `SwitchAnisette.mm`, `SwitchActivation.mm` | ObjC-runtime hooks of `AMSAnisette`/`AMSAnisetteProvisionTask` and MobileGestalt inside App Store/auth procs; delegate to `sapd` | Port the hooks. Injection via the owner overlay + a DYLD insert or launch-constraint-skipped hook dylib, not ElleKit/Sileo. |
| Pinned `adid`/`fairplayd`/`CoreFP`/`AppleMediaServices` | Replacement system binaries | May not be needed if hooks delegate to `sapd`; decide after milestone 2. |
| Overlay union-mount (`SwitchRawMount.h`, `native_owner_publish_raw_boot_manifest`) | Shows injected files over the sealed system volume | **Already in salami.** Same `native_owner_*` symbols. See below. |

## The overlay foundation already exists

salami inherits UniXNU's `owner` subsystem — APFS `MNT_UNION` mounts over the sealed system volume, done in `kern_exec.c`
before launchd. Relevant patches in `UniXNU-ci/patches/xnu-12377/`:

- `offline-owner-systemos-mount.patch` — mounts the OS/SystemOS/Data volumes.
- `zzy-staged-system-apps.patch` — copies + unions staged apps over `/Applications` (`owner-staged-apps=1`, boot-log stage 5).
- `zzy-native-gpu-addon-mount.patch` — a **new addon overlay** for the GPU Metal plugin. **This is the template** for a FairPlay
  addon overlay.
- `zzyc-owner-skip-launch-constraints.patch` — lets injected/replacement binaries run (launch constraints waived).
- `offline-owner-boot-manifest.patch` — the boot manifest `sapd`/plists hang off.

So the FairPlay overlay is a new `zzy-*-addon-mount`-style patch that stages: `sapd` → `/usr/libexec`, the AMSAnisette hook
dylib, and launchd plists → the cryptex Supplemental LaunchDaemons path (iOS 27 bootstraps it from the commpage byte the 27
kernel sets). Everything gated behind `sheng-store` so it is off by default.

## Injection mechanism: reuse, don't build

**The overlay already does daemon injection in production on salami.** `gpu-addon=1` is on (board.toml). Its content blob
(`NGPUADD2`, built by `UniXNU-ci/scripts/make-gpu-addon.py`, handed over as `/chosen/memory-map/GpuAddon`) is inflated into
`/private/var/ngpu/` on Data, then `bindfs` `MNT_RDONLY|MNT_UNION` mounts stage dirs over sealed system dirs before launchd
(`zzy-native-gpu-addon-mount.patch`; `native_bindfs_boot_mount` waives the bindfs entitlement and forces root:wheel). salami
already ships daemons this way: `bluetooth_tool`/`wifi_tool` stage `bluetoothd`, `BlueTool`, `wpa_supplicant` with launchd jobs,
and `/private/var/ngpu/xpc/launchd.plist` overlays `/System/Library/xpc/launchd.plist` (where redfin registers its sapd job).

So the App Store shim is a new **`store_tool`** (board.toml, e.g. `scripts/build-store-userspace.py`, modeled on
`build-bluetooth-userspace.py`): it stages the daemon(s) + dylib into the addon and emits a `report.json` `directories` map;
`make-gpu-addon.py` + a mount patch (modeled on `zzyd-sheng-audio-addon-mount.patch`) do the layering + union. All gated by
`sheng-store`. No new union-mount kernel code.

## Milestones (revised)

0. **libCoreFP loads under Darwin** — done (ChatGPT `tools/corefp-darwin`, `JNI_OnLoad` → 0x10006 on salami arm64e).
1. **Overlay scaffolding** — a `store_tool` + board.toml `store_tool` line + mount patch, gated by `sheng-store`, staging a
   trivial placeholder launchd daemon that logs and stays up. Prove it runs with `sheng-store=1` on the boot line. (The mechanism is proven by
   bluetoothd/wpa_supplicant; this just stands up the salami-side `store_tool` pipeline and repurposes `sheng-store` to gate the
   overlay instead of re-enabling fairplayd.H2.)
2. **sapd mints anisette** — port the daemon (Bruno's Android-`libCoreFP.so` SAP/ADI, or redfin's macOS-asset OneiOS sapd over
   loopback). Verify it returns OTP+MID. Raise its jetsam limit to 256 MB.
3. **Mescal/AMSAnisette shim** — a `libmescal.dylib` injected via `DYLD_INSERT_LIBRARIES` into wrapped `accountsd`/`appstored`
   (redfin pattern), proxying Mescal/SAP to sapd. Re-verify selectors + User-Agents + storefront code against iOS 27 (24A446),
   not iPadOS 17 / iOS 16.
4. **Wire + test** — boot with `sheng-store=1`, sign in with an authorized account, acquire a free app. Fresh-vnode re-sign downloaded
   bundles. Record storefront / install / launch as separate checkpoints.

## Second reference: DenialOfGravity/ios-redfin (Pixel 5, iOS 16.7.16)

A leaner App Store shim than Bruno's (commit 7a34e4d, `phone/store/sapd/`). Changes our approach:

- **Do NOT enable `fairplayd.H2`.** With no kernel `FairPlayIOKit` provider (we have none), it exits every ~10 s and
  `AMSFairPlayGetDeviceType` blocks AppStore's `bag.xml` indefinitely → "Cannot Connect". redfin's Option A: keep it disabled,
  shim Mescal in userspace. salami's **default** watchdog policy already disables `fairplayd.H2`/`fairplayd.A2`/`adid`
  (`BootWatchdogPolicy.c` `lite_jobs`, same 10 s-relaunch reason). But `sheng-store=1` *re-enables* them (`stock_store_jobs`),
  so `v-store` opts into the bad state — a dead end. **Repurpose `sheng-store`/`v-store` to gate the Mescal-shim overlay, and
  stop re-enabling fairplayd.H2/adid.** (Option B — a private kernel `FairPlayIOKit` overlay from a decrypted matching
  kernelcache — is heavier, later.)
- **Injection via `DYLD_INSERT_LIBRARIES`, not ElleKit.** Stage a `libmescal.dylib` and wrap `accountsd` + `appstored`
  (move stock to `.real`, put a tiny wrapper that sets `DYLD_INSERT_LIBRARIES` in front). The dylib proxies Mescal/SAP
  (`AMSMescalSession`, `AMSMescalFairPlay`, `SSVFairPlaySAPSession`) to a local `sapd` over loopback HTTP
  (`127.0.0.1:8099/sign`). Fits salami's owner overlay cleanly — no jailbreak injector. Note: stock `installd` has
  `__RESTRICT,__restrict`, so it can't be DYLD-injected — watch `/var/containers/Bundle/Application` out-of-process with a
  `kqueue` EVFILT_VNODE watcher instead.
- **sapd must raise its jetsam limit to 256 MB** via `memorystatus_control` before doing work (unlabeled launchd daemons
  default to InactiveHard 6 MB) — else it is killed mid-request. A root `sapd-wrap` does this, then execs the real sapd.
- **Fresh-vnode re-signing rule:** re-signing a Mach-O in place triggers `cs_invalid_page` → SIGKILL. Always stream-copy the
  Mach-O + `_CodeSignature/CodeResources` to a temp `.st-new` and `rename()` into place. **Likely the YTMusic launch crash**,
  and required for every App Store download (which also needs `.sinf`/FairPlay page decryption with the account's key).
- **Still needs Apple CoreFP/Commerce assets** staged locally (from macOS here, vs Bruno's Android `libCoreFP.so`). No port
  avoids this. redfin builds its sapd from an upstream open-source "OneiOS" tree + `patch-hwid.py`/`patch-seek.py`.
- **iOS-version gap:** redfin is 16.7.16. User-Agent strings, the `,32`→`,29` storefront normalization (salami needs its own
  iPhone17,2 mapping), and Mescal selectors must be re-checked against iOS 27 (24A446).

Decision pending: Bruno's Android-`libCoreFP.so` sapd vs redfin's macOS-asset OneiOS sapd. redfin's DYLD-inject + loopback
proxy is the better injection half regardless; pick the sapd backend at milestone 2.

## Constraints / notes

- Proprietary blobs (`libCoreFP.so`, Apple Music APK, any pinned Apple binaries) stay out of git, like `tfa98xx.cnt`.
- Bruno's code is BSD-2-Clause-Patent — reusable with the license header kept.
- Every piece gated behind the existing `sheng-store` switch (no menu entry now); default iOS unaffected.
- The same overlay later lets us drop the looping `BTAudioHALPlugin` (docs/known-issues.md #2 / audio loop), so milestone 1 has a
  second payoff.
