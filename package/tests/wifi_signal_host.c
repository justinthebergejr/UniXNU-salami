// Host test of WifiSignal.h: 0 dBm never reaches iOS as a reading.
#include <assert.h>
#include <stddef.h>
#include <stdio.h>
#include "../WifiSignal.h"
int main(void) {
  assert(wifi_signal(-41, -70, -50) == -41 && wifi_signal(0, -70, -50) == -70 && wifi_signal(0, 0, -50) == -50 && wifi_signal(0, 0, 0) == -60);
  for (int now = -100; now <= 5; ++now) for (int scanned = -100; scanned <= 5; ++scanned) assert(wifi_signal(now, scanned, 0) < 0);
  assert(wifi_snr(-41) == 54 && wifi_snr(-95) == 0 && wifi_snr(-120) == 0 && wifi_snr(0) == 0);
  const struct wifi_rssi_bounds b = wifi_bounds();
  assert(b.version == 1 && b.min < b.threshold && b.threshold < b.max && sizeof b == 16 && offsetof(struct wifi_rssi_bounds, threshold) == 12);
  assert(sizeof(struct wifi_event_filter) == 33);
  // CoreWiFi: age in ms = (now - timestamp) / 1000000
  const uint64_t now = 123275000000u;
  assert((now - wifi_heard_at(now, 0)) / 1000000u == 0 && (now - wifi_heard_at(now, 9500)) / 1000000u == 9500);
  assert(wifi_heard_at(now, 200000) == 1 && wifi_heard_at(now, UINT32_MAX) == 1);
  puts("PASS: Wi-Fi signal values and auto-join requests");
}
