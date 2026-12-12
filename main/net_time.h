// Time of day from NTP over Wi-Fi (FR-5.1 .. FR-5.6).
// Wi-Fi runs in station mode and reconnects on its own; SNTP keeps the system
// clock in sync. Network failures are never critical for the station.
#pragma once

#include <climits>
#include <cstddef>
#include <ctime>
#include "esp_err.h"

namespace net_time {

// Starts Wi-Fi and SNTP and returns immediately (does not wait for the
// connection). Returns ESP_ERR_INVALID_STATE if no SSID is configured.
esp_err_t start();

// Fills `out` with the local time. Returns false while the clock has not been
// synchronized yet.
bool local_time(struct tm &out);

// Wi-Fi status for the header icon (FR-5.7): -1 = Wi-Fi not configured or not
// started, 0 = disconnected, 1..3 = connected with weak/fair/good signal.
int wifi_level();

// FR-5.8: RSSI of the access point in dBm, or NO_RSSI while Wi-Fi is not
// connected (or not configured).
constexpr int NO_RSSI = INT_MAX;
int rssi_dbm();

// Link state for the network watchdog (NFR-2.3): associated with the access
// point, and holding an IP address.
bool associated();
bool has_ip();

// NFR-2.4: writes the connections lost since start to `out`, counted per
// disconnection reason, e.g. "3 (reason 6: 2, reason 200: 1), last 420 s ago"
// or "0". Reconnection attempts that fail are not counted; a forced reconnect
// is (reason 8).
void format_drops(char *out, size_t size);

// FR-14.3: the same counts as a JSON object, e.g. {"6":2,"200":1} ("other"
// for an unknown reason); returns the total.
uint32_t drops_json(char *out, size_t size);

// Drops the Wi-Fi association; the usual retry logic connects again.
esp_err_t force_reconnect();

// Section 6.4: the DNS servers in use, as "main, backup <ip>, fallback <ip>",
// with "none" for an empty position. The first two come from DHCP.
constexpr size_t DNS_TEXT_BYTES = 72;
void format_dns(char *out, size_t size);

}  // namespace net_time
