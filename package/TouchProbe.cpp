// SPDX-License-Identifier: BSD-2-Clause-Patent
// OnePlus Ace 3 (aston): default-off staged bring-up of the Synaptics S3910 touch controller on QUP1 SE4. `sheng-touch=<n>`:
//   1  read-only snapshot of the GCC branches, the S4 DFS levels and the touch pins
//   2  vote the QUP clocks, wait for them, configure the SPI pins, read the GENI engine identity
//   3  GENI SPI init and clock; power (ldob4 through RPMh, AVDD on GPIO 10) and reset (GPIO 24) the controller; identify it and
//      select on-controller (LBP) contact reports (S3910.c, the TouchComm v1/v2 implementation of the OnePlus 13T port)
//   4  report loop: the ATTN line (GPIO 25, active low) wakes the thread, contacts go to ShengHidInput through native_touch_*
// The transport (clock votes, pins, SE DMA behind an SMMU bypass, the TLMM summary interrupt) is the reference board's: its
// Novatek controller sits on the same serial engine and pins. The controller firmware stays in the S3910's flash; nothing is
// downloaded or erased. Every stage reports on the diagnostic page; the first failure stops the sequence. Nothing here is
// validated on the device until a boot has shown it. Board constants and their sources are in TouchBoard.h.
//
// Other arguments: sheng-touch-hz (SPI clock), sheng-touch-flip (bit 0 mirror X, bit 1 mirror Y, bit 2 swap the axes),
// sheng-touch-poll=1 (sample ATTN every 8 ms instead of waiting for its interrupt), sheng-touch-delay=<SE_SPI_DELAY_COUNTERS>,
// sheng-touch-rail=0 (no RPMh request for ldob4: the rail is assumed on).
#include <IOKit/IOService.h>
#include <IOKit/IOLib.h>
#include <IOKit/IOMemoryDescriptor.h>
#include <IOKit/IOBufferMemoryDescriptor.h>
#include <string.h>
#include <libkern/c++/OSSharedPtr.h>
#include <kern/thread.h>
#include <kern/clock.h>
#include <mach/mach_time.h>
#include <IOKit/IOLocks.h>
#include <pexpert/pexpert.h>
#include "AppsSmmuLock.h"
#include "GeniI2c.h"
extern "C" {
#include "GeniSpi.h"
#include "TouchPacing.h"
#include "S3910.h"
#include "QcomRpmh.h"
#include "TouchBoard.h"
#include "TouchTrace.h"
#include "SmmuBypass.h"
}

// The finger arrays keep the reference board's size: ShengHidInput and BootProgress declare them with 12 entries.
#define TOUCH_SLOTS 12

extern "C" {
char native_touch_rows[4][120];
char native_touch_trace[8][120];
volatile uint32_t native_touch_loop_step;
volatile uint32_t native_touch_stage_req, native_touch_stage_done, native_touch_step, native_touch_frames,
    native_touch_valid, native_touch_contacts, native_touch_hid_reports;
volatile int native_touch_error;
volatile int native_touch_last_x = -1, native_touch_last_y = -1;
// Latest finger set for the HID digitizer source (see NativeHidInput); sequence is odd while being written.
volatile uint32_t native_touch_seq;
volatile uint32_t native_touch_count;
volatile int native_touch_xs[TOUCH_SLOTS], native_touch_ys[TOUCH_SLOTS], native_touch_ids[TOUCH_SLOTS];
// Finished strokes as published: a ring of {start ms, duration ms, first x, first y, last x, last y, frames} in published units,
// and the extent every published contact reached {min x, max x, min y, max y}. Read by kits/sheng BootLog.c.
volatile int32_t native_touch_strokes[16][7];
volatile uint32_t native_touch_stroke_count;
volatile int32_t native_touch_extent[4] = {0x7fffffff, -1, 0x7fffffff, -1};
// Counters the reference Novatek core filled; BootLog.c reads them, the S3910 path leaves them zero.
volatile uint32_t native_touch_jitter[3];
volatile uint32_t native_touch_hold[14];
volatile uint32_t native_swipe_stats[16];
// [0] 0 not armed, 1 armed, 2 attach failed, [1] interrupts, [2] spurious, [3] attach status
volatile uint32_t native_touch_irq_stats[4];
// S3910 loop: [0] reads, [1] contact reports, [2] other reports, [3] restarts recovered, [4] transport/protocol failures,
// [5] last failure code, [6] ATTN wait ms at start, [7] reported maxima x << 16 | y
volatile uint32_t native_touch_s3910[8];
}

// x, y, width, height, panel width, panel height of the display window (all zero: the whole panel), set by the kernel at boot.
extern "C" uint32_t aston_display_window[6];

namespace {
struct Region {OSSharedPtr<IOMemoryMap> keep; uintptr_t va = 0;};

bool mapRegion(uint64_t phys, uint64_t length, Region &region) {
    IODeviceMemory *memory = IODeviceMemory::withRange(phys, length);
    if (!memory) return false;
    region.keep = OSSharedPtr<IOMemoryMap>(memory->map(kIOMapAnywhere | kIOMapInhibitCache), OSNoRetain);
    memory->release();
    region.va = region.keep ? static_cast<uintptr_t>(region.keep->getVirtualAddress()) : 0;
    return region.va != 0;
}
uint32_t rd32(uintptr_t base, uint32_t reg) {return *reinterpret_cast<volatile uint32_t *>(base + reg);}
void wr32(uintptr_t base, uint32_t reg, uint32_t value) {
    *reinterpret_cast<volatile uint32_t *>(base + reg) = value;
    __asm__ volatile("dsb sy" ::: "memory");
}

// The serial engine's DMA master reads and writes two 64 KiB buffers through the same pass-through mapping the UFS driver uses.
// Caches are maintained explicitly.
constexpr size_t kDmaBytes = 64 * 1024;
// One S3910 packet: at most S3910_PAYLOAD_MAX + 7 bytes read (v1 body with its trailer) or S3910_PAYLOAD_MAX + 6 written.
constexpr size_t kBufBytes = 1024;
void cacheRange(void *p, size_t len, int op) {   // 0 clean, 1 clean+invalidate, 2 invalidate
    uint64_t ctr;
    __asm__ volatile("mrs %0, ctr_el0" : "=r"(ctr));
    size_t line = 4u << ((ctr >> 16) & 15);
    uintptr_t a = reinterpret_cast<uintptr_t>(p) & ~(line - 1), end = reinterpret_cast<uintptr_t>(p) + len;
    for (; a < end; a += line) {
        if (op == 0) __asm__ volatile("dc cvac, %0" :: "r"(a) : "memory");
        else if (op == 1) __asm__ volatile("dc civac, %0" :: "r"(a) : "memory");
        else __asm__ volatile("dc ivac, %0" :: "r"(a) : "memory");
    }
    __asm__ volatile("dsb sy" ::: "memory");
}
void dmaClean(void *, void *p, size_t len) {cacheRange(p, len, 0);}
void dmaCleanInval(void *, void *p, size_t len) {cacheRange(p, len, 1);}
void dmaInval(void *, void *p, size_t len) {cacheRange(p, len, 2);}
uint32_t smmuRd(void *ctx, unsigned o) {return rd32(reinterpret_cast<uintptr_t>(ctx), o);}
void smmuWr(void *ctx, unsigned o, uint32_t v) {wr32(reinterpret_cast<uintptr_t>(ctx), o, v);}
int smmuErrorCode(const char *e) {
    static const char *const names[] = {"SMMU AArch64 stage 1 unsupported", "DMA exceeds SMMU address width", "unsupported SMMU geometry",
        "conflicting stream mapping", "reserved context bank is not a bypass bank", "no free stream-match group",
        "SMMU bypass bank readback", "SMMU stream context readback", "SMMU stream mapping readback"};
    for (unsigned i = 0; i < sizeof names / sizeof *names; ++i) if (strcmp(e, names[i]) == 0) return static_cast<int>(i) + 1;
    return 99;
}

uint32_t ioRd(void *ctx, uint32_t reg) {return rd32(reinterpret_cast<uintptr_t>(ctx), reg);}
void ioWr(void *ctx, uint32_t reg, uint32_t value) {wr32(reinterpret_cast<uintptr_t>(ctx), reg, value);}
// Short status polls spin on the counter instead of blocking the thread (the reference board's measurement).
void ioDelayUs(void *, unsigned us) {
    if (us > 50) {IODelay(us); return;}
    uint64_t frequency = 0, start = 0, now = 0;
    __asm__ volatile("mrs %0, cntfrq_el0" : "=r"(frequency));
    __asm__ volatile("isb\n\tmrs %0, cntpct_el0" : "=r"(start));
    const uint64_t ticks = (frequency ? frequency : 19200000) * us / 1000000 + 1;
    do {__asm__ volatile("isb\n\tmrs %0, cntpct_el0" : "=r"(now));} while (now - start < ticks);
}

struct Session {
    Region gccLow, gccS4, gccHalt, gccVote, tlmmIrq, tlmmSpi, tlmmReset, tlmmAvdd, wrapper, se, smmu, rsc;
    IOBufferMemoryDescriptor *dmaMem;
    uint64_t dmaPhys;
    int smmuSlot, smmuBank, smmuErr;
    // Last six transfers (ring), for the diagnostic page.
    unsigned ringN;
    uint32_t ringLen[6];
    uint8_t ringTx[6][8], ringRx[6][8];
    int loopRc = 99;                  // engine loopback self-test (99 = not run)
    uint8_t loopRx[8];
    struct geni_spi spi;
    GeniI2c touchI2c;
    bool useGeni;
    int geniRc;
    uint32_t geniConfig;
    uint8_t *tx = nullptr, *rx = nullptr;
    struct s3910 tc;
    uint32_t vals[40];
    int lastRc = 0;
    uint32_t lastLen = 0, xIrq = 0, xGeni = 0, xTx = 0, xRx = 0;
    uint64_t levelHz[TB_DFS_LEVELS];
    unsigned level = 0, div = 0;
    uint64_t actualHz = 0;
    // Rail request: the resource address, the RSC DRV id, the result and the polls until the TCS was idle again.
    uint32_t vddAddr = 0, rscId = 0, railPolls = 0;
    int railRc = 99;
    uint32_t delayCounters = 0;
};

int busXfer(void *ctx, const uint8_t *tx, uint8_t *rx, size_t len) {
    Session *s = static_cast<Session *>(ctx);
    int rc = geni_spi_transfer(&s->spi, tx, rx, len, 0);
    unsigned i = s->ringN++ % 6;
    s->ringLen[i] = static_cast<uint32_t>(len);
    for (unsigned k = 0; k < 8; ++k) {
        s->ringTx[i][k] = (tx && k < len) ? tx[k] : 0;
        s->ringRx[i][k] = (rx && k < len && !rc) ? rx[k] : 0;
    }
    if (rc && !s->lastRc) {   // keep the engine state of the first failure, as read before the command was cancelled
        s->lastRc = rc;
        s->lastLen = static_cast<uint32_t>(len);
        s->xIrq = s->spi.snap_irq;
        s->xGeni = s->spi.snap_status;
        s->xTx = s->spi.snap_txfs;
        s->xRx = s->spi.snap_rxfs;
    }
    return rc;
}

// The S3910 bus: one full-duplex transfer per call with chip select held throughout. Reads clock out 0xff, as the vendor driver does.
int tcRead(void *ctx, uint8_t *buf, size_t len) {
    Session *s = static_cast<Session *>(ctx);
    if (!len || len > kBufBytes) return -90;
    memset(s->tx, 0xff, len);
    const int rc = busXfer(s, s->tx, s->rx, len);
    if (!rc) memcpy(buf, s->rx, len);
    return rc;
}
int tcWrite(void *ctx, const uint8_t *buf, size_t len) {
    Session *s = static_cast<Session *>(ctx);
    if (!len || len > kBufBytes) return -90;
    memcpy(s->tx, buf, len);
    return busXfer(s, s->tx, s->rx, len);
}
void tcSleep(void *, unsigned ms) {IOSleep(ms);}

void fail(unsigned step, int code) {
    if (!native_touch_error) {native_touch_step = step; native_touch_error = code ? code : -1;}
}

void rows(const Session &s);
void mark(const Session &s, unsigned step) {native_touch_step = step; rows(s);}

// snprintf returns the length it would have written, so a running offset must be clamped before the next append.
struct Out {
    char *p; size_t cap, n;
    void add(const char *fmt, unsigned a = 0, unsigned b = 0) {
        if (n + 1 >= cap) return;
        int w = snprintf(p + n, cap - n, fmt, a, b);
        if (w < 0) return;
        n = (n + static_cast<size_t>(w) >= cap) ? cap - 1 : n + static_cast<size_t>(w);
    }
    void hex(uint8_t v) {add("%02x", v);}
};

void traceRows(const Session &s) {
    Out l = {native_touch_trace[0], sizeof native_touch_trace[0], 0};
    l.p[0] = 0;
    l.add("TCH loop rc%d rx", static_cast<unsigned>(s.loopRc));
    for (unsigned k = 0; k < 8; ++k) l.hex(s.loopRx[k]);
    l.add(" reads%u reports%u", native_touch_s3910[0], native_touch_s3910[1]);
    l.add(" other%u restart%u", native_touch_s3910[2], native_touch_s3910[3]);
    l.add(" fail%u last%d", native_touch_s3910[4], native_touch_s3910[5]);
    for (unsigned r = 0; r < 2; ++r) {
        Out o = {native_touch_trace[1 + r], sizeof native_touch_trace[1 + r], 0};
        o.p[0] = 0;
        o.add("TCH last");
        for (unsigned j = 0; j < 2; ++j) {
            unsigned k = r * 2 + j;                       // last four, oldest first
            if (s.ringN < 4 && k >= s.ringN) break;
            unsigned seq = s.ringN >= 4 ? s.ringN - 4 + k : k;
            unsigned i = seq % 6;
            o.add(" #%u len%u tx", seq, s.ringLen[i]);
            for (unsigned q = 0; q < 8 && q < s.ringLen[i]; ++q) o.hex(s.ringTx[i][q]);
            o.add(" rx");
            for (unsigned q = 0; q < 8 && q < s.ringLen[i]; ++q) o.hex(s.ringRx[i][q]);
            o.add(" |");
        }
    }
    for (unsigned r = 3; r < 8; ++r) native_touch_trace[r][0] = 0;
}

void rows(const Session &s) {
    traceRows(s);
    const uint32_t *v = s.vals;
    snprintf(native_touch_rows[0], sizeof native_touch_rows[0],
        "TCH s%u/%u st%u e%d vote%08x h%08x %08x %08x %08x %08x gp%08x dfs%08x",
        native_touch_stage_done, native_touch_stage_req, native_touch_step, native_touch_error,
        v[0], v[1], v[2], v[3], v[4], v[5], v[6], v[7]);
    snprintf(native_touch_rows[1], sizeof native_touch_rows[1],
        "TCH p%08x %08x %08x %08x attn%08x rst%08x avdd%08x fw%08x if%08x L%u/%u %uHz",
        v[9], v[10], v[11], v[12], v[13], v[20], v[21], v[15], v[16], s.level, s.div, (unsigned)s.actualHz);
    snprintf(native_touch_rows[2], sizeof native_touch_rows[2],
        "TCH S3910 v%u m%u %ux%u wr%u rd%u %s %08x c%02x/%02x fr%u c%u %d,%d hid%u",
        s.tc.version, s.tc.mode, s.tc.max_x, s.tc.max_y, s.tc.max_write, s.tc.max_read, s.tc.stage ? s.tc.stage : "-",
        s.tc.detail, s.tc.command, s.tc.code, native_touch_frames, native_touch_contacts, native_touch_last_x, native_touch_last_y,
        native_touch_hid_reports);
    snprintf(native_touch_rows[3], sizeof native_touch_rows[3],
        "TCH xf rc%d n%u ev%08x gs%08x tx%08x rx%08x sm%d/%d/e%d pa%llx vdd%d a%05x drv%08x p%u dly%x",
        s.lastRc, s.lastLen, s.xIrq, s.xGeni, s.xTx, s.xRx, s.smmuSlot, s.smmuBank, s.smmuErr, (unsigned long long)s.dmaPhys,
        s.railRc, s.vddAddr, s.rscId, s.railPolls, s.delayCounters);
}

struct Stroke {int id, x0, y0, x1, y1, frames; uint64_t t0;};
Stroke strokes[TOUCH_SLOTS];
unsigned strokeCount;
uint32_t touchMs() {
    uint64_t f = 0; __asm__ volatile("mrs %0, cntfrq_el0" : "=r"(f));
    return (uint32_t)(mach_absolute_time() / ((f ? f : 19200000) / 1000));
}
void trackStrokes(unsigned count, const int *ids, const int *xs, const int *ys) {
    const uint32_t now = touchMs();
    for (unsigned i = 0; i < count; ++i) {
        if (xs[i] < native_touch_extent[0]) native_touch_extent[0] = xs[i];
        if (xs[i] > native_touch_extent[1]) native_touch_extent[1] = xs[i];
        if (ys[i] < native_touch_extent[2]) native_touch_extent[2] = ys[i];
        if (ys[i] > native_touch_extent[3]) native_touch_extent[3] = ys[i];
        unsigned k = 0;
        while (k < strokeCount && strokes[k].id != ids[i]) ++k;
        if (k == strokeCount) {
            if (strokeCount == TOUCH_SLOTS) continue;
            strokes[strokeCount++] = {ids[i], xs[i], ys[i], xs[i], ys[i], 0, now};
        }
        strokes[k].x1 = xs[i]; strokes[k].y1 = ys[i]; ++strokes[k].frames;
    }
    for (unsigned k = 0; k < strokeCount;) {
        bool live = false;
        for (unsigned i = 0; i < count && !live; ++i) live = ids[i] == strokes[k].id;
        if (live) {++k; continue;}
        volatile int32_t *r = native_touch_strokes[native_touch_stroke_count & 15];
        r[0] = (int32_t)(uint32_t)strokes[k].t0; r[1] = (int32_t)(now - (uint32_t)strokes[k].t0);
        r[2] = strokes[k].x0; r[3] = strokes[k].y0; r[4] = strokes[k].x1; r[5] = strokes[k].y1; r[6] = strokes[k].frames;
        native_touch_stroke_count = native_touch_stroke_count + 1;
        strokes[k] = strokes[--strokeCount];
    }
}

// Whoever consumes the finger set (NativeHidInput) registers a function here; it is called from the thread that published, after the
// seqlock closes.
static void (*gTouchSink)(void *);
static void *gTouchSinkContext;
unsigned gFlip;
// Publishes the active contacts of one S3910 frame. S3910.c normalises each axis to 0..32767 over the controller's own maxima; X is
// the panel's short axis, which is also the framebuffer's width (1264 x 2780 portrait), so no rotation is needed. The values are
// rescaled to the axis maxima ShengHidInput normalises against (TB_HID_X_MAX x TB_HID_Y_MAX). Contact IDs 0..9 become 1..10.
void publish(const struct s3910_frame &frame) {
    int ids[TOUCH_SLOTS], xs[TOUCH_SLOTS], ys[TOUCH_SLOTS];
    unsigned count = 0;
    for (unsigned id = 0; id < S3910_CONTACTS && count < TOUCH_SLOTS; ++id) {
        const struct s3910_contact &c = frame.contact[id];
        if (!c.active) continue;
        int x = c.x, y = c.y;
        if (gFlip & 4) {const int t = x; x = y; y = t;}
        if (gFlip & 1) x = 32767 - x;
        if (gFlip & 2) y = 32767 - y;
        if (aston_display_window[2]) {   // aston-display=1: iOS sees a window of the panel
            x = tb_window_axis(x, aston_display_window[4], aston_display_window[0], aston_display_window[2]);
            y = tb_window_axis(y, aston_display_window[5], aston_display_window[1], aston_display_window[3]);
        }
        ids[count] = static_cast<int>(id) + 1;
        xs[count] = static_cast<int>((int64_t)x * (TB_HID_X_MAX - 1) / 32767);
        ys[count] = static_cast<int>((int64_t)y * (TB_HID_Y_MAX - 1) / 32767);
        ++count;
    }
    trackStrokes(count, ids, xs, ys);
    native_touch_seq = native_touch_seq + 1;
    __asm__ volatile("dmb ish" ::: "memory");
    native_touch_count = count;
    for (unsigned i = 0; i < count; ++i) {native_touch_xs[i] = xs[i]; native_touch_ys[i] = ys[i]; native_touch_ids[i] = ids[i];}
    __asm__ volatile("dmb ish" ::: "memory");
    native_touch_seq = native_touch_seq + 1;
    native_touch_contacts = count;
    if (count) {native_touch_last_x = xs[0]; native_touch_last_y = ys[0];}
    if (void (*sink)(void *) = __atomic_load_n(&gTouchSink, __ATOMIC_ACQUIRE)) sink(gTouchSinkContext);
}
// Lifts every contact (transport failure, controller restart): the HID layer sends tip-up for each identifier that vanished.
void releaseAll() {
    struct s3910_frame none;
    memset(&none, 0, sizeof none);
    publish(none);
}

bool snapshot(Session &s) {
    mark(s, 1);
    if (!mapRegion(TB_GCC_BASE + 0x0000, 0x1000, s.gccLow) || !mapRegion(TB_GCC_BASE + 0x18000, 0x1000, s.gccS4) ||
        !mapRegion(TB_GCC_BASE + 0x23000, 0x1000, s.gccHalt) || !mapRegion(TB_GCC_BASE + 0x52000, 0x1000, s.gccVote) ||
        !mapRegion(TB_TLMM_BASE + tb_tlmm_ctl(TB_GPIO_IRQ), 0x1000, s.tlmmIrq) ||
        !mapRegion(TB_TLMM_BASE + tb_tlmm_ctl(TB_GPIO_RESET), 0x1000, s.tlmmReset) ||
        !mapRegion(TB_TLMM_BASE + tb_tlmm_ctl(TB_GPIO_AVDD), 0x1000, s.tlmmAvdd) ||
        !mapRegion(TB_TLMM_BASE + tb_tlmm_ctl(TB_GPIO_SPI_MISO), 4 * TB_GPIO_STRIDE, s.tlmmSpi)) {
        fail(1, -12);
        return false;
    }
    uint32_t *v = s.vals;
    v[0] = rd32(s.gccVote.va, TB_GCC_VOTE_ENABLE & 0xfff);
    v[1] = rd32(s.gccHalt.va, TB_HALT_M_AHB & 0xfff);
    v[2] = rd32(s.gccHalt.va, TB_HALT_S_AHB & 0xfff);
    v[3] = rd32(s.gccHalt.va, TB_HALT_CORE & 0xfff);
    v[4] = rd32(s.gccHalt.va, TB_HALT_CORE_2X & 0xfff);
    v[5] = rd32(s.gccS4.va, TB_HALT_S4 & 0xfff);
    v[6] = rd32(s.gccLow.va, TB_GCC_GPLL0_MODE);
    v[7] = rd32(s.gccS4.va, (TB_S4_RCG + TB_RCG_DFSR_CMD) & 0xfff);
    v[8] = rd32(s.gccS4.va, (TB_S4_RCG + TB_RCG_CFG) & 0xfff);
    for (unsigned l = 0; l < TB_DFS_LEVELS; ++l) {
        uint32_t cfg = rd32(s.gccS4.va, (TB_S4_RCG + TB_RCG_PERF_CFG(l)) & 0xfff);
        uint32_t m = rd32(s.gccS4.va, (TB_S4_RCG + TB_RCG_PERF_M(l)) & 0xfff);
        uint32_t n = rd32(s.gccS4.va, (TB_S4_RCG + TB_RCG_PERF_N(l)) & 0xfff);
        s.levelHz[l] = tb_dfs_level_hz(cfg, m, n);
        if (l < 4) s.vals[24 + l] = cfg;
    }
    for (unsigned i = 0; i < 4; ++i) v[9 + i] = rd32(s.tlmmSpi.va, i * TB_GPIO_STRIDE);
    v[13] = rd32(s.tlmmIrq.va, 4) | rd32(s.tlmmIrq.va, 0) << 8;      // ATTN level, then its CFG
    v[20] = rd32(s.tlmmReset.va, 4) | rd32(s.tlmmReset.va, 0) << 8;  // RESET IN_OUT (bit 0 in, bit 1 out), then its CFG
    v[21] = rd32(s.tlmmAvdd.va, 4) | rd32(s.tlmmAvdd.va, 0) << 8;    // AVDD enable
    return true;
}

bool enableQupClock(Session &s) {
    mark(s, 2);
    // GPLL0 feeds the DFS levels; vote for it (a shared vote, not an exclusive enable) and wait for lock.
    wr32(s.gccVote.va, TB_GCC_GPLL0_ENABLE & 0xfff, rd32(s.gccVote.va, TB_GCC_GPLL0_ENABLE & 0xfff) | 1u);
    for (unsigned i = 0; i < 10000 && !(rd32(s.gccLow.va, TB_GCC_GPLL0_MODE) & (1u << 31)); ++i) IODelay(10);
    s.vals[6] = rd32(s.gccLow.va, TB_GCC_GPLL0_MODE);
    wr32(s.gccVote.va, TB_GCC_VOTE_ENABLE & 0xfff, rd32(s.gccVote.va, TB_GCC_VOTE_ENABLE & 0xfff) | TB_VOTE_ALL);
    // Branches with hardware clock gating (bit 1) show CLK_OFF while idle and wake on access, so only a branch without that bit must
    // have CLK_OFF clear.
    auto running = [](uint32_t cbcr) {return !(cbcr & TB_CBCR_CLK_OFF) || (cbcr & 2u);};
    bool ok = false;
    for (unsigned i = 0; i < 2000 && !ok; ++i) {
        ok = running(rd32(s.gccHalt.va, TB_HALT_M_AHB & 0xfff)) && running(rd32(s.gccHalt.va, TB_HALT_S_AHB & 0xfff)) &&
             !(rd32(s.gccHalt.va, TB_HALT_CORE & 0xfff) & TB_CBCR_CLK_OFF) &&
             !(rd32(s.gccHalt.va, TB_HALT_CORE_2X & 0xfff) & TB_CBCR_CLK_OFF) &&
             !(rd32(s.gccS4.va, TB_HALT_S4 & 0xfff) & TB_CBCR_CLK_OFF);
        if (!ok) IODelay(10);
    }
    s.vals[0] = rd32(s.gccVote.va, TB_GCC_VOTE_ENABLE & 0xfff);
    s.vals[1] = rd32(s.gccHalt.va, TB_HALT_M_AHB & 0xfff);
    s.vals[2] = rd32(s.gccHalt.va, TB_HALT_S_AHB & 0xfff);
    s.vals[3] = rd32(s.gccHalt.va, TB_HALT_CORE & 0xfff);
    s.vals[4] = rd32(s.gccHalt.va, TB_HALT_CORE_2X & 0xfff);
    s.vals[5] = rd32(s.gccS4.va, TB_HALT_S4 & 0xfff);
    return ok;   // never touch the engine without running clocks
}

bool enable(Session &s) {
    if (!enableQupClock(s)) {fail(2, -110); return false;}
    const uint32_t cfg = tb_pin_cfg(TB_FUNC_QUP1_SE4, TB_DRIVE_6MA);
    for (unsigned i = 0; i < 4; ++i) wr32(s.tlmmSpi.va, i * TB_GPIO_STRIDE, cfg);
    for (unsigned i = 0; i < 4; ++i) s.vals[9 + i] = rd32(s.tlmmSpi.va, i * TB_GPIO_STRIDE);
    mark(s, 3);   // the next accesses touch the engine: if the page freezes here, the engine access hung
    if (!mapRegion(TB_QUP_WRAPPER_BASE, 0x2000, s.wrapper) || !mapRegion(TB_SE_BASE, TB_SE_SIZE, s.se)) {fail(3, -12); return false;}
    s.spi.se = (struct geni_io){reinterpret_cast<void *>(s.se.va), ioRd, ioWr, ioDelayUs};
    s.spi.wrapper = (struct geni_io){reinterpret_cast<void *>(s.wrapper.va), ioRd, ioWr, ioDelayUs};
    mark(s, 31);   // first engine register read
    int r = geni_spi_read_info(&s.spi);
    s.vals[14] = s.spi.info.qup_hw_version;
    s.vals[15] = s.spi.info.fw_revision;
    s.vals[16] = s.spi.info.if_disable;
    s.vals[17] = s.spi.info.hw_param0;
    if (r) {fail(3, r); return false;}
    return true;
}

bool prepareDma(Session &s) {
    mark(s, 41);
    s.dmaMem = IOBufferMemoryDescriptor::inTaskWithPhysicalMask(kernel_task, static_cast<IOOptionBits>(kIODirectionInOut) | static_cast<IOOptionBits>(kIOMemoryPhysicallyContiguous),
                                                               2 * kDmaBytes, 0xfffffff000ULL);
    if (!s.dmaMem || s.dmaMem->prepare() != kIOReturnSuccess) {fail(41, -12); return false;}
    mark(s, 42);
    addr64_t seg_len = 0;
    s.dmaPhys = s.dmaMem->getPhysicalSegment(0, &seg_len);
    uint8_t *virt = static_cast<uint8_t *>(s.dmaMem->getBytesNoCopy());
    if (!virt || !s.dmaPhys || seg_len < 2 * kDmaBytes) {fail(42, -14); return false;}
    // Cached allocation (an uncached mapping of RAM above 4 GiB panics in phystokv_range), kept coherent by cache maintenance.
    memset(virt, 0, 2 * kDmaBytes);
    cacheRange(virt, 2 * kDmaBytes, 1);
    if (!mapRegion(TB_APPS_SMMU_BASE, TB_APPS_SMMU_SIZE, s.smmu)) {fail(43, -12); return false;}
    mark(s, 43);
    AppsSmmuLock smmuGuard;
    if (!smmuGuard.ready()) {fail(43, -12); return false;}
    struct smmu_io io = {reinterpret_cast<void *>(s.smmu.va), smmuRd, smmuWr};
    struct smmu_plan plan = smmu_plan_bypass(&io, TB_QUP_SMMU_SID, s.dmaPhys, 2 * kDmaBytes);
    s.smmuSlot = static_cast<int>(plan.slot); s.smmuBank = static_cast<int>(plan.bank);
    if (plan.error) {s.smmuErr = smmuErrorCode(plan.error); fail(43, -100 - s.smmuErr); return false;}
    const char *e = smmu_configure_bypass(&io, &plan, TB_QUP_SMMU_SID);
    if (e) {s.smmuErr = smmuErrorCode(e); fail(44, -100 - s.smmuErr); return false;}
    s.spi.use_dma = 1;
    s.spi.dma.ctx = nullptr;
    s.spi.dma.clean = dmaClean;
    s.spi.dma.clean_inval = dmaCleanInval;
    s.spi.dma.inval = dmaInval;
    s.spi.dma.tx_virt = virt;
    s.spi.dma.rx_virt = virt + kDmaBytes;
    s.spi.dma.tx_phys = s.dmaPhys;
    s.spi.dma.rx_phys = s.dmaPhys + kDmaBytes;
    s.spi.dma.size = kDmaBytes;
    return true;
}

bool openBus(Session &s) {
    mark(s, 4);
    s.spi.poll_limit = 400000;
    s.spi.poll_only = 2;             // keep the top-level IRQ enable: the status registers must stay visible to the poll
    // On SM8550 the firmware leaves FIFO_IF_DISABLE set, so the SE DMA engine is the host-visible path (reference board v53-v55).
    if (s.spi.info.fifo_disabled && !prepareDma(s)) return false;
    int r = geni_spi_init(&s.spi);
    if (r) {fail(4, r); return false;}
    return true;
}

bool configureClock(Session &s, unsigned hz) {
    struct tb_clock_choice choice = {};
    if (tb_choose_clock(s.levelHz, TB_DFS_LEVELS, s.spi.oversampling, hz, &choice)) {fail(5, -22); return false;}
    s.level = choice.level;
    s.div = choice.div;
    s.actualHz = choice.actual_hz;
    int r = geni_spi_set_clock(&s.spi, hz, static_cast<unsigned>(choice.sclk_hz), choice.level);
    if (r) {fail(5, r); return false;}
    r = geni_spi_setup(&s.spi, TB_SPI_MODE, 0);
    if (r) {fail(5, r); return false;}
    unsigned delay = 0;
    if (PE_parse_boot_argn("sheng-touch-delay", &delay, sizeof delay)) ioWr(s.spi.se.ctx, TB_SPI_DELAY_COUNTERS, delay & 0xfffff);
    s.delayCounters = ioRd(s.spi.se.ctx, TB_SPI_DELAY_COUNTERS);
    return true;
}

// ---- power: the vdd rail through RPMh, AVDD and reset through TLMM ----
// One active request of three VRM commands (voltage, mode, enable) in TCS 2 of the apps RSC DRV 2. The TCS must be idle and unused;
// completion is read from its status register (1 = idle), so the shared RSC interrupt stays as AdspProbe left it.
int railOn(Session &s) {
    uint8_t *db = static_cast<uint8_t *>(IOMallocData(TB_CMD_DB_SIZE));
    if (!db) return -12;
    Region window;
    if (!mapRegion(TB_CMD_DB, TB_CMD_DB_SIZE, window)) {IOFreeData(db, TB_CMD_DB_SIZE); return -12;}
    for (uint32_t i = 0; i < TB_CMD_DB_SIZE; i += 4) {const uint32_t w = rd32(window.va, i); memcpy(db + i, &w, 4);}
    window.keep.reset();
    QcomRpmhResource vdd = {};
    const int found = qcom_cmd_db_find(db, TB_CMD_DB_SIZE, TB_VDD_RESOURCE, &vdd);
    IOFreeData(db, TB_CMD_DB_SIZE);
    if (found) return -2;
    s.vddAddr = vdd.address;
    if (!mapRegion(TB_RSC_DRV2, 0x10000, s.rsc)) return -12;
    s.rscId = rd32(s.rsc.va, 0);
    const QcomRscLayout layout = qcom_rsc_layout(s.rscId);
    const uint32_t tcs = TB_RSC_TCS + layout.tcs_stride * TB_RSC_TOUCH_TCS;
    AppsSmmuLock owner;   // the slider, microphone and memory votes use TCS 2 too
    if (!owner.ready()) return -16;
    if (!rd32(s.rsc.va, tcs + layout.status) || rd32(s.rsc.va, tcs + layout.control) || rd32(s.rsc.va, tcs + layout.cmd_enable))
        return -16;   // in use: never take another owner's TCS
    const uint32_t addresses[3] = {vdd.address + TB_VRM_VOLTAGE, vdd.address + TB_VRM_MODE, vdd.address + TB_VRM_ENABLE};
    const uint32_t values[3] = {TB_VDD_MV, TB_VRM_MODE_HPM, 1};
    QcomRpmhWrite writes[16];
    const unsigned n = qcom_rpmh_active_request(&layout, TB_RSC_TOUCH_TCS, addresses, values, 3, writes, 16);
    if (!n) return -22;
    for (unsigned i = 0; i < n; ++i) wr32(s.rsc.va, TB_RSC_TCS + writes[i].offset, writes[i].value);
    IODelay(100);
    bool idle = false;
    for (unsigned i = 0; i < 1000 && !idle; ++i) {
        idle = rd32(s.rsc.va, tcs + layout.status) != 0;
        s.railPolls = i;
        if (!idle) IODelay(100);
    }
    const unsigned m = qcom_rpmh_finish(&layout, TB_RSC_TOUCH_TCS, writes, 16);
    for (unsigned i = 0; i < m; ++i) wr32(s.rsc.va, TB_RSC_TCS + writes[i].offset, writes[i].value);
    return idle ? 0 : -110;
}

void pinOut(const Region &pin, unsigned high) {
    wr32(pin.va, 4, high ? 2u : 0u);                       // IN_OUT bit 1 first, so the pin never glitches
    wr32(pin.va, 0, tb_gpio_cfg(0, TB_DRIVE_8MA, 1));      // GPIO function, no pull, output
}

// The vendor sequence (synaptics_tcm hbp power and reset): vdd, AVDD high, 200 ms, reset low 10 ms, reset high, 80 ms.
bool powerUp(Session &s) {
    mark(s, 6);
    wr32(s.tlmmIrq.va, 0, tb_gpio_cfg(3, TB_DRIVE_8MA, 0));   // ATTN: GPIO input with a pull-up (ts_int_active)
    pinOut(s.tlmmReset, 0);                                     // hold the controller in reset while its supplies come up
    unsigned rail = 1;
    PE_parse_boot_argn("sheng-touch-rail", &rail, sizeof rail);
    s.railRc = rail ? railOn(s) : 0;
    if (s.railRc) {fail(6, s.railRc); return false;}
    pinOut(s.tlmmAvdd, 1);
    IOSleep(TB_POWER_DELAY_MS);
    IOSleep(TB_RESET_ACTIVE_MS);
    pinOut(s.tlmmReset, 1);
    IOSleep(TB_RESET_DELAY_MS);
    s.vals[13] = rd32(s.tlmmIrq.va, 4) | rd32(s.tlmmIrq.va, 0) << 8;
    s.vals[20] = rd32(s.tlmmReset.va, 4) | rd32(s.tlmmReset.va, 0) << 8;
    s.vals[21] = rd32(s.tlmmAvdd.va, 4) | rd32(s.tlmmAvdd.va, 0) << 8;
    // After reset the controller asserts ATTN with its identify report.
    unsigned waited = 0;
    while ((rd32(s.tlmmIrq.va, 4) & 1) && waited < 1000) {IOSleep(5); waited += 5;}
    native_touch_s3910[6] = waited;
    return true;
}

// Identify the controller and select LBP contact reports; one controller reset and a second attempt on failure.
bool startController(Session &s) {
    for (unsigned attempt = 0; attempt < 2; ++attempt) {
        mark(s, 7);
        s.tc.bus = (struct s3910_bus){&s, tcRead, tcWrite, tcSleep};
        const int rc = s3910_start(&s.tc);
        native_touch_s3910[7] = (uint32_t)s.tc.max_x << 16 | s.tc.max_y;
        if (!rc) return true;
        native_touch_s3910[5] = (uint32_t)rc;
        if (attempt) {fail(7, rc); return false;}
        pinOut(s.tlmmReset, 0);
        IOSleep(TB_RESET_ACTIVE_MS);
        pinOut(s.tlmmReset, 1);
        IOSleep(TB_RESET_DELAY_MS);
    }
    return false;
}

// ---- salami (OnePlus 11): Synaptics S3908, TouchComm v1 over I2C ------------------------------------------------------------------
// Wiring (degdag/tcmkbd hardware map, README "What carries over"): I2C address 0x4B on gpio44 SDA / gpio45 SCL, the pins of QUP1 SE4
// used here as plain GPIOs by default; reset gpio24, ATTN gpio25, AVDD gpio10, VCC ldob4 - the same
// pins and rails as the S3910 path, so powerUp() and armTouchIrq() are shared. The command order and the report layout follow
// hangkiki/hackios-xnu-kernel xnu/files/bsd/dev/martini_synaptics.c (OnePlus 9RT, the same S3908 on I2C 0x4B, APSL 2.0), measured on
// that phone: exit deep sleep, the vendor touch report configuration, enable report 0x11; a touch report is a 31-byte gesture block
// followed by 5 bytes per object (index | class << 4, x, y). This is an independent implementation against those facts.
// Selected with sheng-touch-chip=3908 together with sheng-touch=4. sheng-touch-geni=1 tries the FIFO transport.
unsigned gChip;
constexpr uint8_t kTcmAddress = 0x4b;
constexpr unsigned kTcmPayload = 512;
struct Tcm {
    uint8_t code = 0;
    uint16_t length = 0;
    uint8_t payload[kTcmPayload];
    uint16_t maxX = 0, maxY = 0, configSize = 0;
    int rcSleep = 99, rcInfo = 99, rcConfig = 99, rcEnable = 99;
    uint8_t identify = 0, mode = 0;
};
Tcm gTcm;

uintptr_t i2cPin(const Session &s, unsigned gpio) {return s.tlmmSpi.va + (gpio - TB_GPIO_SPI_MISO) * TB_GPIO_STRIDE;}
// Open drain by hand: a released line is a GPIO input with the pull-up (cfg 3), a driven one an output at 0 (IN_OUT written first).
void i2cLine(uintptr_t pin, bool high) {
    if (!high) wr32(pin, 4, 0);
    wr32(pin, 0, high ? 3u : (3u | 1u << 9));
}
bool i2cLevel(uintptr_t pin) {return rd32(pin, 4) & 1;}
// The half-period's delay: 3 us brought the S3908 up (about 50 kHz with the register writes); a 64-byte report then took about 10 ms of
// a busy CPU, and at the controller's 190 reports a second the touch thread held a whole core while a finger was down (diag 2026-12-04).
// Reports are read at 1 us (sheng-touch-us sets it, 1..10); a transfer that fails at the short delay goes back to 3 us (TouchPacing.h).
unsigned gI2cUs = 3;
bool gSmooth;              // sheng-touch-smooth (default 1): TouchPacing.h; 0 = 8 ms polls, whole 64-byte reads, every report, 3 us for good
touch_clock gClock;
unsigned gReportLength;    // the last touch report's payload length
extern "C" {
// Since boot: reports read, movements dropped for a newer one, clock drops, clock retries, longest and total read time (us), longest wait
// from the interrupt to the read (us), bus half-period now (us). native_touch_pace_gap: time between delivered frames while a finger
// is down, <4, <7, <12, <20, <50, longer (ms).
volatile uint32_t native_touch_pace[8], native_touch_pace_gap[6];
}
void i2cDelay() {ioDelayUs(nullptr, gI2cUs);}
bool i2cClockHigh(uintptr_t scl) {
    i2cLine(scl, true);
    for (unsigned i = 0; i < 4000; ++i) {if (i2cLevel(scl)) return true; ioDelayUs(nullptr, 5);}   // clock stretching, 20 ms
    return false;
}
bool i2cStart(uintptr_t sda, uintptr_t scl) {
    i2cLine(sda, true);
    if (!i2cClockHigh(scl)) return false;
    i2cDelay();
    if (!i2cLevel(sda)) {                                   // a slave holds SDA: clock it out (bus recovery), then retry once
        for (unsigned k = 0; k < 9 && !i2cLevel(sda); ++k) {i2cLine(scl, false); i2cDelay(); i2cClockHigh(scl); i2cDelay();}
        if (!i2cLevel(sda)) return false;
    }
    i2cLine(sda, false); i2cDelay();
    i2cLine(scl, false); i2cDelay();
    return true;
}
void i2cStop(uintptr_t sda, uintptr_t scl) {
    i2cLine(sda, false); i2cDelay();
    i2cClockHigh(scl); i2cDelay();
    i2cLine(sda, true); i2cDelay();
}
bool i2cSend(uintptr_t sda, uintptr_t scl, uint8_t byte) {
    for (int bit = 7; bit >= 0; --bit) {
        i2cLine(sda, (byte >> bit) & 1); i2cDelay();
        if (!i2cClockHigh(scl)) return false;
        i2cDelay(); i2cLine(scl, false); i2cDelay();
    }
    i2cLine(sda, true); i2cDelay();
    if (!i2cClockHigh(scl)) return false;
    const bool ack = !i2cLevel(sda);
    i2cDelay(); i2cLine(scl, false); i2cDelay();
    return ack;
}
bool i2cReceive(uintptr_t sda, uintptr_t scl, uint8_t *byte, bool ack) {
    uint8_t value = 0;
    i2cLine(sda, true);
    for (unsigned bit = 0; bit < 8; ++bit) {
        if (!i2cClockHigh(scl)) return false;
        value = static_cast<uint8_t>(value << 1 | (i2cLevel(sda) ? 1 : 0));
        i2cDelay(); i2cLine(scl, false); i2cDelay();
    }
    i2cLine(sda, !ack); i2cDelay();
    if (!i2cClockHigh(scl)) return false;
    i2cDelay(); i2cLine(scl, false); i2cDelay();
    i2cLine(sda, true);
    *byte = value;
    return true;
}
void i2cRing(Session &s, bool read, const uint8_t *data, size_t len, int rc) {
    unsigned i = s.ringN++ % 6;
    s.ringLen[i] = static_cast<uint32_t>(len) | (read ? 0x8000u : 0);
    for (unsigned k = 0; k < 8; ++k) {s.ringTx[i][k] = (!read && k < len) ? data[k] : 0; s.ringRx[i][k] = (read && k < len && !rc) ? data[k] : 0;}
    if (rc && !s.lastRc) {s.lastRc = rc; s.lastLen = static_cast<uint32_t>(len);}
}

bool setupTouchGeni(Session &s) {
    if (!enableQupClock(s)) {s.geniRc = -110; return false;}
    if (!mapRegion(TB_SE_BASE, TB_SE_SIZE, s.se)) {s.geniRc = -12; return false;}
    const uintptr_t se = s.se.va;
    const uint32_t clock = rd32(se, GENI_CLK_CFG);
    const uint32_t proto = (rd32(se, GENI_FW_REVISION) >> 8) & 0xffu;
    s.geniConfig = (proto << 24) | (clock & 0xffffffu);
    if (proto != GENI_PROTO_I2C || (rd32(se, GENI_IF_DISABLE) & 1u) || (rd32(se, GENI_STATUS) & 1u)) {
        s.geniRc = -19;
        return false;
    }
    if (!(clock & 1u) || !rd32(se, GENI_SCL_COUNTERS)) {
        unsigned level = 0;
        while (level < TB_DFS_LEVELS && s.levelHz[level] != 19200000u) ++level;
        if (level == TB_DFS_LEVELS) {s.geniRc = -22; return false;}
        // Same 19.2 MHz source and 400 kHz timing as the salami audio I2C engines.
        wr32(se, 0x28, rd32(se, 0x28) | 0x7fu);
        wr32(se, 0xe30, rd32(se, 0xe30) | 0xfu);
        wr32(se, 0x24, 0x7fu);
        wr32(se, 0x20, 1u);
        wr32(se, 0xe18, 0);
        wr32(se, 0x7c, level);
        wr32(se, GENI_CLK_CFG, 2u << 4 | 1u);
        wr32(se, GENI_SCL_COUNTERS, 5u << 20 | 11u << 10 | 22u);
    }
    const GeniIo io = {ioRd, ioWr, reinterpret_cast<void *>(se)};
    if (geni_i2c_prepare_stream(&s.touchI2c, &io, kTcmAddress, &s.geniConfig)) {
        s.geniRc = -19;
        return false;
    }
    // The salami DTB uses QUP1 SE4 lines 0 and 1, both with 2 mA drive and pull-up.
    const uint32_t cfg = tb_pin_cfg(TB_FUNC_QUP1_SE4, 0) | 3u;
    wr32(s.tlmmSpi.va, 0, cfg);
    wr32(s.tlmmSpi.va, TB_GPIO_STRIDE, cfg);
    s.useGeni = true;
    return true;
}

int touchGeniTransfer(Session &s, uint8_t *rx, const uint8_t *tx, uint32_t len) {
    GeniI2c &bus = s.touchI2c;
    const int started = rx ? geni_i2c_start_stream_read(&bus, rx, len) : geni_i2c_start_stream_write(&bus, tx, len);
    if (started) {s.geniRc = -5; return s.geniRc;}
    for (unsigned phase = 0; phase < 3; ++phase) {
        const uint32_t start = touchMs();
        const unsigned timeout = phase == 0 ? 50 : 5;
        do {
            const int result = geni_i2c_poll(&bus);
            if (result == GeniDone) return 0;
            if (result == GeniFailed) {
                s.geniRc = bus.error == GeniErrTimeout ? -110 : -5;
                return s.geniRc;
            }
            assert_wait_timeout((event_t)&bus, THREAD_UNINT, 100, NSEC_PER_USEC);
            thread_block(THREAD_CONTINUE_NULL);
        } while (touchMs() - start < timeout);
        geni_i2c_timeout(&bus);
    }
    s.geniRc = -110;
    return s.geniRc;
}

void touchGeniFallback(Session &s) {
    s.useGeni = false;
    i2cLine(i2cPin(s, TB_GPIO_SPI_MISO), true);
    i2cLine(i2cPin(s, TB_GPIO_SPI_MOSI), true);
    gI2cUs = 3;
}

// -6: no ACK for the address (nobody at 0x4B), -5: a later byte or the clock failed.
int i2cRead(Session &s, uint8_t *buf, size_t len) {
    if (s.useGeni) {
        const int rc = touchGeniTransfer(s, buf, nullptr, static_cast<uint32_t>(len));
        i2cRing(s, true, buf, len, rc);
        return rc;
    }
    const uintptr_t sda = i2cPin(s, TB_GPIO_SPI_MISO), scl = i2cPin(s, TB_GPIO_SPI_MOSI);
    int rc = 0;
    if (!i2cStart(sda, scl)) rc = -5;
    else if (!i2cSend(sda, scl, kTcmAddress << 1 | 1)) rc = -6;
    for (size_t i = 0; !rc && i < len; ++i) if (!i2cReceive(sda, scl, buf + i, i + 1 < len)) rc = -5;
    i2cStop(sda, scl);
    i2cRing(s, true, buf, len, rc);
    if (rc && gSmooth) {touch_clock_failed(&gClock, touchMs()); gI2cUs = gClock.us;}
    else if (rc && gI2cUs < 3) gI2cUs = 3;   // too fast for this bus: back to the slow clock for good
    return rc;
}
int i2cWrite(Session &s, const uint8_t *buf, size_t len) {
    if (s.useGeni) {
        const int rc = touchGeniTransfer(s, nullptr, buf, static_cast<uint32_t>(len));
        i2cRing(s, false, buf, len, rc);
        return rc;
    }
    const uintptr_t sda = i2cPin(s, TB_GPIO_SPI_MISO), scl = i2cPin(s, TB_GPIO_SPI_MOSI);
    int rc = 0;
    if (!i2cStart(sda, scl)) rc = -5;
    else if (!i2cSend(sda, scl, kTcmAddress << 1)) rc = -6;
    for (size_t i = 0; !rc && i < len; ++i) if (!i2cSend(sda, scl, buf[i])) rc = -5;
    i2cStop(sda, scl);
    i2cRing(s, false, buf, len, rc);
    return rc;
}

uint16_t tcmLe16(const uint8_t *p) {return static_cast<uint16_t>(p[0] | p[1] << 8);}
// One message: a 64-byte read holds the header (0xA5, code, length), the start of the payload and the 0x5A end; a longer payload is
// completed with continued reads, each starting 0xA5 0x03. Returns 0 with code 0 when the controller has nothing queued.
int tcmMessage(Session &s) {
    uint8_t chunk[64];
    gTcm.code = 0; gTcm.length = 0;
    const unsigned asked = gSmooth ? touch_read_size(gReportLength) : sizeof chunk;
    int rc = i2cRead(s, chunk, asked);
    if (rc) return rc;
    if (chunk[0] != 0xa5) return 0;
    gTcm.code = chunk[1];
    const unsigned length = tcmLe16(chunk + 2);
    if (length > kTcmPayload) {s.tc.stage = "length"; s.tc.detail = length; return -90;}
    gTcm.length = static_cast<uint16_t>(length);
    if (gTcm.code == 0x11) gReportLength = length;
    unsigned have = length < asked - 4 ? length : asked - 4;
    memcpy(gTcm.payload, chunk + 4, have);
    while (have < length) {
        uint8_t body[64];
        unsigned part = length - have;
        if (part > sizeof body - 3) part = sizeof body - 3;
        rc = i2cRead(s, body, part + 2);
        if (rc) return rc;
        if (body[0] != 0xa5 || body[1] != 0x03) {s.tc.stage = "continued"; s.tc.detail = tcmLe16(body); return -71;}
        memcpy(gTcm.payload + have, body + 2, part);
        have += part;
    }
    return 0;
}
// A command and its status answer (codes below 0x10); reports that arrive meanwhile are skipped. 0 = OK, else the status or an error.
int tcmCommand(Session &s, uint8_t command, const uint8_t *data, unsigned length) {
    uint8_t out[3 + 160];
    if (length > sizeof out - 3) return -90;
    out[0] = command; out[1] = static_cast<uint8_t>(length); out[2] = static_cast<uint8_t>(length >> 8);
    if (length) memcpy(out + 3, data, length);
    s.tc.command = command; s.tc.stage = "command";
    int rc = i2cWrite(s, out, 3 + length);
    if (rc) return rc;
    for (unsigned n = 0; n < 60; ++n) {
        IOSleep(5);
        rc = tcmMessage(s);
        if (rc) return rc;
        s.tc.code = gTcm.code;
        if (!gTcm.code || gTcm.code >= 0x10) continue;      // nothing yet, or a report
        return gTcm.code == 0x01 ? 0 : gTcm.code;
    }
    return -110;
}
bool startS3908(Session &s) {
    mark(s, 7);
    gTcm = Tcm{};
    s.tc.ready = 0;
    s.tc.version = 1;
    // After reset the controller queues its identify report (0x10): mode 1 is the application firmware.
    for (unsigned n = 0; n < 20; ++n) {
        const int rc = tcmMessage(s);
        if (rc == -6) {s.tc.stage = "no ACK at 0x4B"; native_touch_s3910[5] = static_cast<uint32_t>(rc); fail(7, rc); return false;}
        if (!rc && gTcm.code == 0x10) {gTcm.identify = 1; if (gTcm.length >= 2) gTcm.mode = gTcm.payload[1]; break;}
        IOSleep(10);
    }
    s.tc.mode = gTcm.mode;
    gTcm.rcSleep = tcmCommand(s, 0x2d, nullptr, 0);         // exit deep sleep
    IOSleep(50);
    gTcm.rcInfo = tcmCommand(s, 0x20, nullptr, 0);          // GET_APPLICATION_INFO: config size at 12, maxima at 32 and 34
    if (!gTcm.rcInfo && gTcm.length >= 36) {
        gTcm.configSize = tcmLe16(gTcm.payload + 12);
        gTcm.maxX = tcmLe16(gTcm.payload + 32);
        gTcm.maxY = tcmLe16(gTcm.payload + 34);
    }
    s.tc.max_x = gTcm.maxX; s.tc.max_y = gTcm.maxY;
    native_touch_s3910[7] = static_cast<uint32_t>(gTcm.maxX) << 16 | gTcm.maxY;
    // The vendor report layout (martini): gesture block, then per object index | class << 4, x, y. A firmware that refuses the
    // command keeps its own layout; the result is logged either way.
    static const uint8_t vendor[] = {0x10, 0x08, 0xc6, 0x30, 0xc7, 0xc0, 0x01, 0x06, 0x04, 0x07, 0x04, 0x08, 0x10, 0x09, 0x10, 0x03, 0x00};
    uint8_t config[128] = {};
    memcpy(config, vendor, sizeof vendor);
    unsigned size = gTcm.configSize && gTcm.configSize <= sizeof config ? gTcm.configSize : sizeof config;
    gTcm.rcConfig = tcmCommand(s, 0x26, config, size);
    IOSleep(80);
    const uint8_t touchReport = 0x11;
    gTcm.rcEnable = tcmCommand(s, 0x05, &touchReport, 1);
    s.tc.stage = "S3908 ready";
    s.tc.detail = static_cast<uint32_t>(gTcm.rcSleep & 0xff) << 24 | static_cast<uint32_t>(gTcm.rcInfo & 0xff) << 16 |
        static_cast<uint32_t>(gTcm.rcConfig & 0xff) << 8 | static_cast<uint32_t>(gTcm.rcEnable & 0xff);
    if (s.useGeni && (s.geniRc || gTcm.rcEnable)) return false;
    if (!gTcm.maxX || !gTcm.maxY) {s.tc.stage = "no limits"; fail(7, -71); return false;}
    s.tc.ready = 1;
    return true;
}
// 1 = a touch report decoded into `frame`, 0 = nothing or another message, negative = failure (-104: the controller restarted).
int pollS3908(Session &s, struct s3910_frame &frame) {
    const int rc = tcmMessage(s);
    if (rc) return rc;
    s.tc.code = gTcm.code;
    if (gTcm.code == 0x10) {s.tc.ready = 0; s.tc.stage = "restart"; return -104;}
    if (gTcm.code != 0x11) return 0;
    memset(&frame, 0, sizeof frame);
    constexpr unsigned base = 31;
    if (gTcm.length >= base + 5) {
        const unsigned objects = (gTcm.length - base) / 5;
        for (unsigned i = 0; i < objects; ++i) {
            const uint8_t *o = gTcm.payload + base + 5 * i;
            const unsigned index = o[0] & 0x0f, cls = o[0] >> 4;
            if (index >= S3910_CONTACTS || !cls) continue;
            uint32_t x = tcmLe16(o + 1), y = tcmLe16(o + 3);
            if (x > gTcm.maxX) x = gTcm.maxX;
            if (y > gTcm.maxY) y = gTcm.maxY;
            frame.contact[index].active = 1;
            frame.contact[index].x = static_cast<uint16_t>(x * 32767u / gTcm.maxX);
            frame.contact[index].y = static_cast<uint16_t>(y * 32767u / gTcm.maxY);
        }
    }
    return 1;
}
}  // namespace

// The ATTN interrupt (GPIO 25): registers per pin at TLMM + 0x1000 * pin as pinctrl-msm.c defines them: +0x4 IN_OUT (bit 0 the level),
// +0x8 INTR_CFG (bit 0 enable, bit 1 polarity, bits 3:2 detection 0 level / 1 rising / 2 falling / 3 both, bit 4 raw status enable,
// bits 7:5 target, 3 = the application processor), +0xc INTR_STATUS (bit 0; acknowledged by writing 0). All TLMM pin interrupts share
// the summary SPI 208 (INTID 240). The S3910 drives ATTN low while a report is pending (irq-on-state 0), so the edge is the falling one.
extern "C" int armcpu_spi_attach(uint32_t, bool, void (*)(void *), void *, uint32_t *, uint64_t *) __attribute__((weak_import));
extern "C" int armcpu_spi_share(uint32_t, void (*)(void *), void *) __attribute__((weak_import));
static volatile uint32_t gTouchIrqEvents;
static volatile uint64_t gTouchIrqAt;
static volatile uint32_t *gTouchPin;

extern "C" void native_touch_set_sink(void (*sink)(void *), void *context) {gTouchSinkContext = context; __atomic_store_n(&gTouchSink, sink, __ATOMIC_RELEASE);}
// The reference board's path trace (sheng-tlog) records Novatek tracking state; the S3910 path has none.
extern "C" const touch_trace_row *sheng_touch_trace_freeze(uint32_t *total) {if (total) *total = 0; return nullptr;}

static void touchIrq(void *) {
    if (!(gTouchPin[0xc / 4] & 1)) {native_touch_irq_stats[2] = native_touch_irq_stats[2] + 1; return;}
    gTouchPin[0xc / 4] = 0;
    native_touch_irq_stats[1] = native_touch_irq_stats[1] + 1;
    gTouchIrqAt = mach_absolute_time();
    __atomic_fetch_add(&gTouchIrqEvents, 1, __ATOMIC_RELEASE);
    thread_wakeup((event_t)&gTouchIrqEvents);
}
static bool armTouchIrq(Session &s) {
    gTouchPin = reinterpret_cast<volatile uint32_t *>(s.tlmmIrq.va);
    uint32_t cfg = gTouchPin[0x8 / 4];
    cfg &= ~((7u << 5) | (3u << 2) | (1u << 1) | 1u);
    cfg |= (3u << 5) | (2u << 2) | (1u << 1) | (1u << 4);   // application processor, falling edge, raw status on
    gTouchPin[0x8 / 4] = cfg;
    gTouchPin[0xc / 4] = 0;
    __asm__ volatile("dsb sy" ::: "memory");
    if (!armcpu_spi_share && !armcpu_spi_attach) {native_touch_irq_stats[0] = 2; native_touch_irq_stats[3] = 0xffff; return false;}
    const int rc = armcpu_spi_share ? armcpu_spi_share(32 + 208, touchIrq, nullptr) :
        armcpu_spi_attach(32 + 208, false, touchIrq, nullptr, nullptr, nullptr);
    native_touch_irq_stats[3] = (uint32_t)rc;
    if (rc) {native_touch_irq_stats[0] = 2; return false;}
    gTouchPin[0x8 / 4] = cfg | 1u;   // enable last
    native_touch_irq_stats[0] = 1;
    return true;
}

// The S3908 row on the diagnostic page (BootLog): identify, command results (0 = OK), controller maxima and the I2C ring's last transfer.
static void s3908Row(const Session &s) {
    unsigned i = (s.ringN + 5) % 6;
    snprintf(native_touch_trace[3], sizeof native_touch_trace[3],
        "TCH S3908 id%u m%u sleep%d info%d cfg%d en%d max%ux%u cs%u i2c%d last%s%u %02x%02x%02x%02x",
        gTcm.identify, gTcm.mode, gTcm.rcSleep, gTcm.rcInfo, gTcm.rcConfig, gTcm.rcEnable, gTcm.maxX, gTcm.maxY, gTcm.configSize,
        s.lastRc, (s.ringLen[i] & 0x8000) ? "rd" : "wr", s.ringLen[i] & 0x7fff,
        (s.ringLen[i] & 0x8000) ? s.ringRx[i][0] : s.ringTx[i][0], (s.ringLen[i] & 0x8000) ? s.ringRx[i][1] : s.ringTx[i][1],
        (s.ringLen[i] & 0x8000) ? s.ringRx[i][2] : s.ringTx[i][2], (s.ringLen[i] & 0x8000) ? s.ringRx[i][3] : s.ringTx[i][3]);
}
static void s3908Rows(const Session &s) {
    rows(s);
    s3908Row(s);
    if (s.geniConfig || s.geniRc) {
        snprintf(native_touch_trace[4], sizeof native_touch_trace[4],
            "TCH bus=%s geni_cfg=%08x rc=%d irq=%08x done=%u failed=%u",
            s.useGeni ? "GENI" : "GPIO", s.geniConfig, s.geniRc, s.touchI2c.error_status, s.touchI2c.done, s.touchI2c.failed);
    }
}

static uint32_t touchUsSince(uint64_t from) {
    uint64_t ns = 0;
    absolutetime_to_nanoseconds(mach_absolute_time() - from, &ns);
    return static_cast<uint32_t>(ns / 1000);
}
static void paceAdd(unsigned i, uint32_t n) {native_touch_pace[i] = native_touch_pace[i] + n;}
static void paceMax(unsigned i, uint32_t n) {if (n > native_touch_pace[i]) native_touch_pace[i] = n;}
// One frame to the HID layer, with the time since the last one while a finger stays down.
static void deliver(const struct s3910_frame &frame) {
    static uint64_t last;
    const bool was = native_touch_count != 0;
    publish(frame);
    if (was && native_touch_count && last) {
        const uint32_t us = touchUsSince(last);
        const unsigned at = us < 4000 ? 0 : us < 7000 ? 1 : us < 12000 ? 2 : us < 20000 ? 3 : us < 50000 ? 4 : 5;
        native_touch_pace_gap[at] = native_touch_pace_gap[at] + 1;
    }
    last = mach_absolute_time();
}

static void s3908Loop(Session &s, unsigned stage) {
    if (stage < 3) return;
    if (!powerUp(s)) {s3908Rows(s); return;}
    unsigned geni = 0;
    PE_parse_boot_argn("sheng-touch-geni", &geni, sizeof geni);
    if (geni == 1) setupTouchGeni(s);
    if (!startS3908(s)) {
        if (!s.useGeni) {s3908Rows(s); return;}
        if (!s.geniRc) s.geniRc = -71;
        touchGeniFallback(s);
        if (!powerUp(s) || !startS3908(s)) {s3908Rows(s); return;}
    }
    native_touch_stage_done = 3;
    s3908Rows(s);
    if (stage < 4) return;
    mark(s, 11);
    unsigned pollOnly = 0;
    PE_parse_boot_argn("sheng-touch-poll", &pollOnly, sizeof pollOnly);
    const bool irqArmed = !pollOnly && armTouchIrq(s);
    if (!s.geniRc) {
        unsigned us = 1;
        PE_parse_boot_argn("sheng-touch-us", &us, sizeof us);
        gI2cUs = us >= 1 && us <= 10 ? us : 1;
    }
    unsigned smooth = 1;
    PE_parse_boot_argn("sheng-touch-smooth", &smooth, sizeof smooth);
    touch_clock_init(&gClock, gI2cUs);
    gClock.since = touchMs();
    gSmooth = smooth != 0;
    touch_queue queue = {};
    uint32_t fingers = 0;   // the fingers iOS knows of
    uint32_t seen = gTouchIrqEvents, lastReport = touchMs();
    bool down = false;
    unsigned rowTick = 0, failures = 0;
    for (;;) {
        native_touch_loop_step = 1;
        if (irqArmed && (!down || gSmooth)) {   // with a finger down the interrupt starts the read at once; 8 ms is only the safety net
            if (gSmooth && !down) {touch_clock_idle(&gClock, touchMs()); if (!s.useGeni) gI2cUs = gClock.us;}
            assert_wait_timeout((event_t)&gTouchIrqEvents, THREAD_UNINT, down ? 8 : 100, kMillisecondScale);
            if (gTouchIrqEvents != seen) clear_wait(current_thread(), THREAD_AWAKENED);
            else thread_block(THREAD_CONTINUE_NULL);
            if (gTouchIrqEvents != seen) paceMax(6, touchUsSince(gTouchIrqAt));
        } else {
            IOSleep(8);
        }
        seen = gTouchIrqEvents;
        native_touch_pace[2] = gClock.drops; native_touch_pace[3] = gClock.retries; native_touch_pace[7] = gI2cUs;
        for (unsigned n = 0; n < 32 && !(rd32(s.tlmmIrq.va, 4) & 1); ++n) {   // ATTN low: a message is queued
            native_touch_loop_step = 2;
            struct s3910_frame frame;
            const uint64_t began = mach_absolute_time();
            const int rc = pollS3908(s, frame);
            native_touch_s3910[0] = native_touch_s3910[0] + 1;
            if (rc == 1) {
                native_touch_loop_step = 3;
                const uint32_t took = touchUsSince(began);
                paceAdd(0, 1); paceMax(4, took); paceAdd(5, took);
                native_touch_s3910[1] = native_touch_s3910[1] + 1;
                native_touch_frames = native_touch_frames + 1;
                native_touch_valid = native_touch_valid + 1;
                if (gSmooth) {
                    struct s3910_frame ready[2];
                    const bool more = n + 1 < 32 && !(rd32(s.tlmmIrq.va, 4) & 1);
                    const unsigned count = touch_queue_add(&queue, &frame, more, fingers, ready);
                    for (unsigned k = 0; k < count; ++k) {deliver(ready[k]); fingers = touch_fingers(&ready[k]);}
                    native_touch_pace[1] = queue.dropped;
                } else {
                    deliver(frame);
                }
                down = native_touch_count != 0;
                failures = 0;
                lastReport = touchMs();
                continue;
            }
            {struct s3910_frame ready; if (touch_queue_flush(&queue, &ready)) {deliver(ready); fingers = touch_fingers(&ready);}}
            if (rc == 0) {native_touch_s3910[2] = native_touch_s3910[2] + 1; continue;}
            native_touch_s3910[5] = static_cast<uint32_t>(rc);
            if (down) {releaseAll(); down = false; fingers = 0;}
            if (s.useGeni && (s.geniRc || rc == -104)) {
                if (!s.geniRc) s.geniRc = rc;
                touchGeniFallback(s);
                if (!powerUp(s) || !startS3908(s)) {s3908Rows(s); return;}
                s3908Rows(s);
                break;
            }
            if (rc == -104 && startS3908(s)) {native_touch_s3910[3] = native_touch_s3910[3] + 1; break;}
            native_touch_s3910[4] = native_touch_s3910[4] + 1;
            ++failures;
            IOSleep(20);
            break;
        }
        {struct s3910_frame ready; if (touch_queue_flush(&queue, &ready)) {deliver(ready); fingers = touch_fingers(&ready);}}
        // martini: the controller can go quiet with a contact still listed; lift it after 150 ms without a report.
        if (down && touchMs() - lastReport > 150) {releaseAll(); down = false; fingers = 0;}
        if (failures >= 20) {fail(11, static_cast<int>(native_touch_s3910[5])); break;}
        if ((++rowTick & 63) == 0) s3908Rows(s);
    }
    s3908Rows(s);
}

static void touchThread(void *, wait_result_t) {
    thread_set_thread_name(current_thread(), "sheng-touch");
    Session *s = static_cast<Session *>(IOMallocType(Session));
    if (!s) {fail(0, -12); return;}
    bzero(s, sizeof *s);
    s->loopRc = 99;
    s->railRc = 99;
    unsigned stage = native_touch_stage_req, hz = TB_SPI_DEFAULT_HZ;
    PE_parse_boot_argn("sheng-touch-hz", &hz, sizeof hz);
    if (hz < 100000 || hz > TB_SPI_MAX_HZ) hz = TB_SPI_DEFAULT_HZ;
    PE_parse_boot_argn("sheng-touch-flip", &gFlip, sizeof gFlip);
    PE_parse_boot_argn("sheng-touch-chip", &gChip, sizeof gChip);
    do {
        if (!snapshot(*s)) break;
        native_touch_stage_done = 1;
        rows(*s);
        if (gChip == 3908) {s3908Loop(*s, stage); break;}   // salami: S3908 over I2C
        if (stage < 2) break;
        if (!enable(*s)) break;
        native_touch_stage_done = 2;
        rows(*s);
        if (stage < 3) break;
        if (!openBus(*s) || !configureClock(*s, hz)) break;
        s->tx = static_cast<uint8_t *>(IOMalloc(kBufBytes));
        s->rx = static_cast<uint8_t *>(IOMalloc(kBufBytes));
        if (!s->tx || !s->rx) {fail(5, -12); break;}
        // Engine loopback: MOSI is fed back to MISO inside the controller, so this checks the DMA, packing and clock path alone.
        {
            static const uint8_t pattern[8] = {0x11, 0x22, 0x33, 0x44, 0x55, 0x66, 0x77, 0x88};
            geni_spi_setup(&s->spi, GENI_SPI_LOOP, 0);
            s->loopRc = geni_spi_transfer(&s->spi, pattern, s->rx, sizeof pattern, 0);
            for (unsigned k = 0; k < 8; ++k) s->loopRx[k] = s->rx[k];
            geni_spi_setup(&s->spi, TB_SPI_MODE, 0);
            s->ringN = 0;
            rows(*s);
        }
        if (!powerUp(*s) || !startController(*s)) {rows(*s); break;}
        native_touch_stage_done = 3;
        rows(*s);
        if (stage < 4) break;
        mark(*s, 11);
        unsigned pollOnly = 0;
        PE_parse_boot_argn("sheng-touch-poll", &pollOnly, sizeof pollOnly);
        const bool irqArmed = !pollOnly && armTouchIrq(*s);
        uint32_t seen = gTouchIrqEvents;
        bool down = false;
        unsigned rowTick = 0, failures = 0;
        for (;;) {
            native_touch_loop_step = 1;
            // Wait for ATTN; while a finger is down, wake every 8 ms anyway so a missed edge never holds a contact.
            if (irqArmed && !down) {
                assert_wait_timeout((event_t)&gTouchIrqEvents, THREAD_UNINT, 100, kMillisecondScale);
                if (gTouchIrqEvents != seen) clear_wait(current_thread(), THREAD_AWAKENED);
                else thread_block(THREAD_CONTINUE_NULL);
            } else {
                IOSleep(8);
            }
            seen = gTouchIrqEvents;
            for (unsigned n = 0; n < 32 && !(rd32(s->tlmmIrq.va, 4) & 1); ++n) {   // every report pending now
                native_touch_loop_step = 2;
                struct s3910_frame frame;
                const int rc = s3910_poll(&s->tc, &frame);
                native_touch_s3910[0] = native_touch_s3910[0] + 1;
                if (rc == 1) {
                    native_touch_loop_step = 3;
                    native_touch_s3910[1] = native_touch_s3910[1] + 1;
                    native_touch_frames = native_touch_frames + 1;
                    native_touch_valid = native_touch_valid + 1;
                    publish(frame);
                    down = native_touch_count != 0;
                    failures = 0;
                    continue;
                }
                if (rc == 0) {native_touch_s3910[2] = native_touch_s3910[2] + 1; continue;}
                native_touch_s3910[5] = (uint32_t)rc;
                if (down) {releaseAll(); down = false;}
                if (rc == -104 && startController(*s)) {native_touch_s3910[3] = native_touch_s3910[3] + 1; break;}
                native_touch_s3910[4] = native_touch_s3910[4] + 1;
                ++failures;
                IOSleep(20);
                break;
            }
            // The controller reports a lift as a contact report without that contact, so a held contact needs no timeout here.
            if (failures >= 20) {fail(11, (int)native_touch_s3910[5]); break;}
            if ((++rowTick & 63) == 0) rows(*s);
        }
    } while (0);
    rows(*s);
}

extern "C" void native_touch_probe(void) {
    unsigned stage = 0;
    if (!PE_parse_boot_argn("sheng-touch", &stage, sizeof stage) || stage < 1 || native_touch_stage_req) return;
    if (stage > 4) stage = 4;
    native_touch_stage_req = stage;
    thread_t thread = nullptr;
    if (kernel_thread_start(touchThread, nullptr, &thread) == KERN_SUCCESS) thread_deallocate(thread);
    else native_touch_error = -12;
}
