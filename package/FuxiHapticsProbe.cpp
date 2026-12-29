// SPDX-License-Identifier: BSD-2-Clause-Patent
// Pure-kernel SM8550 PM8550B High-Voltage Haptics (HAP525_HV) driver over SPMI Arbiter v7.
// 16 KiB CPU page safe: all MMIO windows are aligned to PAGE_SIZE (>= 16 KiB).
// From UniXNU's QcomPmicHaptics (f215329). Boot argument sheng-haptics (default 1; 0 off, 2 also plays a test at boot).
// kern.salami_haptic: a write of 1..1000 plays one tap of that strength; SpringBoard's own feedback uses it (AppSync's Haptics.m).
// sheng-ui-haptics=0 refuses it and leaves the slider's taps.
// sheng-ios-haptics (default 1): tell iOS that the phone has a vibration motor (declareMotor); 0 = apps see none.
// Exports QcomPmicHapticsActuatorOps for NativeIOA2Audio / iOS 27 CoreHaptics Actuator.
#include <IOKit/IOLib.h>
#include <IOKit/IOLocks.h>
#include <IOKit/IOMemoryDescriptor.h>
#include <IOKit/IODeviceMemory.h>
#include <IOKit/IODeviceTreeSupport.h>
#include <IOKit/IOService.h>
#include <kern/clock.h>
#include <kern/thread.h>
#include <mach/vm_param.h>
#include <pexpert/pexpert.h>
#include <sys/sysctl.h>

extern "C" {
#include "Sm8550SpmiArbiter.h"
#include "FuxiHapticsCore.h"
#include "QcomPmicHapticsActuator.h"
}

// [0] stage (0 off, 1 mapped, 2 apids found, 3 hw ready, negative error step),
// [1] cfg APID, [2] ptn APID, [3] hbst APID, [4] cfg_rev2 << 8 | ptn_rev2,
// [5] is_hv | clamp_5v << 1 | fault << 8, [6] taps_ok, [7] pulses_ok, [8] errors, [9] last_rc
extern "C" { volatile int32_t native_haptics_stats[10]; }
extern "C" int fuxi_haptics_set(uint32_t amp, uint32_t duration_ms);
extern "C" int fuxi_haptics_tap(uint32_t strength_milli);
extern "C" int native_ioa2_audio_publish_actuator_ops(const void *ops,
                                                      bool publish_ahs_ready,
                                                      const char *manufacturer);

namespace {
constexpr uint64_t kCore = 0xc400000, kObsrvr = 0xc440000, kChnls = 0xc500000, kCnfg = 0xc42d000;
constexpr uint64_t kMmioPageSize = 0x4000ULL;   // this kernel's page size
constexpr uint64_t kMmioPageMask = kMmioPageSize - 1ULL;

struct Window { IOMemoryMap *map; volatile uint32_t *va; };
struct Request {
    uint8_t pending;
    uint8_t is_tap;
    uint8_t stream_pending;
    uint8_t stream_amp;
    uint8_t stop_req;
    uint32_t stream_dur_ms;
    uint32_t strength_milli;
    uint32_t duration_ms;
};

Window gCore, gCnfg, gObs, gChn;
br_arbiter gArb;
uint32_t gApids;
int gApid[3] = {-1, -1, -1};
int gOwner[3] = {-1, -1, -1};
fuxi_hap_dev_t gDev;
IOLock *gLock;
Request gReq;
uint64_t gStopDeadline;
int gMode = 1;
bool gQuiet;
bool gIosTaps;   // iOS plays its own taps (sheng-ios-taps, default 1), so AppSync's stand-in for SpringBoard's (kern.salami_haptic) is off
QcomPmicHapticsActuator gActuator;
QcomPmicHapticsActuatorOps gActuatorOps;

bool mapWindow(Window &w, uint64_t base, uint64_t size) {
    const uint64_t alignedBase = base & ~kMmioPageMask;
    const uint64_t pageOff = base & kMmioPageMask;
    const uint64_t alignedSize = (pageOff + size + kMmioPageMask) & ~kMmioPageMask;
    IODeviceMemory *mem = IODeviceMemory::withRange(alignedBase, alignedSize);
    w.map = mem ? mem->map(kIOMapAnywhere | kIOMapInhibitCache) : nullptr;
    if (mem) mem->release();
    w.va = w.map ? reinterpret_cast<volatile uint32_t *>(w.map->getVirtualAddress() + pageOff) : nullptr;
    return w.va != nullptr;
}

int findPpid(uint32_t ppid, int *owner_out) {
    int best = -1, best_owner = -1;
    for (uint32_t i = 0; i < gApids; ++i) {
        const uint32_t map = gCore.va[(BR_APID_MAP + 4u * i) / 4u];
        if (!map || ((map >> 8) & 0xfffu) != ppid) continue;
        const int owner = static_cast<int>(gCnfg.va[(BR_CNFG_OWNER + 4u * i) / 4u] & 7u);
        if (best < 0 || owner == gArb.ee) {
            best = static_cast<int>(i);
            best_owner = owner;
        }
    }
    if (owner_out) *owner_out = best_owner;
    return best;
}

int spmiRead8(void *, fuxi_hap_block_t blk, uint8_t reg, uint8_t *val) {
    const unsigned idx = static_cast<unsigned>(blk);
    if (idx >= 3u || gApid[idx] < 0) return -19;
    return br_read8(gObs.va, &gArb, gApid[idx], reg, val);
}

int spmiWrite8(void *, fuxi_hap_block_t blk, uint8_t reg, uint8_t val) {
    const unsigned idx = static_cast<unsigned>(blk);
    if (idx >= 3u || gApid[idx] < 0 || gOwner[idx] != gArb.ee) return -13;
    return br_write8(gChn.va, gApid[idx], reg, val);
}

void spmiSleepUs(void *, uint32_t us) {
    if (us >= 2000u) IOSleep((us + 999u) / 1000u);
    else IODelay(us);
}

int actuatorIsReady(void *) {
    return __atomic_load_n(&native_haptics_stats[0], __ATOMIC_ACQUIRE) >= 3 ? 1 : 0;
}

int actuatorSetStream(void *, uint32_t amp, uint32_t dur_ms) {
    return fuxi_haptics_set(amp, dur_ms);
}

int actuatorPlayTap(void *, uint32_t strength_milli) {
    static uint32_t count;
    if (++count <= 40u || !(count & 63u)) printf("[fuxi-haptics] iOS tap %u strength %u\n", count, strength_milli);
    return fuxi_haptics_tap(strength_milli);
}

void syncStats(int last_rc) {
    native_haptics_stats[4] = (static_cast<int32_t>(gDev.cfg_rev2) << 8) | gDev.ptn_rev2;
    native_haptics_stats[5] = static_cast<int32_t>(gDev.is_hv | (gDev.clamp_5v << 1) | (static_cast<uint32_t>(gDev.last_fault) << 8));
    native_haptics_stats[6] = static_cast<int32_t>(gDev.taps_ok);
    native_haptics_stats[7] = static_cast<int32_t>(gDev.pulses_ok);
    native_haptics_stats[8] = static_cast<int32_t>(gDev.errors);
    native_haptics_stats[9] = last_rc;
}

void fail(int step, int rc) {
    native_haptics_stats[9] = rc;
    native_haptics_stats[0] = -step;
    printf("[fuxi-haptics] init failed step=%d rc=%d apid=(%d/%d,%d/%d,%d/%d) rev=(%#x,%#x)\n",
           step, rc, gApid[0], gOwner[0], gApid[1], gOwner[1], gApid[2], gOwner[2],
           gDev.cfg_rev2, gDev.ptn_rev2);
}

// sheng-product-id=0: iOS runs without its product ID, as before 2026-12-29 (board.toml has the reason for it). Also without a motor.
void applyProductId() {
    int enabled = 1;
    PE_parse_boot_argn("sheng-product-id", &enabled, sizeof enabled);
    IORegistryEntry *product = IORegistryEntry::fromPath("/product", gIODTPlane);
    if (!product) return;
    if (!enabled) product->removeProperty("product-id");
    printf("[salami] product-id %s\n", product->getProperty("product-id") ? "set" : "absent");
    product->release();
}

// iOS takes the motor from the device tree: MobileGestalt's closed-loop answer is what CoreHaptics' supportsHaptics gives to apps. The values
// are those of Apple's own tree for this model (DeviceTree.d94ap, 24A446: /product/haptics and /product/audio). Written here, and not in
// board.toml, so that a motor that did not answer is never declared: with it iOS waits for the haptic firmware (AHSFirmwareReadyNotifier).
bool declareMotor() {
    int enabled = 1;
    PE_parse_boot_argn("sheng-ios-haptics", &enabled, sizeof enabled);
    if (!enabled) return false;
    IORegistryEntry *product = IORegistryEntry::fromPath("/product", gIODTPlane);
    if (!product) return false;
    IORegistryEntry *node = IORegistryEntry::fromPath("/product/haptics", gIODTPlane);
    bool ok = node != nullptr;
    if (!node) {
        // An IOService, as IODeviceTreeSupport makes its entries: the app sandbox lets MobileGestalt read closed-loop from that class only
        // (phone log 2026-12-28: "deny(1) iokit-get-properties iokit-class:IORegistryEntry property:closed-loop").
        node = new IOService;
        if (node && node->init()) {
            node->setName("haptics");
            ok = node->attachToParent(product, gIODTPlane);
        }
    }
    if (ok) {
        uint32_t one = 1, two = 2;
        node->setProperty("closed-loop", &one, sizeof one);
        node->setProperty("supports-3rd-party-haptics", &one, sizeof one);
        node->setProperty("power-control-features", &two, sizeof two);
        if (IORegistryEntry *audio = IORegistryEntry::fromPath("/product/audio", gIODTPlane)) {
            uint32_t instant[2] = {0x6d6, 0x1db0}, tenth[2] = {0x1f4, 0xeef};
            if (!audio->getProperty("actuator-cpms-bgd_inst")) audio->setProperty("actuator-cpms-bgd_inst", instant, sizeof instant);
            if (!audio->getProperty("actuator-cpms-bgd_100ms")) audio->setProperty("actuator-cpms-bgd_100ms", tenth, sizeof tenth);
            audio->release();
        }
    }
    OSSafeReleaseNULL(node);
    product->release();
    return ok;
}

void workerThread(void *, wait_result_t) {
    thread_set_thread_name(current_thread(), "fuxi-haptics");
    // SPMI Arbiter v7 MMIO (0xc400000) is initialized by UEFI; 500 ms ensures IOKit
    // platform nub is ready while finishing well before VirtualAudio loads (~5.4 s).
    IOSleep(500);

    gArb.ee = 0;
    if (!mapWindow(gCore, kCore, 0x3000) || !mapWindow(gCnfg, kCnfg, 0x4000)) { fail(1, -12); return; }
    gArb.core = gCore.va; gArb.cnfg = gCnfg.va;
    const uint32_t version = gCore.va[0];
    gApids = gCore.va[BR_FEATURES / 4u] & BR_FEATURES_APIDS_MASK;
    if (version < BR_VERSION_V7_MIN || version >= BR_VERSION_V8_MIN || !gApids || gApids > 1024u) {
        fail(2, static_cast<int>(version)); return;
    }
    if (!mapWindow(gObs, kObsrvr, static_cast<uint64_t>(BR_OBS_APID_STRIDE) * gApids) ||
        !mapWindow(gChn, kChnls, static_cast<uint64_t>(BR_CHNL_APID_STRIDE) * gApids)) {
        fail(3, -12); return;
    }
    native_haptics_stats[0] = 1;

    gApid[FUXI_HAP_BLK_CFG] = findPpid(FUXI_HAP_PPID_CFG, &gOwner[FUXI_HAP_BLK_CFG]);
    gApid[FUXI_HAP_BLK_PTN] = findPpid(FUXI_HAP_PPID_PTN, &gOwner[FUXI_HAP_BLK_PTN]);
    gApid[FUXI_HAP_BLK_HBST] = findPpid(FUXI_HAP_PPID_HBST, &gOwner[FUXI_HAP_BLK_HBST]);
    native_haptics_stats[1] = gApid[0];
    native_haptics_stats[2] = gApid[1];
    native_haptics_stats[3] = gApid[2];
    if (gApid[0] < 0 || gApid[1] < 0 || gOwner[0] != 0 || gOwner[1] != 0) { fail(4, -13); return; }
    native_haptics_stats[0] = 2;

    gDev = {};
    gDev.bus.read8 = spmiRead8;
    gDev.bus.write8 = spmiWrite8;
    gDev.bus.sleep_us = spmiSleepUs;
    gDev.has_hbst = (gApid[2] >= 0) ? 1u : 0u;

    int rc = fuxi_hap_probe_and_init(&gDev);
    syncStats(rc);
    if (rc) { fail(5, rc); return; }

    __atomic_store_n(&native_haptics_stats[0], 3, __ATOMIC_RELEASE);
    printf("[fuxi-haptics] PM8550B HAP525_HV ready: apid=(%d,%d,%d) rev=(%u.%u,ptn=%u,hbst=%#x) f0=%uHz T=%uus hv=%u clamp5v=%u fault=%#x\n",
           gApid[0], gApid[1], gApid[2], gDev.cfg_rev2, gDev.cfg_rev1, gDev.ptn_rev2,
           gDev.hbst_rev, gDev.lra_f0_hz, gDev.lra_period_us, gDev.is_hv, gDev.clamp_5v, gDev.last_fault);

    // Publish Actuator ('pact') and AHSFirmwareReadyNotifier IOService immediately so
    // VirtualAudio discovers 'pact' within its 8 s startup window and HapticServerManager
    // unblocks Haptic 2.0 Engine initialization without waiting for ADSP bring-up.
    // salami: only together with the kernel sound device (sheng-audio-hal=3).
    uint32_t hal = 0;
    if (PE_parse_boot_argn("sheng-audio-hal", &hal, sizeof hal) && hal == 3) {
        const int pub_rc = native_ioa2_audio_publish_actuator_ops(
            qcom_pmic_haptics_actuator_ops(), true, "Apple");
        const bool declared = pub_rc == 0 && declareMotor();
        int taps = 1;
        PE_parse_boot_argn("sheng-ios-taps", &taps, sizeof taps);
        IORegistryEntry *product = IORegistryEntry::fromPath("/product", gIODTPlane);
        if (declared && taps && product && product->getProperty("product-id")) {
            gActuator.play_tap = actuatorPlayTap;
            __atomic_store_n(&gIosTaps, true, __ATOMIC_RELEASE);
        }
        OSSafeReleaseNULL(product);
        printf("[fuxi-haptics] early actuator publish rc=%d, declared to iOS=%d\n", pub_rc, declared);
    }

    if (gMode >= 2) {
        fuxi_hap_diag_t pre = {}, mid = {};
        fuxi_hap_read_diag(&gDev, &pre);
        const int rc_dir = fuxi_hap_play_direct_diag(&gDev, 1000u, 80u, &mid);
        syncStats(rc_dir);
        int rc_tap = 0;
        if (rc_dir == 0) {
            IOSleep(200);
            rc_tap = fuxi_hap_play_tap(&gDev, 1000u);
            syncStats(rc_tap);
        }
        printf("[fuxi-haptics] boot test rc=%d/%d hpwr=%#x->%#x hbst=(fol=%#x en=%#x st4=%#x) cfg=(en=%#x play=%#x vmax=%#x wf=%#x amp=%#x) fault=%#x\n",
               rc_dir, rc_tap, pre.hpwr_intf, mid.hpwr_intf,
               mid.hbst_follow, mid.hbst_vreg_en, mid.hbst_status4,
               mid.en_ctl, mid.spmi_play, mid.vmax, mid.drv_wf, mid.ptn_direct,
               gDev.last_fault);
    }

    IOLockLock(gLock);
    for (;;) {
        if (gReq.stream_pending) {
            const uint8_t amp = gReq.stream_amp;
            const uint32_t dur_ms = gReq.stream_dur_ms;
            gReq.stream_pending = 0;
            gReq.stop_req = 0;
            clock_interval_to_deadline(dur_ms, kMillisecondScale, &gStopDeadline);
            IOLockUnlock(gLock);
            rc = fuxi_hap_stream_start_or_update(&gDev, amp);
            syncStats(rc);
            IOLockLock(gLock);
            continue;
        }
        if (gReq.stop_req) {
            gReq.stop_req = 0;
            gStopDeadline = 0;
            IOLockUnlock(gLock);
            rc = fuxi_hap_stream_stop(&gDev);
            syncStats(rc);
            IOLockLock(gLock);
            continue;
        }
        if (gReq.pending) {
            const Request r = gReq;
            gReq.pending = 0;
            gStopDeadline = 0;
            IOLockUnlock(gLock);
            if (gDev.streaming) (void)fuxi_hap_stream_stop(&gDev);
            rc = r.is_tap ? fuxi_hap_play_tap(&gDev, r.strength_milli)
                          : fuxi_hap_play_direct(&gDev, r.strength_milli, r.duration_ms);
            syncStats(rc);
            IOLockLock(gLock);
            continue;
        }
        if (gDev.streaming && gStopDeadline != 0) {
            const uint64_t now = mach_absolute_time();
            if (now >= gStopDeadline) {
                gStopDeadline = 0;
                IOLockUnlock(gLock);
                rc = fuxi_hap_stream_stop(&gDev);
                syncStats(rc);
                IOLockLock(gLock);
                continue;
            }
            IOLockSleepDeadline(gLock, &gStopDeadline, gStopDeadline, THREAD_UNINT);
            continue;
        }
        IOLockSleep(gLock, &gStopDeadline, THREAD_UNINT);
    }
}
} // namespace

extern "C" const QcomPmicHapticsActuatorOps *qcom_pmic_haptics_actuator_ops(void) {
    static bool initialized = false;
    if (!initialized) {
        qcom_pmic_haptics_actuator_init_sink(&gActuator, actuatorIsReady, actuatorSetStream, nullptr,
                                             QCOM_HAP_ACTUATOR_DEFAULT_HOLD_MS);
        gActuatorOps = qcom_pmic_haptics_actuator_make_ops(&gActuator);
        initialized = true;
    }
    return &gActuatorOps;
}

extern "C" void fuxi_haptics_probe(void) {
    static bool started = false;
    if (started) return;
    started = true;
    applyProductId();
    int mode = 1;
    PE_parse_boot_argn("sheng-haptics", &mode, sizeof(mode));
    if (mode <= 0) {
        native_haptics_stats[0] = 0;
        return;
    }
    gMode = mode;
    (void)qcom_pmic_haptics_actuator_ops();
    gLock = IOLockAlloc();
    if (!gLock) { native_haptics_stats[0] = -1; return; }
    thread_t th = nullptr;
    if (kernel_thread_start(workerThread, nullptr, &th) == KERN_SUCCESS && th) {
        thread_deallocate(th);
    } else {
        native_haptics_stats[0] = -2;
    }
}

// The alert slider's silent position: nothing starts the motor while quiet, whoever asks, and a running vibration stops.
extern "C" void fuxi_haptics_set_quiet(bool quiet) {
    __atomic_store_n(&gQuiet, quiet, __ATOMIC_RELEASE);
    if (quiet) (void)fuxi_haptics_set(0, 0);
}

extern "C" int fuxi_haptics_tap(uint32_t strength_milli) {
    if (__atomic_load_n(&native_haptics_stats[0], __ATOMIC_ACQUIRE) < 3 || !gLock) return -19;
    if (__atomic_load_n(&gQuiet, __ATOMIC_ACQUIRE)) return 0;
    IOLockLock(gLock);
    gReq.pending = 1;
    gReq.is_tap = 1;
    gReq.strength_milli = strength_milli;
    gReq.duration_ms = 0;
    IOLockWakeup(gLock, &gStopDeadline, false);
    IOLockUnlock(gLock);
    return 0;
}

extern "C" int fuxi_haptics_pulse(uint32_t strength_milli, uint32_t duration_ms) {
    if (__atomic_load_n(&native_haptics_stats[0], __ATOMIC_ACQUIRE) < 3 || !gLock) return -19;
    if (__atomic_load_n(&gQuiet, __ATOMIC_ACQUIRE)) return 0;
    IOLockLock(gLock);
    gReq.pending = 1;
    gReq.is_tap = 0;
    gReq.strength_milli = strength_milli;
    gReq.duration_ms = duration_ms;
    IOLockWakeup(gLock, &gStopDeadline, false);
    IOLockUnlock(gLock);
    return 0;
}

extern "C" int fuxi_haptics_set(uint32_t amp, uint32_t duration_ms) {
    if (__atomic_load_n(&native_haptics_stats[0], __ATOMIC_ACQUIRE) < 3 || !gLock) return -19;
    if (amp == 0u || duration_ms == 0u) {
        IOLockLock(gLock);
        gReq.stream_pending = 0;
        gReq.stop_req = 1;
        IOLockWakeup(gLock, &gStopDeadline, false);
        IOLockUnlock(gLock);
        return 0;
    }
    if (__atomic_load_n(&gQuiet, __ATOMIC_ACQUIRE)) return 0;
    if (amp > FUXI_HAP_MAX_SINE_AMP) amp = FUXI_HAP_MAX_SINE_AMP;
    if (duration_ms < 12u) duration_ms = 12u;
    if (duration_ms > 500u) duration_ms = 500u;
    IOLockLock(gLock);
    gReq.stream_pending = 1;
    gReq.stop_req = 0;
    gReq.stream_amp = static_cast<uint8_t>(amp);
    gReq.stream_dur_ms = duration_ms;
    IOLockWakeup(gLock, &gStopDeadline, false);
    IOLockUnlock(gLock);
    return 0;
}

static int hapticSysctl(struct sysctl_oid *oidp, void *, int, struct sysctl_req *req) {
    static int allowed = -1;
    if (allowed < 0) {
        int value = 1;
        PE_parse_boot_argn("sheng-ui-haptics", &value, sizeof value);
        allowed = value != 0;
    }
    if (!allowed || !gLock || __atomic_load_n(&gIosTaps, __ATOMIC_ACQUIRE)) return 6;  // ENXIO: off
    int value = __atomic_load_n(&native_haptics_stats[0], __ATOMIC_ACQUIRE) >= 3;  // read: 1 = the motor is ready
    const int rc = sysctl_handle_int(oidp, &value, 0, req);
    if (rc || !req->newptr) return rc;
    if (value < 1 || value > 1000) return 22;  // EINVAL
    return fuxi_haptics_tap(static_cast<uint32_t>(value)) ? 6 : 0;
}
SYSCTL_DECL(_kern);
SYSCTL_PROC(_kern, OID_AUTO, salami_haptic, CTLTYPE_INT | CTLFLAG_RW | CTLFLAG_ANYBODY | CTLFLAG_LOCKED, nullptr, 0, hapticSysctl, "I", "");
