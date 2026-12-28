// SPDX-License-Identifier: BSD-2-Clause-Patent
// The signal values and the two requests wifid's auto-join depends on (WifiNet.cpp, sheng-wifi-join=1), apart from the driver so a host
// test can run them. A signal of 0 dBm is this station's "not measured", never a reading; iOS takes it as one.
#ifndef SALAMI_WIFI_SIGNAL_H
#define SALAMI_WIFI_SIGNAL_H
#include <stdint.h>

#define WIFI_NOISE_DBM (-95)
#define WIFI_UNKNOWN_DBM (-60)   // connected, but nothing measured yet

// The first real measurement of: the station now, the scan record of its access point, the last one seen.
static inline int32_t wifi_signal(int32_t now, int32_t scanned, int32_t last) {
  return now < 0 ? now : scanned < 0 ? scanned : last < 0 ? last : WIFI_UNKNOWN_DBM;
}
static inline uint16_t wifi_snr(int32_t dbm) {return (uint16_t)(dbm < 0 && dbm > WIFI_NOISE_DBM ? dbm - WIFI_NOISE_DBM : 0);}

// Request 106 (get, 16 bytes; wifid's RSSI_MIN, RSSI_MAX and RSSI_THRESHOLD). Refused, wifid keeps a threshold of 0 dBm, below which every
// network is.
struct wifi_rssi_bounds {uint32_t version; int32_t min, max, threshold;};
static inline struct wifi_rssi_bounds wifi_bounds(void) {
  const struct wifi_rssi_bounds b = {1u, -100, 0, -80};
  return b;
}
// A scan record's TIMESTAMP: CLOCK_MONOTONIC_RAW in ns when the network was heard. CoreWiFi's age is now minus this, so 0 reads as the
// whole uptime, and every request with a maximum age (auto-join: 10 s) drops the record.
static inline uint64_t wifi_heard_at(uint64_t now_ns, uint32_t age_ms) {
  const uint64_t age = (uint64_t)age_ms * 1000000u;
  return age < now_ns ? now_ns - age : 1u;
}
// Request 564 (set, 33 bytes): the events a client monitors, a switch and one bit per event. Every event is posted anyway, so it is only
// acknowledged; refused, wifid stops setting up its network notifications.
struct wifi_event_filter {uint8_t enable, mask[32];};
#endif
