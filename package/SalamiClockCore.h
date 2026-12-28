// SPDX-License-Identifier: MIT
// Decisions of the salami real-time clock (SalamiClock.c), without any hardware or file access, so a host test can run them.
// The PMK8550's RTC counts seconds, is not the time of day and is never written. As Android does, the wall time is that count plus an
// offset kept in a file.
#ifndef SALAMI_CLOCK_CORE_H
#define SALAMI_CLOCK_CORE_H
#include <stdint.h>

#define SC_MAGIC 0x434c4b53u          // 'SKLC'
#define SC_VERSION 1u
#define SC_WALL_MIN 1767225600ll      // 2026-01-01: older than any build of this port
#define SC_WALL_MAX 2051222400ll      // 2035-01-01
#define SC_JUMP 2                     // seconds between two samples' offsets that mean somebody set the clock

struct sc_record {uint32_t magic, version; int64_t offset; uint32_t rtc, check;};

static inline uint32_t sc_check(const struct sc_record *r) {
  uint32_t h = 2166136261u;
  const uint32_t w[5] = {r->magic, r->version, (uint32_t)r->offset, (uint32_t)((uint64_t)r->offset >> 32), r->rtc};
  for (unsigned i = 0; i < 5; ++i) h = (h ^ w[i]) * 16777619u;
  return h;
}
static inline int sc_plausible(int64_t wall) {return wall >= SC_WALL_MIN && wall < SC_WALL_MAX;}
static inline int64_t sc_distance(int64_t a, int64_t b) {return a > b ? a - b : b - a;}

// The wall time to start with, or 0: a damaged record, a counter that went back (the PMIC lost power) and a time outside the plausible
// range leave the clock alone.
static inline int64_t sc_restore(const struct sc_record *r, uint32_t rtc) {
  if (r->magic != SC_MAGIC || r->version != SC_VERSION || r->check != sc_check(r)) return 0;
  if (!rtc || rtc < r->rtc || r->offset < -SC_WALL_MAX || r->offset > SC_WALL_MAX) return 0;
  const int64_t wall = r->offset + (int64_t)rtc;
  return sc_plausible(wall) ? wall : 0;
}

// Whether the offset must be written: only once the clock has been set since *baseline was taken (the network's time, or by hand), never
// the fixed date an unset boot starts with. Fills *out and moves *baseline when it returns 1.
static inline int sc_should_save(int64_t *baseline, int64_t wall, uint32_t rtc, struct sc_record *out) {
  const int64_t offset = wall - (int64_t)rtc;
  if (!rtc || !sc_plausible(wall) || sc_distance(offset, *baseline) <= SC_JUMP) return 0;
  out->magic = SC_MAGIC; out->version = SC_VERSION; out->offset = offset; out->rtc = rtc;
  out->check = sc_check(out);
  *baseline = offset;
  return 1;
}
#endif
