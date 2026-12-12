#include "net_time.h"

#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <sys/time.h>
#include "config.h"
#include "esp_event.h"
#include "esp_log.h"
#include "esp_netif.h"
#include "esp_netif_sntp.h"
#include "esp_private/wifi.h"  // esp_wifi_internal_set_fix_rate
#include "esp_timer.h"
#include "esp_wifi.h"
#include "freertos/FreeRTOS.h"
#include "freertos/timers.h"
#include "nvs_flash.h"
#include "settings.h"

static const char *TAG = "net_time";

namespace {

std::atomic<bool> s_synced{false};
std::atomic<bool> s_started{false};
std::atomic<bool> s_connected{false};   // has an IP address
std::atomic<bool> s_associated{false};  // associated with the access point
TimerHandle_t s_retry_timer = nullptr;

// NFR-2.4: connections lost since start, per disconnection reason. Written
// only by the event task. A slot's reason is set before its count, so a reader
// that sees a count also sees the reason. The last slot has reason 0 (not a
// Wi-Fi reason) and sums whatever does not fit.
struct DropSlot {
    std::atomic<uint16_t> reason{0};
    std::atomic<uint32_t> count{0};
};
DropSlot s_drops[config::WIFI_DROP_REASONS];
std::atomic<int64_t> s_last_drop_us{0};  // esp_timer time

const char *auth_text(wifi_auth_mode_t mode)
{
    switch (mode) {
    case WIFI_AUTH_OPEN:           return "open";
    case WIFI_AUTH_WEP:            return "WEP";
    case WIFI_AUTH_WPA_PSK:        return "WPA";
    case WIFI_AUTH_WPA2_PSK:       return "WPA2";
    case WIFI_AUTH_WPA_WPA2_PSK:   return "WPA/WPA2";
    case WIFI_AUTH_WPA3_PSK:       return "WPA3";
    case WIFI_AUTH_WPA2_WPA3_PSK:  return "WPA2/WPA3";
    default:                       return "other";
    }
}

// Names of the disconnection reasons seen with this station's routers.
const char *reason_text(uint8_t reason)
{
    switch (reason) {
    case WIFI_REASON_AUTH_EXPIRE:                   return "access point did not answer authentication";
    case WIFI_REASON_AUTH_LEAVE:                    return "deauthenticated by the access point";
    case WIFI_REASON_DISASSOC_DUE_TO_INACTIVITY:    return "inactivity";
    case WIFI_REASON_ASSOC_TOOMANY:                 return "access point full";
    case WIFI_REASON_CLASS2_FRAME_FROM_NONAUTH_STA: return "access point lost the authentication";
    case WIFI_REASON_CLASS3_FRAME_FROM_NONASSOC_STA:return "access point lost the association";
    case WIFI_REASON_ASSOC_LEAVE:                   return "disassociated";
    case WIFI_REASON_4WAY_HANDSHAKE_TIMEOUT:        return "WPA handshake timed out (password?)";
    case WIFI_REASON_MISSING_ACKS:                  return "too many frames lost";
    case WIFI_REASON_BEACON_TIMEOUT:                return "access point not heard";
    case WIFI_REASON_NO_AP_FOUND:                   return "network not found";
    case WIFI_REASON_AUTH_FAIL:                     return "authentication failed";
    case WIFI_REASON_ASSOC_FAIL:                    return "association failed";
    case WIFI_REASON_HANDSHAKE_TIMEOUT:             return "handshake timed out";
    case WIFI_REASON_CONNECTION_FAIL:               return "connection failed";
    default:                                        return "see ESP-IDF wifi_err_reason_t";
    }
}

// NFR-2.3: logs which access point was chosen, to diagnose a weak or
// unstable link from the serial console.
void log_connection(const wifi_event_sta_connected_t *info)
{
    wifi_ap_record_t ap = {};
    const bool have_ap = esp_wifi_sta_get_ap_info(&ap) == ESP_OK;
    const char *width = (config::WIFI_PROTOCOLS & WIFI_PROTOCOL_11N) == 0 ? "20 MHz"
                        : have_ap && ap.second != WIFI_SECOND_CHAN_NONE   ? "HT40"
                                                                          : "HT20";
    ESP_LOGI(TAG, "Associated with \"%.*s\" (%02x:%02x:%02x:%02x:%02x:%02x), channel %u %s, %s, %d dBm",
             info->ssid_len, reinterpret_cast<const char *>(info->ssid), info->bssid[0], info->bssid[1],
             info->bssid[2], info->bssid[3], info->bssid[4], info->bssid[5], info->channel,
             width, auth_text(info->authmode), have_ap ? ap.rssi : 0);
}

void count_drop(uint16_t reason)
{
    const size_t last = config::WIFI_DROP_REASONS - 1;
    size_t i = 0;
    while (i < last && s_drops[i].count != 0 && s_drops[i].reason != reason) {
        i++;
    }
    if (i < last) {
        s_drops[i].reason = reason;
    }
    s_drops[i].count++;
    s_last_drop_us = esp_timer_get_time();
}

void retry_connect(TimerHandle_t)
{
    esp_wifi_connect();
}

void on_event(void *, esp_event_base_t base, int32_t id, void *data)
{
    if (base == WIFI_EVENT && id == WIFI_EVENT_STA_START) {
        esp_wifi_connect();
    } else if (base == WIFI_EVENT && id == WIFI_EVENT_STA_CONNECTED) {
        s_associated = true;
        log_connection(static_cast<wifi_event_sta_connected_t *>(data));
    } else if (base == WIFI_EVENT && id == WIFI_EVENT_STA_DISCONNECTED) {
        // FR-5.5: keep trying, but not in a tight loop.
        s_connected = false;
        const bool was_associated = s_associated.exchange(false);
        // NFR-2.3: which access point and why, since the Wi-Fi driver's own
        // messages are not logged (WIFI_DRIVER_LOG_LEVEL).
        const auto *info = static_cast<wifi_event_sta_disconnected_t *>(data);
        // Each failed reconnection attempt raises this event too; only a lost
        // connection counts as a drop.
        if (was_associated) {
            count_drop(info->reason);
        }
        ESP_LOGW(TAG, "Wi-Fi disconnected from \"%.*s\" (%02x:%02x:%02x:%02x:%02x:%02x, %d dBm): reason %d, %s; "
                 "retrying in %lu ms",
                 info->ssid_len, reinterpret_cast<const char *>(info->ssid), info->bssid[0], info->bssid[1],
                 info->bssid[2], info->bssid[3], info->bssid[4], info->bssid[5], info->rssi, info->reason,
                 reason_text(info->reason), static_cast<unsigned long>(config::WIFI_RETRY_DELAY_MS));
        xTimerStart(s_retry_timer, 0);
    } else if (base == IP_EVENT && id == IP_EVENT_STA_GOT_IP) {
        const auto *info = static_cast<ip_event_got_ip_t *>(data);
        char dns[net_time::DNS_TEXT_BYTES];
        net_time::format_dns(dns, sizeof(dns));
        ESP_LOGI(TAG, "Wi-Fi connected, IP " IPSTR ", DNS %s", IP2STR(&info->ip_info.ip), dns);
        s_connected = true;
    }
}

void on_time_sync(struct timeval *)
{
    if (!s_synced.exchange(true)) {
        ESP_LOGI(TAG, "Time synchronized via NTP");
    }
}

esp_err_t init_nvs()
{
    esp_err_t err = nvs_flash_init();
    if (err == ESP_ERR_NVS_NO_FREE_PAGES || err == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        ESP_ERROR_CHECK(nvs_flash_erase());
        err = nvs_flash_init();
    }
    return err;
}

}  // namespace

namespace net_time {

esp_err_t start()
{
    // FR-5.2: local time zone for localtime().
    setenv("TZ", config::TIMEZONE, 1);
    tzset();

    if (settings::get().wifi_ssid[0] == '\0') {
        ESP_LOGW(TAG, "Wi-Fi SSID not configured, time of day disabled");
        return ESP_ERR_INVALID_STATE;
    }

    esp_log_level_set("wifi", config::WIFI_DRIVER_LOG_LEVEL);

    esp_err_t err = init_nvs();
    if (err != ESP_OK) {
        return err;
    }
    if ((err = esp_netif_init()) != ESP_OK ||
        (err = esp_event_loop_create_default()) != ESP_OK) {
        return err;
    }
    esp_netif_create_default_wifi_sta();

    s_retry_timer = xTimerCreate("wifiRetry", pdMS_TO_TICKS(config::WIFI_RETRY_DELAY_MS),
                                 pdFALSE, nullptr, retry_connect);
    if (s_retry_timer == nullptr) {
        return ESP_ERR_NO_MEM;
    }

    wifi_init_config_t init_cfg = WIFI_INIT_CONFIG_DEFAULT();
    if ((err = esp_wifi_init(&init_cfg)) != ESP_OK ||
        (err = esp_event_handler_register(WIFI_EVENT, ESP_EVENT_ANY_ID, on_event, nullptr)) != ESP_OK ||
        (err = esp_event_handler_register(IP_EVENT, IP_EVENT_STA_GOT_IP, on_event, nullptr)) != ESP_OK) {
        return err;
    }

    wifi_config_t wifi_cfg = {};
    strlcpy(reinterpret_cast<char *>(wifi_cfg.sta.ssid), settings::get().wifi_ssid, sizeof(wifi_cfg.sta.ssid));
    strlcpy(reinterpret_cast<char *>(wifi_cfg.sta.password), settings::get().wifi_password,
            sizeof(wifi_cfg.sta.password));
    wifi_cfg.sta.threshold.authmode = settings::get().wifi_password[0] ? WIFI_AUTH_WPA2_PSK : WIFI_AUTH_OPEN;
    // NFR-2.3: a mesh offers the same network from several nodes; scan all
    // channels and take the strongest instead of the first one found.
    wifi_cfg.sta.scan_method = WIFI_ALL_CHANNEL_SCAN;
    wifi_cfg.sta.sort_method = WIFI_CONNECT_AP_BY_SIGNAL;

    if ((err = esp_wifi_set_mode(WIFI_MODE_STA)) != ESP_OK ||
        (err = esp_wifi_set_config(WIFI_IF_STA, &wifi_cfg)) != ESP_OK ||
        (err = esp_wifi_set_protocol(WIFI_IF_STA, config::WIFI_PROTOCOLS)) != ESP_OK ||
        (err = esp_wifi_start()) != ESP_OK) {
        return err;
    }
    s_started = true;

    // Section 6.4: low, stable rates. Not critical: without the fixed rate
    // the driver chooses the rate itself.
    if ((err = esp_wifi_internal_set_fix_rate(WIFI_IF_STA, true, config::WIFI_TX_RATE)) != ESP_OK) {
        ESP_LOGW(TAG, "Fixed Wi-Fi rate not set: %s", esp_err_to_name(err));
    }

    // NFR-2.3: power save can make the station deaf with some routers.
    if ((err = esp_wifi_set_ps(config::WIFI_POWER_SAVE ? WIFI_PS_MIN_MODEM : WIFI_PS_NONE)) != ESP_OK) {
        return err;
    }
    ESP_LOGI(TAG, "Wi-Fi power save %s", config::WIFI_POWER_SAVE ? "on (modem sleep)" : "off");

    // FR-5.1: SNTP retries and re-syncs periodically on its own.
    esp_sntp_config_t sntp_cfg = ESP_NETIF_SNTP_DEFAULT_CONFIG(config::NTP_SERVER);
    sntp_cfg.sync_cb = on_time_sync;
    err = esp_netif_sntp_init(&sntp_cfg);
    if (err == ESP_OK) {
        ESP_LOGI(TAG, "Connecting to Wi-Fi \"%s\", NTP server %s", settings::get().wifi_ssid, config::NTP_SERVER);
    }
    return err;
}

bool local_time(struct tm &out)
{
    if (!s_synced) {
        return false;
    }
    const time_t now = time(nullptr);
    localtime_r(&now, &out);
    return true;
}

int wifi_level()
{
    if (!s_started) {
        return -1;
    }
    wifi_ap_record_t ap;
    if (!s_connected || esp_wifi_sta_get_ap_info(&ap) != ESP_OK) {
        return 0;
    }
    if (ap.rssi >= config::WIFI_RSSI_GOOD_DBM) {
        return 3;
    }
    return ap.rssi >= config::WIFI_RSSI_FAIR_DBM ? 2 : 1;
}

int rssi_dbm()
{
    wifi_ap_record_t ap;
    if (!s_started || !s_connected || esp_wifi_sta_get_ap_info(&ap) != ESP_OK) {
        return NO_RSSI;
    }
    return ap.rssi;
}

void format_drops(char *out, size_t size)
{
    uint32_t total = 0;
    for (const DropSlot &slot : s_drops) {
        total += slot.count;
    }
    int len = snprintf(out, size, "%lu", static_cast<unsigned long>(total));
    if (total == 0) {
        return;
    }

    const char *separator = " (";
    for (const DropSlot &slot : s_drops) {
        const uint32_t count = slot.count;
        if (count != 0 && len < static_cast<int>(size)) {
            const uint16_t reason = slot.reason;
            len += reason != 0
                ? snprintf(out + len, size - len, "%sreason %u: %lu", separator, reason,
                           static_cast<unsigned long>(count))
                : snprintf(out + len, size - len, "%sother: %lu", separator, static_cast<unsigned long>(count));
            separator = ", ";
        }
    }
    if (len < static_cast<int>(size)) {
        const int64_t age_s = (esp_timer_get_time() - s_last_drop_us) / 1000000;
        snprintf(out + len, size - len, "), last %lld s ago", age_s);
    }
}

uint32_t drops_json(char *out, size_t size)
{
    uint32_t total = 0;
    int len = snprintf(out, size, "{");
    for (const DropSlot &slot : s_drops) {
        const uint32_t count = slot.count;
        if (count == 0 || len < 0 || len >= static_cast<int>(size)) {
            continue;
        }
        total += count;
        const uint16_t reason = slot.reason;
        const char *comma = len > 1 ? "," : "";
        len += reason != 0 ? snprintf(out + len, size - len, "%s\"%u\":%lu", comma, reason, static_cast<unsigned long>(count))
                           : snprintf(out + len, size - len, "%s\"other\":%lu", comma, static_cast<unsigned long>(count));
    }
    if (len >= 0 && len < static_cast<int>(size)) {
        snprintf(out + len, size - len, "}");
    }
    return total;
}

bool associated() { return s_associated; }

bool has_ip() { return s_connected; }

void format_dns(char *out, size_t size)
{
    esp_netif_t *netif = esp_netif_get_handle_from_ifkey("WIFI_STA_DEF");
    const esp_netif_dns_type_t types[] = {ESP_NETIF_DNS_MAIN, ESP_NETIF_DNS_BACKUP, ESP_NETIF_DNS_FALLBACK};
    char text[3][16];
    for (size_t i = 0; i < 3; i++) {
        esp_netif_dns_info_t dns = {};
        strlcpy(text[i], "none", sizeof(text[i]));
        if (netif != nullptr && esp_netif_get_dns_info(netif, types[i], &dns) == ESP_OK &&
            dns.ip.type == ESP_IPADDR_TYPE_V4 && dns.ip.u_addr.ip4.addr != 0) {
            esp_ip4addr_ntoa(&dns.ip.u_addr.ip4, text[i], sizeof(text[i]));
        }
    }
    snprintf(out, size, "%s, backup %s, fallback %s", text[0], text[1], text[2]);
}

esp_err_t force_reconnect()
{
    if (!s_started) {
        return ESP_ERR_INVALID_STATE;
    }
    return esp_wifi_disconnect();  // -> WIFI_EVENT_STA_DISCONNECTED -> retry
}

}  // namespace net_time
