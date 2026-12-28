/* SPDX-License-Identifier: BSD-2-Clause-Patent */
/* The OnePlus 11's alert slider: a magnet between two MagnaChip MXM1120 Hall sensors. Pure helpers, host-tested by
 * tests/salami_slider_host.c. Facts: phone DT (hall@0d "up", hall@0c "down" on i2c@884000) and the register use of OnePlus's
 * tri_state_key driver; the code is our own. */
#ifndef SALAMI_SLIDER_CORE_H
#define SALAMI_SLIDER_CORE_H
#include <stdint.h>

#define SLIDER_ADDRESS_UP 0x0du
#define SLIDER_ADDRESS_DOWN 0x0cu
#define SLIDER_REG_RESET 0x07u
#define SLIDER_REG_OPERATION 0x08u      /* 0x41: 80 Hz, 10-bit, measuring */
#define SLIDER_REG_ID 0x09u
#define SLIDER_REG_STATUS 0x10u         /* bit 0: a sample is ready; 0x11 and 0x12 hold it */
#define SLIDER_ID 0x9cu
#define SLIDER_OPERATION_MEASURE 0x41u
/* OnePlus takes a difference above 30 for an end position; leaving one needs it to fall below 22, so a finger resting on the slider
 * between two positions does not flip it back and forth. */
#define SLIDER_ENTER 30
#define SLIDER_LEAVE 22

enum {SliderUnknown = 0, SliderUp = 1, SliderMiddle = 2, SliderDown = 3};

/* 10-bit sample: low byte, then bit 6 = bit 8 and bit 7 = the sign. */
static inline int slider_sample(uint8_t low, uint8_t high) {
    int v = ((high & 0x40) ? 256 : 0) | low;
    return (high & 0x80) ? v - 512 : v;
}
/* The position two samples mean, given the one before. A magnet fitted the other way round reads negative on both sensors. */
static inline int slider_position(int up, int down, int last) {
    const int d = (up < 0 || down < 0) ? down - up : up - down;
    if (d > (last == SliderUp ? SLIDER_LEAVE : SLIDER_ENTER)) return SliderUp;
    if (-d > (last == SliderDown ? SLIDER_LEAVE : SLIDER_ENTER)) return SliderDown;
    return SliderMiddle;
}
typedef struct {int position, candidate, seen;} SliderState;
/* A position counts once three samples in a row agree. Returns 1 when the position changed. */
static inline int slider_update(SliderState *s, int up, int down) {
    const int p = slider_position(up, down, s->position);
    if (p == s->position) {s->seen = 0; return 0;}
    if (p != s->candidate) {s->candidate = p; s->seen = 1; return 0;}
    if (++s->seen < 3) return 0;
    s->position = p; s->seen = 0;
    return 1;
}
/* What a position means. Justin's order from the top: ring, vibrate, silent; swapped (sheng-slider=2) is OnePlus's: silent, vibrate,
 * ring. iOS itself knows only ring and silent, so vibrate is its silent and silent also stops the motor. */
enum {SliderRing = 0, SliderVibrate = 1, SliderSilent = 2};
static inline int slider_mode(int position, int swapped) {
    if (position == SliderMiddle) return SliderVibrate;
    return (position == SliderUp) != (swapped != 0) ? SliderRing : SliderSilent;
}
#endif
