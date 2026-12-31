// SPDX-License-Identifier: BSD-2-Clause-Patent
// Host test of MemoryVote.h and of the cmd-db record it reads (scripts/check-memory-vote-host.py).
#include <stdio.h>
#include <string.h>
#include "MemoryVote.h"
#include "QcomRpmh.h"
#define CHECK(x) do {if (!(x)) {printf("FAIL line %d: %s\n", __LINE__, #x); return 1;}} while (0)
static uint8_t db[0x400];
static void p16(unsigned at, unsigned v) {db[at] = (uint8_t)v; db[at + 1] = (uint8_t)(v >> 8);}
static void p32(unsigned at, uint32_t v) {p16(at, v & 0xffff); p16(at + 2, v >> 16);}
static void record(uint32_t unit, unsigned width, unsigned domain)
{
    memset(db, 0, sizeof db);
    p32(4, QCOM_CMD_DB_MAGIC);
    p16(8, 5); p16(10, 0); p16(12, 0x100); p16(14, 1);
    memcpy(db + 144, "MC0", 3);
    p32(144 + 16, 0x50000); p16(144 + 20, 8); p16(144 + 22, 0);
    p32(144 + 0x100, unit); p16(144 + 0x104, width); db[144 + 0x106] = (uint8_t)domain;
}
int main(void)
{
    CHECK(memory_vote(68800, 4200000) == 16381);
    CHECK(memory_vote(34400, 4200000) == 8191);
    CHECK(memory_vote(17200, 4200000) == 4096);
    CHECK(memory_vote(68800, 1000) == 0x3fff);   // more than 14 bits: the highest
    CHECK(memory_vote(1, 4200000) == 1);         // never 0, which would take the vote away
    CHECK(memory_vote(17200, 0) == 0);
    CHECK(memory_command(0x3fff, 1) == 0x6fffffffu && memory_command(1, 0) == (1u << 29 | 1u << 14 | 1));
    for (unsigned s = 0; s < kMemorySteps; ++s) CHECK(memory_vote(kMemoryMBps[s], 4200000) >= 1);

    QcomRpmhResource r;
    record(4200000, 4, 3);
    CHECK(qcom_cmd_db_find(db, sizeof db, "MC0", &r) == QcomRpmhOk && r.level_count == 4);
    CHECK((r.levels[0] | (uint32_t)r.levels[1] << 16) == 4200000 && r.levels[2] == 4 && r.levels[3] == 3 && r.address == 0x50000);
    record(4200000, 4, 0);                       // domain 0: one level fewer, still a good record
    CHECK(qcom_cmd_db_find(db, sizeof db, "MC0", &r) == QcomRpmhOk && r.level_count == 3);

    unsigned quiet = 0, now = kMemoryMid;
    CHECK(memory_step(now, 0, 0, 1, &quiet) == kMemoryMid);
    CHECK(memory_step(now, 750, 0, 1, &quiet) == kMemoryHigh);
    CHECK(memory_step(now, 750, 0, 0, &quiet) == kMemoryMid);
    CHECK(memory_step(now, 950, 0, 0, &quiet) == kMemoryHigh);
    now = kMemoryHigh; quiet = 0;
    unsigned windows = 0;
    while (now != kMemoryLow && windows < 1000) {now = memory_step(now, 0, 0, 0, &quiet); ++windows;}
    CHECK(windows == 64);
    now = kMemoryHigh; quiet = 0;                // load that comes and goes does not make it flap
    unsigned changes = 0;
    for (unsigned i = 0; i < 1000; ++i) {const unsigned n = memory_step(now, i % 20 ? 0 : 950, 0, 1, &quiet); changes += n != now; now = n;}
    CHECK(changes == 0 && now == kMemoryHigh);
    printf("PASS memory vote\n");
    return 0;
}
