#include "settings.h"

#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstring>
#include "esp_log.h"
#include "nvs.h"

static const char *TAG = "settings";

namespace {

constexpr const char *NVS_NAMESPACE = "settings";
constexpr const char *NVS_KEY = "set";
constexpr const char *NVS_KEY_ALARMS = "alarms";
constexpr uint8_t FORMAT = 1;

// Stored in NVS as one blob; a blob of another size or format is ignored.
struct Stored {
    uint8_t format;
    settings::StoredSettings values;
};
// The size written since v2.6.0 (FR-17.2: an update keeps the stored set).
static_assert(sizeof(Stored) == 408, "The stored settings of earlier versions would be ignored");

// FR-17.2: the alarm limits have a key of their own, so the set above is the
// same for versions with and without them. 0.1 units, NO_LIMIT = none.
constexpr int16_t NO_LIMIT = INT16_MIN;
struct StoredAlarms {
    int16_t format;
    int16_t deci[ALARM_VALUES][ALARM_SIDES];
};

struct LimitRange {
    const char *name;
    const char *unit;
    float min, max, margin;
};
constexpr LimitRange LIMIT_RANGES[ALARM_VALUES] = {
    {"temperature", "\xC2\xB0" "C", config::SENSOR_MIN_TEMP_C, config::SENSOR_MAX_TEMP_C, config::ALARM_MARGIN_TEMP_C},
    {"humidity", "%RH", config::SENSOR_MIN_HUM_RH, config::SENSOR_MAX_HUM_RH, config::ALARM_MARGIN_HUM_RH},
    {"pressure", "hPa", config::ALARM_MIN_PRESS_HPA, config::ALARM_MAX_PRESS_HPA, config::ALARM_MARGIN_PRESS_HPA},
};

settings::Settings s_active = {};
bool s_stored = false;

void copy(char *dst, size_t len, const char *src)
{
    snprintf(dst, len, "%s", src);
}

const char *masked(const char *password)
{
    return password[0] ? "***" : "(none)";
}

// FR-17.2: rounds the limits to 0.1 and checks them.
bool validate_limits(AlarmLimits &limits, char *why, size_t len)
{
    for (size_t v = 0; v < ALARM_VALUES; v++) {
        const LimitRange &r = LIMIT_RANGES[v];
        for (float &limit : limits.at[v]) {
            if (std::isnan(limit)) {
                continue;
            }
            if (!(limit >= r.min && limit <= r.max)) {
                snprintf(why, len, "Alarm, %s: %.0f to %.0f %s", r.name, r.min, r.max, r.unit);
                return false;
            }
            limit = roundf(limit * 10) / 10;
        }
        const float lo = limits.at[v][ALARM_MIN], hi = limits.at[v][ALARM_MAX];
        if (!std::isnan(lo) && !std::isnan(hi) && !(lo < hi - 2 * r.margin)) {
            snprintf(why, len, "Alarm, %s: the maximum must be more than %.0f %s above the minimum", r.name,
                     2 * r.margin, r.unit);
            return false;
        }
    }
    return true;
}

// Missing (a set stored before v3.3.0) or unusable: no limits, no alarm.
AlarmLimits load_limits(nvs_handle_t nvs)
{
    AlarmLimits limits;
    StoredAlarms stored = {};
    size_t size = sizeof(stored);
    if (nvs_get_blob(nvs, NVS_KEY_ALARMS, &stored, &size) != ESP_OK) {
        return limits;
    }
    char why[96] = "unknown format";
    if (size == sizeof(stored) && stored.format == FORMAT) {
        for (size_t v = 0; v < ALARM_VALUES; v++) {
            for (size_t s = 0; s < ALARM_SIDES; s++) {
                if (stored.deci[v][s] != NO_LIMIT) {
                    limits.at[v][s] = stored.deci[v][s] / 10.0f;
                }
            }
        }
        if (validate_limits(limits, why, sizeof(why))) {
            return limits;
        }
    }
    ESP_LOGW(TAG, "Stored alarm limits ignored: %s", why);
    return AlarmLimits{};
}

esp_err_t save_limits(nvs_handle_t nvs, const AlarmLimits &limits)
{
    StoredAlarms stored = {};
    stored.format = FORMAT;
    for (size_t v = 0; v < ALARM_VALUES; v++) {
        for (size_t s = 0; s < ALARM_SIDES; s++) {
            const float limit = limits.at[v][s];
            stored.deci[v][s] = std::isnan(limit) ? NO_LIMIT : static_cast<int16_t>(lroundf(limit * 10));
        }
    }
    return nvs_set_blob(nvs, NVS_KEY_ALARMS, &stored, sizeof(stored));
}

}  // namespace

namespace settings {

Settings defaults()
{
    Settings s = {};
    copy(s.wifi_ssid, sizeof(s.wifi_ssid), config::WIFI_SSID);
    copy(s.wifi_password, sizeof(s.wifi_password), config::WIFI_PASSWORD);
    copy(s.mqtt_uri, sizeof(s.mqtt_uri), config::MQTT_BROKER_URI);
    copy(s.mqtt_username, sizeof(s.mqtt_username), config::MQTT_USERNAME);
    copy(s.mqtt_password, sizeof(s.mqtt_password), config::MQTT_PASSWORD);
    // FR-10.2: longer names are cut.
    if (strlen(config::DEVICE_NAME) > config::DEVICE_NAME_MAX) {
        ESP_LOGW(TAG, "Device name longer than %u characters, cut", static_cast<unsigned>(config::DEVICE_NAME_MAX));
    }
    copy(s.name, sizeof(s.name), config::DEVICE_NAME);
    s.altitude_m = config::ALTITUDE_M;
    copy(s.metar, sizeof(s.metar), config::METAR_STATION);
    for (char *c = s.metar; *c; c++) {
        *c = static_cast<char>(toupper(static_cast<unsigned char>(*c)));
    }
    return s;
}

void init()
{
    s_active = defaults();
    s_stored = false;

    nvs_handle_t nvs;
    if (nvs_open(NVS_NAMESPACE, NVS_READONLY, &nvs) == ESP_OK) {
        Stored stored = {};
        size_t size = sizeof(stored);
        const esp_err_t err = nvs_get_blob(nvs, NVS_KEY, &stored, &size);
        if (err == ESP_OK && size == sizeof(stored) && stored.format == FORMAT) {
            // Terminate every string, whatever the flash holds.
            StoredSettings &v = stored.values;
            v.wifi_ssid[sizeof(v.wifi_ssid) - 1] = '\0';
            v.wifi_password[sizeof(v.wifi_password) - 1] = '\0';
            v.mqtt_uri[sizeof(v.mqtt_uri) - 1] = '\0';
            v.mqtt_username[sizeof(v.mqtt_username) - 1] = '\0';
            v.mqtt_password[sizeof(v.mqtt_password) - 1] = '\0';
            v.name[sizeof(v.name) - 1] = '\0';
            v.metar[sizeof(v.metar) - 1] = '\0';
            static_cast<StoredSettings &>(s_active) = v;
            s_active.alarm_limits = load_limits(nvs);
            s_stored = true;
        } else if (err == ESP_OK) {
            ESP_LOGW(TAG, "Stored settings of another format ignored, using menuconfig");
        }
        nvs_close(nvs);
    }
    ESP_LOGI(TAG, "Settings: %s", source_name());
}

const Settings &get() { return s_active; }

const char *source_name() { return s_stored ? "stored" : "menuconfig"; }

bool stored() { return s_stored; }

bool validate(Settings &s, char *why, size_t len)
{
    const size_t ssid = strlen(s.wifi_ssid);
    const size_t pass = strlen(s.wifi_password);
    const size_t uri = strlen(s.mqtt_uri);
    for (char *c = s.metar; *c; c++) {
        *c = static_cast<char>(toupper(static_cast<unsigned char>(*c)));
    }
    if (ssid == 0 || ssid > config::SETTINGS_SSID_MAX) {
        snprintf(why, len, "Wi-Fi network: 1 to %u bytes", static_cast<unsigned>(config::SETTINGS_SSID_MAX));
    } else if (pass != 0 && (pass < config::SETTINGS_WIFI_PASS_MIN || pass > config::SETTINGS_WIFI_PASS_MAX)) {
        snprintf(why, len, "Wi-Fi password: empty or %u to %u characters",
                 static_cast<unsigned>(config::SETTINGS_WIFI_PASS_MIN),
                 static_cast<unsigned>(config::SETTINGS_WIFI_PASS_MAX));
    } else if (uri > config::SETTINGS_MQTT_URI_MAX ||
               (uri != 0 && strncmp(s.mqtt_uri, "mqtt://", 7) != 0 && strncmp(s.mqtt_uri, "mqtts://", 8) != 0)) {
        snprintf(why, len, "MQTT broker: empty, or mqtt://... or mqtts://..., up to %u characters",
                 static_cast<unsigned>(config::SETTINGS_MQTT_URI_MAX));
    } else if (strlen(s.mqtt_username) > config::SETTINGS_MQTT_USER_MAX ||
               strlen(s.mqtt_password) > config::SETTINGS_MQTT_PASS_MAX) {
        snprintf(why, len, "MQTT user name and password: up to %u characters",
                 static_cast<unsigned>(config::SETTINGS_MQTT_USER_MAX));
    } else if (strlen(s.name) > config::DEVICE_NAME_MAX) {
        snprintf(why, len, "Name: up to %u characters", static_cast<unsigned>(config::DEVICE_NAME_MAX));
    } else if (s.altitude_m < config::SETTINGS_ALTITUDE_MIN_M || s.altitude_m > config::SETTINGS_ALTITUDE_MAX_M) {
        snprintf(why, len, "Altitude: %d to %d m", config::SETTINGS_ALTITUDE_MIN_M, config::SETTINGS_ALTITUDE_MAX_M);
    } else if (s.metar[0] != '\0' &&
               (strlen(s.metar) != 4 || !isalpha(static_cast<unsigned char>(s.metar[0])) ||
                !isalpha(static_cast<unsigned char>(s.metar[1])) || !isalpha(static_cast<unsigned char>(s.metar[2])) ||
                !isalpha(static_cast<unsigned char>(s.metar[3])))) {
        snprintf(why, len, "METAR airport: empty or 4 letters (ICAO code)");
    } else {
        return validate_limits(s.alarm_limits, why, len);
    }
    return false;
}

esp_err_t save(const Settings &s)
{
    Stored stored = {};
    stored.format = FORMAT;
    stored.values = s;
    nvs_handle_t nvs;
    esp_err_t err = nvs_open(NVS_NAMESPACE, NVS_READWRITE, &nvs);
    if (err != ESP_OK) {
        return err;
    }
    err = nvs_set_blob(nvs, NVS_KEY, &stored, sizeof(stored));
    if (err == ESP_OK) {
        err = save_limits(nvs, s.alarm_limits);
    }
    if (err == ESP_OK) {
        err = nvs_commit(nvs);
    }
    nvs_close(nvs);
    if (err == ESP_OK) {
        // The passwords are never logged (FR-12.4).
        ESP_LOGI(TAG, "Settings stored: Wi-Fi \"%s\", MQTT broker %s, name \"%s\", altitude %ld m, METAR %s",
                 s.wifi_ssid, s.mqtt_uri[0] ? s.mqtt_uri : "(off)", s.name, static_cast<long>(s.altitude_m),
                 s.metar[0] ? s.metar : "(off)");
    }
    return err;
}

esp_err_t clear()
{
    nvs_handle_t nvs;
    esp_err_t err = nvs_open(NVS_NAMESPACE, NVS_READWRITE, &nvs);
    if (err != ESP_OK) {
        return err;
    }
    err = nvs_erase_key(nvs, NVS_KEY);
    if (err == ESP_ERR_NVS_NOT_FOUND) {
        err = ESP_OK;  // nothing stored
    }
    if (err == ESP_OK) {
        err = nvs_erase_key(nvs, NVS_KEY_ALARMS);
        if (err == ESP_ERR_NVS_NOT_FOUND) {
            err = ESP_OK;  // stored before v3.3.0
        }
    }
    if (err == ESP_OK) {
        err = nvs_commit(nvs);
    }
    nvs_close(nvs);
    if (err == ESP_OK) {
        ESP_LOGI(TAG, "Stored settings erased, menuconfig values apply after the restart");
    }
    return err;
}

void print()
{
    const Settings &s = s_active;
    printf("Settings (%s):\n", source_name());
    printf("  Wi-Fi network: \"%s\", password %s\n", s.wifi_ssid, masked(s.wifi_password));
    if (s.mqtt_uri[0]) {
        printf("  MQTT broker: %s, user \"%s\", password %s\n", s.mqtt_uri, s.mqtt_username, masked(s.mqtt_password));
    } else {
        printf("  MQTT broker: (off)\n");
    }
    printf("  Name: \"%s\", altitude %ld m, METAR airport %s\n", s.name, static_cast<long>(s.altitude_m),
           s.metar[0] ? s.metar : "(off)");
    print_alarm_limits("  Alarm limits: ");
}

void print_alarm_limits(const char *label)
{
    const AlarmLimits &limits = s_active.alarm_limits;
    printf("%s", label);
    const char *comma = "";
    for (size_t v = 0; v < ALARM_VALUES; v++) {
        const float lo = limits.at[v][ALARM_MIN], hi = limits.at[v][ALARM_MAX];
        if (std::isnan(lo) && std::isnan(hi)) {
            continue;
        }
        printf("%s%s", comma, LIMIT_RANGES[v].name);
        if (!std::isnan(lo)) {
            printf(" min %.1f", lo);
        }
        if (!std::isnan(hi)) {
            printf(" max %.1f", hi);
        }
        printf(" %s", LIMIT_RANGES[v].unit);
        comma = ", ";
    }
    printf("%s\n", limits.any() ? "" : "(none)");
}

}  // namespace settings
