// SPDX-License-Identifier: BSD-2-Clause-Patent
// cc -Wall -Wextra -Werror -o /tmp/t ioa2_meter_host.c && /tmp/t
#include <stdio.h>
#include <stdlib.h>
#include "../Ioa2Meter.h"
#define CHECK(x) do { if (!(x)) { printf("FAIL %d: %s\n", __LINE__, #x); exit(1); } } while (0)
static void run(Ioa2Meter *m, int v, int n) { for (int i = 0; i < n; ++i) ioa2_meter_frame(m, v, -v); }
int main(void) {
    Ioa2Meter m = {0};
    run(&m, 0, 9000); run(&m, 9000, 480);
    CHECK(m.holes == 0 && m.peak == 9000 && m.frames == 9480);      // silence before the song
    run(&m, 0, 63); run(&m, 9000, 10); CHECK(m.holes == 0);
    run(&m, 0, 480); run(&m, 9000, 10); CHECK(m.holes == 1 && m.longest == 480);
    run(&m, 0, 4801); run(&m, 9000, 10); CHECK(m.holes == 1);       // a pause
    run(&m, 100, 10); run(&m, 0, 480); run(&m, 100, 1); CHECK(m.holes == 1);  // a fade
    run(&m, 32767, 3); CHECK(m.clipped == 3);
    run(&m, 9000, 1); run(&m, 0, 100);
    ioa2_meter_restart(&m, 7); CHECK(m.frames == 0 && m.resyncs_before == 7);
    run(&m, 0, 100); run(&m, 9000, 1); CHECK(m.holes == 1 && m.longest == 200);   // across the report
    puts("PASS: ioa2 meter");
    return 0;
}
