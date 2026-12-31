// SPDX-License-Identifier: BSD-2-Clause-Patent
// salami: how the S3908 loop (TouchProbe.cpp) paces itself. No hardware here; package/tests/touch_pacing_host.c tests it.
#ifndef TOUCH_PACING_H
#define TOUCH_PACING_H
#include <stdbool.h>
#include <stdint.h>
#include <string.h>
#include "S3910.h"

// ---- the bus clock ----
// A failed transfer drops the bit-banged bus to its slow half-period. It used to stay there until the restart, with a report taking about
// three times as long; now the fast one is tried again after a stretch without errors, a longer one each time it fails.
enum {kTouchSlowUs = 3, kTouchRetryMs = 10000, kTouchRetryMaxMs = 640000};
struct touch_clock {unsigned us, fast; uint32_t since, wait, drops, retries;};
static inline void touch_clock_init(struct touch_clock *c, unsigned fast) {
    memset(c, 0, sizeof *c);
    c->us = c->fast = fast; c->wait = kTouchRetryMs;
}
static inline void touch_clock_failed(struct touch_clock *c, uint32_t now) {
    c->since = now;
    if (c->us >= kTouchSlowUs) return;
    c->us = kTouchSlowUs; ++c->drops;
    if (c->retries && c->wait < kTouchRetryMaxMs) c->wait *= 2;   // the last retry did not hold
}
// Call between transfers with no finger down.
static inline void touch_clock_idle(struct touch_clock *c, uint32_t now) {
    if (c->us == c->fast || now - c->since < c->wait) return;
    c->us = c->fast; ++c->retries;
}

// ---- how much to read ----
// A message is a 4-byte header, the payload and an end byte. A report's length only depends on the number of fingers, so the last one
// says how much to ask for; a longer message is completed with continued reads, as before.
enum {kTouchReadMax = 64, kTouchReadMin = 9};
static inline unsigned touch_read_size(unsigned lastReportLength) {
    const unsigned size = lastReportLength + 5;
    return !lastReportLength || size > kTouchReadMax ? kTouchReadMax : size < kTouchReadMin ? kTouchReadMin : size;
}

// ---- movement that is already old ----
// Reports carry no time, so iOS dates each one by its arrival. Two that waited in the controller arrive back to back, which reads as a
// sudden jump in speed and makes a scroll jerk. While another report waits, a pure movement is therefore dropped for the newer one.
// Every change of fingers is delivered, and never more than kTouchSkipMax movements in a row are dropped.
enum {kTouchSkipMax = 3};
struct touch_queue {struct s3910_frame held; bool holding; unsigned skipped; uint32_t dropped;};
static inline uint32_t touch_fingers(const struct s3910_frame *f) {
    uint32_t mask = 0;
    for (unsigned i = 0; i < S3910_CONTACTS; ++i) if (f->contact[i].active) mask |= 1u << i;
    return mask;
}
// Adds a report. Returns how many frames to deliver now, oldest first, in out[2].
static inline unsigned touch_queue_add(struct touch_queue *q, const struct s3910_frame *f, bool more, uint32_t deliveredFingers, struct s3910_frame out[2]) {
    unsigned n = 0;
    const uint32_t fingers = touch_fingers(f);
    if (q->holding) {
        if (touch_fingers(&q->held) != fingers) {out[n++] = q->held; deliveredFingers = touch_fingers(&q->held); q->skipped = 0;}
        else {++q->dropped; ++q->skipped;}
        q->holding = false;
    }
    if (more && fingers && fingers == deliveredFingers && q->skipped < kTouchSkipMax) {q->held = *f; q->holding = true;}
    else {out[n++] = *f; q->skipped = 0;}
    return n;
}
// The queue turned out to be empty, or the loop is leaving: the held movement is the newest one after all.
static inline bool touch_queue_flush(struct touch_queue *q, struct s3910_frame *out) {
    if (!q->holding) return false;
    *out = q->held; q->holding = false; q->skipped = 0;
    return true;
}
#endif
