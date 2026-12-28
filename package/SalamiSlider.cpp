// SPDX-License-Identifier: BSD-2-Clause-Patent
// The alert slider (boot argument sheng-slider, default 1: ring, vibrate, silent from the top; 2: OnePlus's silent, vibrate, ring;
// 0 leaves the hardware alone): two MXM1120 Hall sensors on QUP2 SE1
// (i2c@884000, gpio60 SDA and gpio61 SCL, function 1, 2 mA, pull-up), powered by L1B (1.8 V) and L2B (3.008 V). A thread reads both
// five times a second, and the ring/silent switch bit of the HID input device (drivers/ShengHidInput, report 4) follows the position:
// only "ring" sets it to ring, and "silent" also holds the vibration motor still. Clocks (gcc-sm8550.c): votes 0x52010 bits 0-3 (wrapper 2) and 5 (s1), RCG 0x1e148.
#include <IOKit/IOLib.h>
#include <IOKit/IODeviceMemory.h>
#include <IOKit/IOMemoryDescriptor.h>
#include <kern/clock.h>
#include <kern/thread.h>
#include <pexpert/pexpert.h>
#include <string.h>
#include "AppsSmmuLock.h"
extern "C" {
#include "GeniI2c.h"
#include "QcomRpmh.h"
#include "SalamiSliderCore.h"
#include "TouchBoard.h"
}
extern "C" bool sm8550_gcc_update32(volatile uint32_t *, uint32_t, uint32_t) __attribute__((weak_import));
extern "C" int fuxi_haptics_tap(uint32_t strength_milli);
extern "C" void fuxi_haptics_set_quiet(bool quiet);
// [0] stage (1 powered, 2 clocks, 3 engine, 4 sensors, 5 reading; negative: the step that failed), [1] position (1 up, 2 middle,
// 3 down), [2] up sample, [3] down sample, [4] changes, [5] reports taken by the input device, [6] failed transfers, [7] detail
extern "C" {volatile int32_t salami_slider_stats[8];}

namespace {
constexpr uint64_t kSe = 0x00884000ULL, kGcc = 0x00100000ULL;
constexpr uint32_t kVote = 0x52010, kVoteBits = 0x2fu, kRcg = 0x1e148;
constexpr uint32_t kHalts[] = {0x233cc, 0x233d0, 0x233d4, 0x23004, 0x1e13c};
constexpr unsigned kPins[] = {60, 61};   // SDA, SCL
constexpr uint32_t kSclCounters = 5u << 20 | 11u << 10 | 22u, kClkCfg = 2u << 4 | 1u;   // 400 kHz from 19.2 MHz (i2c-qcom-geni.c)
GeniI2c gBus;
bool (*volatile gSink)(void *, bool);
bool gSwapped;
void *volatile gSinkContext;

uintptr_t map(uint64_t base, uint64_t size) {   // for the rest of the boot
    IODeviceMemory *memory = IODeviceMemory::withRange(base, size);
    IOMemoryMap *m = memory ? memory->map(kIOMapAnywhere | kIOMapInhibitCache) : nullptr;
    if (memory) memory->release();
    return m ? static_cast<uintptr_t>(m->getVirtualAddress()) : 0;
}
uint32_t rd(uintptr_t b, uint32_t r) {return *reinterpret_cast<volatile uint32_t *>(b + r);}
void wr(uintptr_t b, uint32_t r, uint32_t v) {*reinterpret_cast<volatile uint32_t *>(b + r) = v; __asm__ volatile("dsb sy" ::: "memory");}
uint32_t ioRead(void *c, uint32_t r) {return rd(reinterpret_cast<uintptr_t>(c), r);}
void ioWrite(void *c, uint32_t r, uint32_t v) {wr(reinterpret_cast<uintptr_t>(c), r, v);}
bool fail(int step, int detail = 0) {
    salami_slider_stats[7] = detail; salami_slider_stats[0] = -step;
    printf("[slider] stopped at step %d (%#x)\n", step, detail);
    return false;
}

// Both rails through active TCS 2 of the apps RSC, as AudioProbe.cpp votes L15B. The votes add to those of the other processors.
bool power() {
    auto *db = static_cast<uint8_t *>(IOMallocData(TB_CMD_DB_SIZE));
    if (!db) return fail(1, 1);
    const uintptr_t source = map(TB_CMD_DB, TB_CMD_DB_SIZE), rsc = map(TB_RSC_DRV2, 0x10000);
    if (!source || !rsc) {IOFreeData(db, TB_CMD_DB_SIZE); return fail(1, 2);}
    for (uint32_t i = 0; i < TB_CMD_DB_SIZE; i += 4) {const uint32_t w = rd(source, i); memcpy(db + i, &w, 4);}
    QcomRpmhResource rail[2];
    const bool found = !qcom_cmd_db_find(db, TB_CMD_DB_SIZE, "ldob1", &rail[0]) && !qcom_cmd_db_find(db, TB_CMD_DB_SIZE, "ldob2", &rail[1]);
    IOFreeData(db, TB_CMD_DB_SIZE);
    if (!found) return fail(1, 3);
    const uint32_t mv[2] = {1800, 3008};
    const QcomRscLayout layout = qcom_rsc_layout(rd(rsc, 0));
    AppsSmmuLock owner;   // TCS 2 is shared
    if (!owner.ready()) return fail(1, 4);
    for (unsigned i = 0; i < 2; ++i) {
        const uint32_t request[3][2] = {{TB_VRM_MODE, TB_VRM_MODE_HPM}, {TB_VRM_VOLTAGE, mv[i]}, {TB_VRM_ENABLE, 1}};
        for (const auto &q : request) {
            const uint32_t address = rail[i].address + q[0];
            QcomRpmhWrite writes[16];
            const unsigned n = qcom_rpmh_active_request(&layout, TB_RSC_TOUCH_TCS, &address, &q[1], 1, writes, 16);
            for (unsigned k = 0; k < n; ++k) wr(rsc, TB_RSC_TCS + writes[k].offset, writes[k].value);
            IOSleep(2);
            const unsigned m = qcom_rpmh_finish(&layout, TB_RSC_TOUCH_TCS, writes, 16);
            for (unsigned k = 0; k < m; ++k) wr(rsc, TB_RSC_TCS + writes[k].offset, writes[k].value);
        }
    }
    IOSleep(10);
    salami_slider_stats[0] = 1;
    return true;
}

bool engine() {
    const uintptr_t low = map(kGcc, 0x1000), g1e = map(kGcc + 0x1e000, 0x1000), g23 = map(kGcc + 0x23000, 0x1000), votes = map(kGcc + 0x52000, 0x1000);
    if (!low || !g1e || !g23 || !votes) return fail(2, 1);
    if (!(rd(low, TB_GCC_GPLL0_MODE) & (1u << 31))) return fail(2, 2);
    auto *vote = reinterpret_cast<volatile uint32_t *>(votes + (kVote & 0xfff));
    if (&sm8550_gcc_update32) {if (!sm8550_gcc_update32(vote, 0, kVoteBits)) return fail(2, 3);}
    else wr(votes, kVote & 0xfff, *vote | kVoteBits);
    uint32_t off = 1;
    for (unsigned i = 0; i < 2000 && off; ++i) {
        off = 0;
        for (uint32_t reg : kHalts) {const uint32_t v = rd((reg >> 12) == 0x1e ? g1e : g23, reg & 0xfff); if ((v & TB_CBCR_CLK_OFF) && !(v & 2u)) off = reg;}
        if (off) IODelay(10);
    }
    if (off) return fail(2, (int)off);   // never touch an engine without its clocks
    salami_slider_stats[0] = 2;
    for (unsigned pin : kPins) {
        const uintptr_t p = map(TB_TLMM_BASE + tb_tlmm_ctl(pin), 0x1000);
        if (!p) return fail(3, 1);
        wr(p, 0, 1u << 2 | 3u);
    }
    const uintptr_t se = map(kSe, TB_SE_SIZE);
    if (!se) return fail(3, 2);
    const uint32_t proto = (rd(se, GENI_FW_REVISION) >> 8) & 0xff;
    if (proto != GENI_PROTO_I2C) return fail(3, (int)(0x100 | proto));
    if (!(rd(se, GENI_CLK_CFG) & 1u) || !rd(se, GENI_SCL_COUNTERS)) {
        unsigned level = 0xff;
        for (unsigned l = 0; l < TB_DFS_LEVELS && level == 0xff; ++l)
            if (tb_dfs_level_hz(rd(g1e, (kRcg & 0xfff) + TB_RCG_PERF_CFG(l)), rd(g1e, (kRcg & 0xfff) + TB_RCG_PERF_M(l)),
                                rd(g1e, (kRcg & 0xfff) + TB_RCG_PERF_N(l))) == 19200000ULL) level = l;
        if (level == 0xff) return fail(3, 3);
        wr(se, 0x28, rd(se, 0x28) | 0x7fu); wr(se, 0xe30, rd(se, 0xe30) | 0xfu);
        wr(se, 0x24, 0x7fu); wr(se, 0x20, 1u); wr(se, 0xe18, 0); wr(se, 0x7c, level);
        wr(se, GENI_CLK_CFG, kClkCfg); wr(se, GENI_SCL_COUNTERS, kSclCounters);
    }
    const GeniIo io = {ioRead, ioWrite, reinterpret_cast<void *>(se)};
    uint32_t config = 0;
    if (geni_i2c_prepare(&gBus, &io, SLIDER_ADDRESS_UP, &config)) return fail(3, 4);
    salami_slider_stats[0] = 3;
    return true;
}

// One transfer, polled with sleeps (a transfer takes about 0.1 ms), at most 20 ms per step of the timeout ladder.
bool transfer(uint8_t address, const uint8_t *tx, uint32_t length, uint32_t readLength) {
    gBus.address = address;
    if (!(readLength ? geni_i2c_start_read_bytes(&gBus, tx, length, readLength) : geni_i2c_start_write_bytes(&gBus, tx, length))) {
        for (int step = 0; step < 3; ++step) {
            for (unsigned i = 0; i < 200; ++i) {
                const int r = geni_i2c_poll(&gBus);
                if (r == GeniDone) return true;
                if (r == GeniFailed) goto failed;
                if (i < 20) IODelay(20); else IODelay(100);
            }
            if (geni_i2c_timeout(&gBus) != GeniPending) break;
        }
    }
failed:
    salami_slider_stats[6] = salami_slider_stats[6] + 1;
    return false;
}
bool writeReg(uint8_t address, uint8_t reg, uint8_t value) {const uint8_t b[2] = {reg, value}; return transfer(address, b, 2, 0);}
bool sensor(uint8_t address) {
    const uint8_t id = SLIDER_REG_ID;
    if (!writeReg(address, SLIDER_REG_RESET, 1)) return false;
    IOSleep(20);
    if (!transfer(address, &id, 1, 1)) return false;
    if ((gBus.rx & 0xff) != SLIDER_ID) {salami_slider_stats[7] = (int32_t)(gBus.rx & 0xff); return false;}
    return writeReg(address, SLIDER_REG_OPERATION, SLIDER_OPERATION_MEASURE);
}
bool sample(uint8_t address, int *value) {
    const uint8_t reg = SLIDER_REG_STATUS;
    if (!transfer(address, &reg, 1, 3) || !(gBus.rx & 1)) return false;
    *value = slider_sample((uint8_t)(gBus.rx >> 8), (uint8_t)(gBus.rx >> 16));
    return true;
}

void sliderThread(void *, wait_result_t) {
    thread_set_thread_name(current_thread(), "salami-slider");
    IOSleep(3000);
    if (!power() || !engine()) return;
    if (!sensor(SLIDER_ADDRESS_UP) || !sensor(SLIDER_ADDRESS_DOWN)) {fail(4, salami_slider_stats[7]); return;}
    salami_slider_stats[0] = 4;
    SliderState state = {};
    bool pending = false, first = true;
    unsigned bad = 0;
    for (;;) {
        IOSleep(first ? 50 : 200);
        int up = 0, down = 0;
        if (!sample(SLIDER_ADDRESS_UP, &up) || !sample(SLIDER_ADDRESS_DOWN, &down)) {
            if (++bad < 50) continue;
            fail(5); return;                  // ten seconds without a sample: leave the bus alone
        }
        bad = 0;
        salami_slider_stats[2] = up; salami_slider_stats[3] = down;
        if (slider_update(&state, up, down)) {
            salami_slider_stats[0] = 5;
            salami_slider_stats[1] = state.position; salami_slider_stats[4] = salami_slider_stats[4] + 1;
            const int mode = slider_mode(state.position, gSwapped);
            printf("[slider] %s (up=%d down=%d)\n", mode == SliderRing ? "ring" : mode == SliderVibrate ? "vibrate" : "silent", up, down);
            fuxi_haptics_set_quiet(mode == SliderSilent);
            if (!first) fuxi_haptics_tap(500);
            first = false; pending = true;
        }
        // The input device takes a report only once its event driver is up. The first one also waits for SpringBoard to be there.
        uint64_t ns = 0;
        absolutetime_to_nanoseconds(mach_absolute_time(), &ns);
        bool (*sink)(void *, bool) = __atomic_load_n(&gSink, __ATOMIC_ACQUIRE);
        if (pending && sink && ns > 45000000000ull && sink(gSinkContext, slider_mode(state.position, gSwapped) == SliderRing)) {
            pending = false; salami_slider_stats[5] = salami_slider_stats[5] + 1;
        }
    }
}
}  // namespace

extern "C" void salami_slider_set_sink(bool (*sink)(void *, bool), void *context) {
    gSinkContext = context;
    __atomic_store_n(&gSink, sink, __ATOMIC_RELEASE);
}
extern "C" void salami_slider_probe(void) {
    uint32_t enabled = 1;
    PE_parse_boot_argn("sheng-slider", &enabled, sizeof enabled);
    gSwapped = enabled == 2;
    thread_t thread;
    if (enabled && kernel_thread_start(sliderThread, nullptr, &thread) == KERN_SUCCESS) thread_deallocate(thread);
}
