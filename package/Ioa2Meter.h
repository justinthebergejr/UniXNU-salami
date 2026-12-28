// SPDX-License-Identifier: BSD-2-Clause-Patent
// What the speaker path's reader finds in the audio server's ring: holes (64 to 4800 silent frames in a row between loud ones: frames that
// were not written in time) and frames at full scale (clipped before they came here). No allocation, no lock: one thread uses it.
#pragma once
#include <stdint.h>
#include <string.h>
typedef struct {
    uint32_t frames, holes, longest, clipped, peak, resyncs, resyncs_before, worst_us;
    uint32_t zeros;     // silent frames in a row, up to now
    uint32_t loud;      // the last sounding frame was loud
} Ioa2Meter;
enum { IOA2_METER_HOLE_MIN = 64, IOA2_METER_HOLE_MAX = 4800, IOA2_METER_LOUD = 512 };
static inline void ioa2_meter_frame(Ioa2Meter *m, int32_t left, int32_t right) {
    m->frames++;
    if (!left && !right) { m->zeros++; return; }
    const uint32_t l = (uint32_t)(left < 0 ? -left : left), r = (uint32_t)(right < 0 ? -right : right), a = l > r ? l : r;
    if (a > m->peak) m->peak = a;
    if (a >= 32767) m->clipped++;
    if (m->loud && m->zeros >= IOA2_METER_HOLE_MIN && m->zeros <= IOA2_METER_HOLE_MAX) {
        m->holes++;
        if (m->zeros > m->longest) m->longest = m->zeros;
    }
    m->zeros = 0;
    m->loud = a >= IOA2_METER_LOUD;
}
static inline void ioa2_meter_restart(Ioa2Meter *m, uint32_t resyncs) {
    const uint32_t zeros = m->zeros, loud = m->loud;
    memset(m, 0, sizeof *m);
    m->zeros = zeros; m->loud = loud; m->resyncs_before = resyncs;
}
