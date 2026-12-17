#include "telemetry.h"

#include <atomic>
#include <cinttypes>
#include <cstdio>
#include <cstring>
#include "config.h"
#include "esp_crt_bundle.h"
#include "esp_event.h"
#include "esp_log.h"
#include "esp_netif.h"
#include "esp_tls_errors.h"
#include "esp_wifi.h"
#include "freertos/FreeRTOS.h"
#include "freertos/timers.h"
#include "forecast.h"
#include "health.h"
#include "identity.h"
#include "metar.h"
#include "net_time.h"
#include "quality.h"
#include "replay.h"
#include "settings.h"
#include "mbedtls/x509_crt.h"

static const char *TAG = "telemetry";

namespace {

// FR-6.5: the client does not reconnect on its own (disable_auto_reconnect).
// This module retries every MQTT_RECONNECT_MS while Wi-Fi has an IP address,
// does not try at all while Wi-Fi is down, and reconnects at once when the
// IP address comes back.
esp_mqtt_client_handle_t s_client = nullptr;
char s_data_topic[48] = "";     // FR-14.1: .../data/<index>, without the index
char s_v2_data_topic[48] = "";  // FR-14.1: .../data, cleared on every connection
char s_info_topic[48] = "";
char s_status_topic[48] = "";
char s_metar_topic[48] = "";
char s_health_topic[48] = "";
TimerHandle_t s_retry_timer = nullptr;
std::atomic<bool> s_client_started{false};
std::atomic<bool> s_connected{false};
std::atomic<bool> s_has_ip{false};

void reconnect_now()
{
    // Only acts while the client waits for a reconnection; otherwise the next
    // MQTT_EVENT_DISCONNECTED schedules the retry.
    esp_mqtt_client_reconnect(s_client);
}

void on_retry_timer(TimerHandle_t)
{
    if (s_has_ip) {
        reconnect_now();
    }
}

void on_mqtt_event(void *, esp_event_base_t, int32_t id, void *data)
{
    switch (static_cast<esp_mqtt_event_id_t>(id)) {
    case MQTT_EVENT_CONNECTED:
        ESP_LOGI(TAG, "Connected to MQTT broker %s as \"%s\" (%s)", settings::get().mqtt_uri,
                 identity::device_id(), telemetry::encrypted() ? "TLS" : "unencrypted");
        s_connected = true;
        // FR-6.7: replaces the last will "offline" of a previous connection.
        esp_mqtt_client_publish(s_client, s_status_topic, config::MQTT_STATUS_ONLINE, 0, config::MQTT_QOS, true);
        // FR-14.1: removes the last v2 reading (empty retained message), so a
        // subscriber of the v2 topic does not take it for a current one.
        esp_mqtt_client_publish(s_client, s_v2_data_topic, "", 0, config::MQTT_QOS, true);
        telemetry::publish_info();
        telemetry::publish_health();  // FR-14.3
        break;
    case MQTT_EVENT_DISCONNECTED: {
        // Also sent after every failed connection attempt.
        const bool was_connected = s_connected.exchange(false);
        replay::on_connection(false);  // FR-16.4
        if (s_has_ip) {
            xTimerReset(s_retry_timer, 0);
            if (was_connected) {
                ESP_LOGW(TAG, "Disconnected from MQTT broker, retrying in %lu ms",
                         static_cast<unsigned long>(config::MQTT_RECONNECT_MS));
            }
        } else if (was_connected) {
            ESP_LOGW(TAG, "Disconnected from MQTT broker, waiting for Wi-Fi");
        }
        break;
    }
    case MQTT_EVENT_PUBLISHED:  // PUBACK of a QoS 1 message
        replay::on_confirmed(static_cast<esp_mqtt_event_handle_t>(data)->msg_id);
        break;
    case MQTT_EVENT_ERROR: {
        // FR-6.8: the cause, including a refused certificate.
        char cause[config::MQTT_ERROR_TEXT_BYTES];
        telemetry::describe_error(static_cast<esp_mqtt_event_handle_t>(data)->error_handle, cause, sizeof(cause));
        ESP_LOGW(TAG, "MQTT connection error: %s", cause);
        break;
    }
    default:
        break;
    }
}

// The broker can only be reached once Wi-Fi has an IP address, so the client
// is started on the first IP_EVENT_STA_GOT_IP instead of at boot; on later
// ones it reconnects without waiting for the retry timer.
void on_got_ip(void *, esp_event_base_t, int32_t, void *)
{
    s_has_ip = true;
    if (!s_client_started.exchange(true)) {
        const esp_err_t err = esp_mqtt_client_start(s_client);
        if (err != ESP_OK) {
            ESP_LOGW(TAG, "MQTT client start failed: %s", esp_err_to_name(err));
            s_client_started = false;
        }
    } else {
        xTimerStop(s_retry_timer, 0);
        reconnect_now();
    }
}

void on_wifi_lost(void *, esp_event_base_t, int32_t, void *)
{
    s_has_ip = false;
    xTimerStop(s_retry_timer, 0);
}

constexpr size_t DATA_BYTES = 480;  // buffer of a data message

// FR-6.3, FR-10.4, FR-14.1, FR-14.2: a data message with the interface
// version, the device and sensor identifiers and the sensor position, the
// sea-level pressure (FR-11.2) and the dew point (FR-11.3), left out when
// there is none. The time is left out until the clock is synchronized.
// `replayed` marks a reading from the history (FR-16.3); `extra` holds more
// fields, each with its leading comma. Returns the length, like snprintf.
int data_json(char *buf, size_t len, const Bme280Data &data, time_t sample_time, unsigned index,
              const char *sensor_id, bool replayed, const char *extra)
{
    char time_field[32] = "";
    if (sample_time != 0) {
        snprintf(time_field, sizeof(time_field), "\"time\":%" PRId64 ",", static_cast<int64_t>(sample_time));
    }
    char dew_field[24] = "";
    float dew = 0;
    if (quality::dew_point(data.temperature_c, data.humidity_rh, dew)) {
        snprintf(dew_field, sizeof(dew_field), ",\"dew_point_c\":%.2f", dew);
    }
    return snprintf(buf, len,
                    "{\"schema\":%d,\"device_id\":\"%s\",\"sensor_id\":\"%s\",\"index\":%u,%s%s"
                    "\"temperature_c\":%.2f,\"humidity_rh\":%.2f,\"pressure_hpa\":%.2f,"
                    "\"pressure_msl_hpa\":%.2f%s%s}",
                    config::MQTT_SCHEMA, identity::device_id(), sensor_id, index, time_field,
                    replayed ? "\"replayed\":true," : "", data.temperature_c, data.humidity_rh, data.pressure_hpa,
                    quality::to_msl(data.pressure_hpa), dew_field, extra);
}

const char *refusal_text(int code)
{
    switch (code) {
    case MQTT_CONNECTION_REFUSE_PROTOCOL:           return "protocol version not accepted";
    case MQTT_CONNECTION_REFUSE_ID_REJECTED:        return "client ID rejected";
    case MQTT_CONNECTION_REFUSE_SERVER_UNAVAILABLE: return "server unavailable";
    case MQTT_CONNECTION_REFUSE_BAD_USERNAME:       return "wrong user name or password";
    case MQTT_CONNECTION_REFUSE_NOT_AUTHORIZED:     return "not authorized";
    default:                                        return "refused";
    }
}

}  // namespace

namespace telemetry {

bool uses_tls(const char *uri)
{
    return strncmp(uri, "mqtts://", 8) == 0;
}

void configure_tls(esp_mqtt_client_config_t &cfg, const char *uri)
{
    if (uses_tls(uri)) {
        // FR-6.8: chain up to a root of the bundle, and a certificate issued
        // for the host of the URI (ESP-TLS checks the name by default). The
        // validity dates are not checked (CONFIG_MBEDTLS_HAVE_TIME_DATE off),
        // so the connection does not wait for the time sync.
        cfg.broker.verification.crt_bundle_attach = esp_crt_bundle_attach;
    }
}

void describe_error(const esp_mqtt_error_codes_t *error, char *text, size_t len)
{
    if (error == nullptr || error->error_type == MQTT_ERROR_TYPE_NONE) {
        snprintf(text, len, "not reached");
        return;
    }
    if (error->error_type == MQTT_ERROR_TYPE_CONNECTION_REFUSED) {
        snprintf(text, len, "refused: %s", refusal_text(error->connect_return_code));
        return;
    }
    if (error->error_type != MQTT_ERROR_TYPE_TCP_TRANSPORT) {
        snprintf(text, len, "error type %d", static_cast<int>(error->error_type));
        return;
    }
    if (error->esp_tls_cert_verify_flags != 0) {
        // One line per failed check, e.g. "The certificate Common Name (CN)
        // does not match with the expected CN"; joined with "; ".
        char info[160] = "";
        mbedtls_x509_crt_verify_info(info, sizeof(info), "", static_cast<uint32_t>(error->esp_tls_cert_verify_flags));
        size_t n = strlen(info);
        while (n > 0 && (info[n - 1] == '\n' || info[n - 1] == ' ')) {
            info[--n] = '\0';
        }
        char joined[160];
        size_t j = 0;
        for (size_t i = 0; i < n && j + 3 < sizeof(joined); ++i) {
            if (info[i] == '\n') {
                joined[j++] = ';';
                joined[j++] = ' ';
            } else {
                joined[j++] = info[i];
            }
        }
        joined[j] = '\0';
        snprintf(text, len, "certificate not accepted: %s (flags 0x%x)", joined,
                 static_cast<unsigned>(error->esp_tls_cert_verify_flags));
        return;
    }
    switch (error->esp_tls_last_esp_err) {
    case ESP_ERR_ESP_TLS_CANNOT_RESOLVE_HOSTNAME:
        snprintf(text, len, "not reached: host name not found");
        break;
    case ESP_ERR_ESP_TLS_CONNECTION_TIMEOUT:
        snprintf(text, len, "not reached: timeout");
        break;
    case ESP_ERR_ESP_TLS_CANNOT_CREATE_SOCKET:
    case ESP_ERR_ESP_TLS_FAILED_CONNECT_TO_HOST:
        snprintf(text, len, "not reached: no connection (errno %d)", error->esp_transport_sock_errno);
        break;
    case ESP_ERR_MBEDTLS_SSL_HANDSHAKE_FAILED:
    case ESP_ERR_ESP_TLS_SERVER_HANDSHAKE_TIMEOUT:
        snprintf(text, len, "TLS handshake failed (%s, mbedTLS -0x%04x)", esp_err_to_name(error->esp_tls_last_esp_err),
                 static_cast<unsigned>(-error->esp_tls_stack_err));
        break;
    case ESP_OK:
        snprintf(text, len, "not reached (errno %d)", error->esp_transport_sock_errno);
        break;
    default:
        snprintf(text, len, "not reached: %s", esp_err_to_name(error->esp_tls_last_esp_err));
        break;
    }
}

esp_err_t start()
{
    if (settings::get().mqtt_uri[0] == '\0') {
        ESP_LOGW(TAG, "MQTT broker not configured, data transmission disabled");
        return ESP_ERR_INVALID_STATE;
    }

    s_retry_timer = xTimerCreate("mqttRetry", pdMS_TO_TICKS(config::MQTT_RECONNECT_MS), pdFALSE,
                                 nullptr, on_retry_timer);
    if (s_retry_timer == nullptr) {
        return ESP_ERR_NO_MEM;
    }

    esp_mqtt_client_config_t cfg = {};
    cfg.broker.address.uri = settings::get().mqtt_uri;
    configure_tls(cfg, settings::get().mqtt_uri);  // FR-6.8
    if (settings::get().mqtt_username[0] != '\0') {
        cfg.credentials.username = settings::get().mqtt_username;
        cfg.credentials.authentication.password = settings::get().mqtt_password;
        if (!encrypted()) {
            ESP_LOGW(TAG, "MQTT broker URI is mqtt://: user name and password travel unencrypted (use mqtts://)");
        }
    }
    cfg.network.disable_auto_reconnect = true;
    // FR-6.5: a connection that stops delivering is noticed after about
    // 1.5 keepalive periods (ping after half a period, then a full period);
    // shorter stalls are ridden out.
    cfg.session.keepalive = config::MQTT_KEEPALIVE_S;
    // FR-6.5: a short stall of the link (seen at about -65 dBm) blocks a send
    // for seconds; the default 10 s then dropped the connection.
    cfg.network.timeout_ms = config::MQTT_NETWORK_TIMEOUT_MS;
    // FR-6.4: QoS 1 messages stay in the outbox until the broker confirms
    // them and are resent after a reconnection; bound the memory they use.
    cfg.outbox.limit = config::MQTT_OUTBOX_LIMIT;
    // FR-14.4: an unconfirmed message is resent after 20 s, not every second.
    cfg.session.message_retransmit_timeout = config::MQTT_RETRANSMIT_MS;

    // FR-10.1: the client ID is the device identifier.
    cfg.credentials.client_id = identity::device_id();
    snprintf(s_data_topic, sizeof(s_data_topic), "%s/%s/data", config::MQTT_TOPIC_PREFIX, identity::device_id());
    strlcpy(s_v2_data_topic, s_data_topic, sizeof(s_v2_data_topic));
    snprintf(s_health_topic, sizeof(s_health_topic), "%s/%s/health", config::MQTT_TOPIC_PREFIX,
             identity::device_id());
    snprintf(s_info_topic, sizeof(s_info_topic), "%s/%s/info", config::MQTT_TOPIC_PREFIX, identity::device_id());
    snprintf(s_status_topic, sizeof(s_status_topic), "%s/%s/status", config::MQTT_TOPIC_PREFIX,
             identity::device_id());
    snprintf(s_metar_topic, sizeof(s_metar_topic), "%s/%s/metar", config::MQTT_TOPIC_PREFIX,
             identity::device_id());
    // FR-6.7: the broker publishes "offline" when the station stops answering
    // (about 1.5 keepalive periods) or the connection drops.
    cfg.session.last_will.topic = s_status_topic;
    cfg.session.last_will.msg = config::MQTT_STATUS_OFFLINE;
    cfg.session.last_will.qos = config::MQTT_QOS;
    cfg.session.last_will.retain = true;

    s_client = esp_mqtt_client_init(&cfg);
    if (s_client == nullptr) {
        return ESP_FAIL;
    }
    esp_err_t err = esp_mqtt_client_register_event(s_client, MQTT_EVENT_ANY, on_mqtt_event, nullptr);
    if (err == ESP_OK) {
        err = esp_event_handler_register(IP_EVENT, IP_EVENT_STA_GOT_IP, on_got_ip, nullptr);
    }
    if (err == ESP_OK) {
        err = esp_event_handler_register(WIFI_EVENT, WIFI_EVENT_STA_DISCONNECTED, on_wifi_lost, nullptr);
    }
    if (err == ESP_OK) {
        err = esp_event_handler_register(IP_EVENT, IP_EVENT_STA_LOST_IP, on_wifi_lost, nullptr);
    }
    if (err == ESP_OK) {
        ESP_LOGI(TAG, "Publishing to %s, topic \"%s/<index>\", every %lu ms", settings::get().mqtt_uri,
                 s_data_topic, static_cast<unsigned long>(config::MQTT_PUBLISH_PERIOD_MS));
    }
    return err;
}

bool enabled() { return s_client != nullptr; }

bool connected() { return s_connected; }

bool encrypted() { return uses_tls(settings::get().mqtt_uri); }

const char *client_id() { return identity::device_id(); }

esp_err_t publish(const Bme280Data &data, time_t sample_time, int rssi_dbm)
{
    if (!s_connected) {
        replay::on_live(-1, sample_time);  // FR-16.1
        return ESP_ERR_INVALID_STATE;
    }

    // FR-6.3, FR-14.1: the RSSI (FR-5.8), left out when there is no sample,
    // the tendency and the forecast describe the station: they belong to the
    // message of position 0 only, which is the only sensor today.
    constexpr unsigned index = 0;
    char rssi_field[24] = "";
    if (rssi_dbm != net_time::NO_RSSI) {
        snprintf(rssi_field, sizeof(rssi_field), ",\"rssi_dbm\":%d", rssi_dbm);
    }
    // FR-13.1, FR-13.2: tendency and forecast, left out while there is none.
    char station_fields[184] = "";
    forecast::Outlook outlook;
    if (forecast::evaluate(quality::to_msl(data.pressure_hpa), outlook)) {
        snprintf(station_fields, sizeof(station_fields),
                 ",\"pressure_trend_hpa\":%.2f,\"pressure_trend\":\"%s\",\"forecast_code\":\"%c\",\"forecast\":\"%s\"",
                 outlook.change_hpa, forecast::trend_name(outlook.trend), outlook.code, outlook.text);
    }
    strlcat(station_fields, rssi_field, sizeof(station_fields));
    char sensor_id[24];
    identity::sensor_id(index, sensor_id, sizeof(sensor_id));
    char payload[DATA_BYTES];
    const int len = data_json(payload, sizeof(payload), data, sample_time, index, sensor_id, false, station_fields);
    if (len < 0 || static_cast<size_t>(len) >= sizeof(payload)) {
        return ESP_ERR_INVALID_SIZE;
    }
    char topic[56];
    snprintf(topic, sizeof(topic), "%s/%u", s_data_topic, index);

    const int id = esp_mqtt_client_publish(s_client, topic, payload, len,
                                           config::MQTT_QOS, config::MQTT_RETAIN);
    replay::on_live(id, sample_time);  // FR-16.1
    if (id < 0) {
        return ESP_FAIL;
    }
    ESP_LOGI(TAG, "Published %s", payload);
    return ESP_OK;
}

int publish_replayed(const Bme280Data &data, time_t sample_time, uint8_t sensor_index, const char *sensor_id)
{
    if (!s_connected) {
        return -1;
    }
    char payload[DATA_BYTES];
    const int len = data_json(payload, sizeof(payload), data, sample_time, sensor_index, sensor_id, true, "");
    if (len < 0 || static_cast<size_t>(len) >= sizeof(payload)) {
        return -1;
    }
    char topic[56];
    snprintf(topic, sizeof(topic), "%s/%u", s_data_topic, sensor_index);
    // Not retained: the retained message stays the latest reading.
    return esp_mqtt_client_publish(s_client, topic, payload, len, config::MQTT_QOS, false);
}

esp_err_t publish_info()
{
    if (!s_connected) {
        return ESP_ERR_INVALID_STATE;
    }
    char payload[768];
    const int len = identity::info_json(payload, sizeof(payload));
    if (len < 0 || static_cast<size_t>(len) >= sizeof(payload)) {
        ESP_LOGE(TAG, "Info message does not fit %u bytes", static_cast<unsigned>(sizeof(payload)));
        return ESP_ERR_INVALID_SIZE;
    }
    if (esp_mqtt_client_publish(s_client, s_info_topic, payload, len, config::MQTT_QOS, true) < 0) {
        return ESP_FAIL;
    }
    ESP_LOGI(TAG, "Published info to %s", s_info_topic);
    return ESP_OK;
}

esp_err_t publish_metar(const char *json)
{
    if (!s_connected) {
        return ESP_ERR_INVALID_STATE;
    }
    // FR-14.2: the interface version first; "null" (no sample yet) has no fields.
    char payload[metar::JSON_BYTES + 16];
    if (json[0] == '{') {
        snprintf(payload, sizeof(payload), "{\"schema\":%d,%s", config::MQTT_SCHEMA, json + 1);
    } else {
        strlcpy(payload, json, sizeof(payload));
    }
    if (esp_mqtt_client_publish(s_client, s_metar_topic, payload, 0, config::MQTT_QOS, true) < 0) {
        return ESP_FAIL;
    }
    ESP_LOGI(TAG, "Published METAR check to %s", s_metar_topic);
    return ESP_OK;
}

esp_err_t publish_health()
{
    if (!s_connected) {
        return ESP_ERR_INVALID_STATE;
    }
    char payload[config::MQTT_HEALTH_MAX_BYTES];
    const int len = health::json(payload, sizeof(payload));
    if (len < 0 || static_cast<size_t>(len) >= sizeof(payload)) {
        ESP_LOGE(TAG, "Health message does not fit %u bytes", static_cast<unsigned>(sizeof(payload)));
        return ESP_ERR_INVALID_SIZE;
    }
    if (esp_mqtt_client_publish(s_client, s_health_topic, payload, len, config::MQTT_QOS, true) < 0) {
        return ESP_FAIL;
    }
    ESP_LOGI(TAG, "Published health %s", payload);
    return ESP_OK;
}

}  // namespace telemetry
