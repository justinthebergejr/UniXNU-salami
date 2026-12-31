// Host test of TouchPacing.h: scripts/check-touch-pacing-host.py.
#include <stdio.h>
#include <stdlib.h>
#include "TouchPacing.h"
static unsigned checks;
#define CHECK(x) do {++checks; if (!(x)) {fprintf(stderr, "FAIL line %d: %s\n", __LINE__, #x); return 1;}} while (0)
static struct s3910_frame frame(uint32_t fingers, unsigned x) {
    struct s3910_frame f; memset(&f, 0, sizeof f);
    for (unsigned i = 0; i < S3910_CONTACTS; ++i) if (fingers >> i & 1) {f.contact[i].active = 1; f.contact[i].x = (uint16_t)x;}
    return f;
}
int main(void) {
    struct touch_clock c; touch_clock_init(&c, 1);
    touch_clock_idle(&c, 50000); CHECK(c.us == 1 && !c.retries);
    touch_clock_failed(&c, 1000); CHECK(c.us == 3 && c.drops == 1);
    touch_clock_idle(&c, 10999); CHECK(c.us == 3);
    touch_clock_failed(&c, 5000); CHECK(c.drops == 1);          // still failing when slow: the stretch starts over
    touch_clock_idle(&c, 11001); CHECK(c.us == 3);
    touch_clock_idle(&c, 15000); CHECK(c.us == 1 && c.retries == 1);
    touch_clock_failed(&c, 16000); CHECK(c.us == 3 && c.wait == 20000);
    touch_clock_idle(&c, 35999); CHECK(c.us == 3);
    touch_clock_idle(&c, 36000); CHECK(c.us == 1);
    for (unsigned i = 0; i < 20; ++i) {touch_clock_failed(&c, 0); touch_clock_idle(&c, 700000);}
    CHECK(c.wait == 640000);
    touch_clock_init(&c, 1); touch_clock_failed(&c, 0xffffff00u); touch_clock_idle(&c, 9743); CHECK(c.us == 3); touch_clock_idle(&c, 9744); CHECK(c.us == 1);   // the clock wraps
    touch_clock_init(&c, 5); touch_clock_failed(&c, 0); CHECK(c.us == 5 && !c.drops);
    CHECK(touch_read_size(0) == 64 && touch_read_size(36) == 41 && touch_read_size(59) == 64 && touch_read_size(60) == 64 && touch_read_size(1) == 9);

    struct touch_queue q; memset(&q, 0, sizeof q);
    struct s3910_frame out[2], f = frame(1, 10);
    CHECK(touch_queue_add(&q, &f, true, 0, out) == 1);           // a new finger is never held
    f = frame(1, 20); CHECK(touch_queue_add(&q, &f, false, 1, out) == 1 && out[0].contact[0].x == 20);
    f = frame(1, 30); CHECK(touch_queue_add(&q, &f, true, 1, out) == 0);
    f = frame(1, 40); CHECK(touch_queue_add(&q, &f, false, 1, out) == 1 && out[0].contact[0].x == 40 && q.dropped == 1);
    f = frame(1, 50); CHECK(touch_queue_add(&q, &f, true, 1, out) == 0);
    f = frame(0, 0); CHECK(touch_queue_add(&q, &f, false, 1, out) == 2 && out[0].contact[0].x == 50 && !touch_fingers(&out[1]));   // the last place before a lift
    f = frame(1, 60); touch_queue_add(&q, &f, false, 0, out);
    f = frame(1, 70); touch_queue_add(&q, &f, true, 1, out); CHECK(touch_queue_flush(&q, out) && out[0].contact[0].x == 70 && !touch_queue_flush(&q, out));
    unsigned run = 0, longest = 0;
    for (unsigned i = 0; i < 100; ++i) {f = frame(1, i); if (touch_queue_add(&q, &f, true, 1, out)) run = 0; else if (++run > longest) longest = run;}
    CHECK(longest <= kTouchSkipMax + 1);
    touch_queue_flush(&q, out);

    // Random fingers and queue depths: iOS sees every change of fingers in order, and the last place of every one of them.
    srand(3908);
    uint32_t known = 0, fingers = 0; unsigned x = 0, sentX = 0;
    uint32_t want[20000], got[20000]; unsigned nw = 0, ng = 0;
    for (unsigned i = 0; i < 20000; ++i) {
        if (rand() % 6 == 0) {const uint32_t next = (uint32_t)rand() % 8; if (next != fingers) want[nw++] = next; fingers = next;}
        f = frame(fingers, ++x);
        const bool more = rand() % 3 == 0;
        unsigned n = touch_queue_add(&q, &f, more, known, out);
        CHECK(n <= 2);
        if (!more) CHECK(n >= 1);
        for (unsigned k = 0; k < n; ++k) {
            const uint32_t now = touch_fingers(&out[k]);
            if (now != known) got[ng++] = now;
            known = now;
            for (unsigned j = 0; j < S3910_CONTACTS; ++j) if (now >> j & 1) {CHECK(out[k].contact[j].x > sentX); sentX = out[k].contact[j].x; break;}
        }
        if (x == 65000) x = sentX = 0;
    }
    CHECK(nw == ng && !memcmp(want, got, nw * sizeof *want) && q.dropped > 1000);
    printf("PASS touch pacing: %u checks, %u finger changes kept, %u old movements dropped\n", checks, ng, q.dropped);
    return 0;
}
