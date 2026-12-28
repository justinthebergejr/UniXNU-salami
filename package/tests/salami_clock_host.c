// Host test of SalamiClockCore.h: what is restored at boot and when the offset is written.
#include <assert.h>
#include <stdio.h>
#include "../SalamiClockCore.h"
int main(void) {
  const int64_t now = 1797300000;                 // 2026-12-14
  const uint32_t rtc = 5000000;
  struct sc_record r = {0};
  assert(!sc_restore(&r, rtc));                   // no file
  // First boot: the fixed date, nobody set the clock, nothing is written however long it runs.
  int64_t fixed = 1796200000, base = fixed - rtc;
  for (uint32_t t = 0; t < 100000; t += 30) assert(!sc_should_save(&base, fixed + t, rtc + t, &r));
  // The network sets it: written once, then not again while the clock only runs.
  assert(sc_should_save(&base, now, rtc + 60, &r) == 1 && r.offset == now - (rtc + 60));
  assert(!sc_should_save(&base, now + 30, rtc + 90, &r) && !sc_should_save(&base, now + 31, rtc + 90, &r));
  // Next boot, a day later with the phone off.
  assert(sc_restore(&r, rtc + 60 + 86400) == now + 86400);
  // Damage, a counter that went back, a failed read, and implausible times.
  struct sc_record bad = r; bad.offset ^= 1; assert(!sc_restore(&bad, rtc + 100));
  assert(!sc_restore(&r, rtc) && !sc_restore(&r, 0));
  bad = r; bad.offset = INT64_MAX; bad.check = sc_check(&bad); assert(!sc_restore(&bad, UINT32_MAX));
  bad = r; bad.offset = 0; bad.check = sc_check(&bad); assert(!sc_restore(&bad, rtc + 100));
  base = 0; assert(!sc_should_save(&base, 0, rtc, &r) && !sc_should_save(&base, SC_WALL_MAX, rtc, &r) && !sc_should_save(&base, now, 0, &r));
  // Set back by hand within the range is kept too.
  base = now - rtc; assert(sc_should_save(&base, now - 7200, rtc, &r) && r.offset == now - 7200 - rtc);
  _Static_assert(sizeof(struct sc_record) == 24, "file layout");
  puts("PASS: salami clock restore and save decisions");
}
