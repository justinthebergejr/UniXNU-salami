// SPDX-License-Identifier: BSD-2-Clause-Patent
// How fast main memory should run: the bus clock managers' votes (cmd-db MC0 for the DRAM, SH0 for the system cache), as numbers only.
// The idea and the 34.4 and 68.8 GB/s steps are UniXNU-fuxi's (CpuFreqProbe.cpp, the same SM8550); this version never votes less than its low
// step, because the storage, display and Wi-Fi drivers here ask for nothing themselves. Nothing here touches hardware.
#ifndef SALAMI_MEMORY_VOTE_H
#define SALAMI_MEMORY_VOTE_H
#include <stdint.h>

enum {kMemoryLow, kMemoryMid, kMemoryHigh, kMemorySteps};
static const uint32_t kMemoryMBps[kMemorySteps] = {17200, 34400, 68800};

// The vote for a bandwidth: ceil(bytes per second / unit), the unit from the manager's cmd-db record; 14 bits, never 0 (that is no vote).
static inline uint32_t memory_vote(uint32_t mbps, uint32_t unit)
{
    if (!unit) return 0;
    const uint64_t bytes = (uint64_t)mbps * 1000000u, scale = unit >= 100000u ? 1u : 1000u;   // a small unit counts kilobytes
    const uint64_t v = (bytes / scale + unit - 1) / unit;
    return v < 1 ? 1 : v > 0x3fff ? 0x3fff : (uint32_t)v;
}
// The command's data: commit (the last command of a voltage domain), valid, average and peak.
static inline uint32_t memory_command(uint32_t vote, int commit)
{
    return (commit ? 1u << 30 : 0u) | 1u << 29 | (vote & 0x3fff) << 14 | (vote & 0x3fff);
}
// The step for one 16 ms window. busy: the busiest fast CPU, per mille. Up at once, down one step after 32 quiet windows (half a second).
static inline unsigned memory_step(unsigned now, unsigned busy, int touch, int frames, unsigned *quiet)
{
    const unsigned want = (busy >= 700 && (frames || touch)) || busy >= 900 ? kMemoryHigh : frames || touch || busy >= 400 ? kMemoryMid : kMemoryLow;
    if (want >= now) {*quiet = 0; return want;}
    if (++*quiet < 32) return now;
    *quiet = 0;
    return now - 1;
}
#endif
