// SPDX-License-Identifier: BSD-2-Clause-Patent
// cc -Wall -Wextra -Werror -fsanitize=address,undefined package/tests/salami_slider_host.c && ./a.out
#include <assert.h>
#include <stdio.h>
#include "../SalamiSliderCore.h"
static int feed(SliderState *s, int up, int down, int n) {int c = 0; while (n--) c += slider_update(s, up, down); return c;}
int main(void) {
    assert(slider_sample(127, 0) == 127 && slider_sample(0, 0x40) == 256 && slider_sample(0xff, 0xc0) == -1 && slider_sample(0, 0x80) == -512);
    assert(slider_position(127, 51, SliderUnknown) == SliderUp);      // this phone's own reading with the slider up (Android log)
    assert(slider_position(51, 127, SliderUnknown) == SliderDown);
    assert(slider_position(90, 88, SliderUnknown) == SliderMiddle);
    assert(slider_position(-127, -51, SliderUnknown) == SliderUp && slider_position(-51, -127, SliderUnknown) == SliderDown);
    SliderState s = {0};
    assert(feed(&s, 127, 51, 2) == 0 && s.position == SliderUnknown);
    assert(feed(&s, 127, 51, 1) == 1 && s.position == SliderUp);
    assert(feed(&s, 100, 75, 20) == 0);                               // 25: inside the band, stays up
    assert(feed(&s, 90, 88, 3) == 1 && s.position == SliderMiddle);
    assert(feed(&s, 100, 75, 20) == 0);                               // the same 25 does not enter "up"
    for (int i = 0; i < 20; ++i) assert(!slider_update(&s, i & 1 ? 51 : 90, i & 1 ? 127 : 88));   // noise never settles
    assert(feed(&s, 51, 127, 3) == 1 && s.position == SliderDown);
    assert(slider_mode(SliderUp, 0) == SliderRing && slider_mode(SliderMiddle, 0) == SliderVibrate && slider_mode(SliderDown, 0) == SliderSilent);
    assert(slider_mode(SliderUp, 1) == SliderSilent && slider_mode(SliderMiddle, 1) == SliderVibrate && slider_mode(SliderDown, 1) == SliderRing);
    puts("PASS: slider samples, positions, hysteresis, debounce, both magnet directions");
}
