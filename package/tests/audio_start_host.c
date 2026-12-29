// The start of a sound on a 19.2 MHz counter: iOS's writer runs on the clock that NativeIOA2Core gives it, the reader of AudioProbe.cpp on
// real time. Counts the frames that the reader takes before they are written (heard as gaps) and the ones overwritten before it took them.
// The writer is a model: it starts at 24 MHz ticks (500 a frame), follows the last two timestamps from then on, and writes each buffer
// either as late as the safety offset lets it (gaps) or a buffer earlier, its end two buffers ahead (overwrites). Core Audio's real filter is not known; the phone decides.
#include <stdio.h>
#include <stdlib.h>
#include "../NativeIOA2Audio/NativeIOA2Core.h"

#define RING ((long)NATIVE_IOA2_RING_FRAMES)
static struct NativeIOA2Slew slew;

// The writer's idea of the sample time at real frame h.
static double sample_at(long h) {
    long w = 0;
    while (h >= (long)native_ioa2_slew_target_hw_frames((uint64_t)w + 1, &slew)) ++w;
    const double at = (double)native_ioa2_slew_target_hw_frames((uint64_t)w, &slew);
    if (!slew.enabled) return h;     // Core Audio on this counter's rate (text-fixup0): right from the first frame
    if (!w) return h * 0.8;
    const double before = (double)native_ioa2_slew_target_hw_frames((uint64_t)w - 1, &slew);
    return w * (double)RING + (h - at) * RING / (at - before);
}
static void run(long lag, long buffer, long early, long *late, long *lost) {
    static long ring[NATIVE_IOA2_RING_FRAMES];
    for (long i = 0; i < RING; ++i) ring[i] = -1;
    long written = 0, read = 0;
    *late = *lost = 0;
    for (long h = 0; h < 48000 * 3; h += 48) {
        while (written <= sample_at(h) + 192 + early) {
            for (long i = 0; i < buffer; ++i) {
                long *slot = &ring[(written + i) % RING];
                if (*slot >= 0 && *slot >= read) ++*lost;
                *slot = written + i;
            }
            written += buffer;
        }
        while (h >= lag + read) {
            for (long i = 0; i < 480; ++i) if (ring[(read + i) % RING] != read + i) ++*late;
            read += 480;
        }
    }
}
int main(void) {
    struct NativeIOA2Config cfg;
    native_ioa2_config_init_defaults(&cfg);
    native_ioa2_config_set_slew_19_2mhz(&cfg);
    slew.enabled = cfg.enable_zts_slew;
    for (int i = 0; i < 3; ++i) slew.cum_extra[i] = cfg.zts_slew_cum_extra[i];
    static const long buffers[] = {256, 512, 1024, 2048};
    int bad = 0;
    for (unsigned b = 0; b < 4; ++b) for (long lag = 2880; lag <= 4800; lag += 1920) {
        long late, lost, unused;
        run(lag, buffers[b], 0, &late, &unused);
        run(lag, buffers[b], buffers[b], &unused, &lost);
        printf("lag %ld, buffers of %ld: %ld frames late, %ld overwritten\n", lag, buffers[b], late, lost);
        if (lag == 4800 && (late || lost)) bad = 1;
        if (lag == 2880 && !late) bad = 1;     // the gaps heard on the phone
    }
    slew.enabled = 0;
    slew.cum_extra[0] = slew.cum_extra[1] = slew.cum_extra[2] = 0;
    for (unsigned b = 0; b < 4; ++b) {
        long late, lost, unused;
        run(2880, buffers[b], 0, &late, &unused);
        run(2880, buffers[b], buffers[b], &unused, &lost);
        printf("right clock, lag 2880, buffers of %ld: %ld frames late, %ld overwritten\n", buffers[b], late, lost);
        if (late || lost) bad = 1;
    }
    puts(bad ? "FAIL" : "PASS");
    return bad;
}
