// Transmission of the weather data to an MQTT broker (FR-6.1 .. FR-6.8,
// FR-10.4), over TLS for an mqtts:// URI (FR-6.8). MQTT interface version 3
// (FR-14.x): each station publishes under its own topics,
// weather-station/<device_id>/data/<index>, .../info, .../status, .../metar
// and .../health, every JSON message with "schema":3 first. The client connects once
// Wi-Fi has an IP address and reconnects on its own.
// Broker failures are never critical for the station.
#pragma once

#include <ctime>
#include "bme280.h"
#include "esp_err.h"
#include "mqtt_client.h"

namespace telemetry {

// Creates the MQTT client; it connects as soon as Wi-Fi gets an IP address.
// Must be called after net_time::start() succeeded (needs the network stack).
// Returns ESP_ERR_INVALID_STATE if no broker URI is configured.
esp_err_t start();

// Publishes one measurement of the sensor at position 0 as JSON.
// `sample_time` is the Unix time of the reading, or 0 if the clock is not
// synchronized yet (field left out). The sea-level pressure (FR-11.2) and
// the dew point (FR-11.3) are added, and the pressure tendency and the
// forecast (FR-13.1, FR-13.2) when there are. `rssi_dbm` is the lowest Wi-Fi RSSI
// since the previous message (FR-5.8), or net_time::NO_RSSI (field left
// out). Returns ESP_ERR_INVALID_STATE while not
// connected to the broker. Reports every attempt to replay::on_live()
// (FR-16.1).
esp_err_t publish(const Bme280Data &data, time_t sample_time, int rssi_dbm);

// FR-16.3: publishes one reading from the history as a data message with
// "replayed":true, not retained and without the station fields. Returns the
// message ID, whose confirmation goes to replay::on_confirmed(), or -1.
int publish_replayed(const Bme280Data &data, time_t sample_time, uint8_t sensor_index, const char *sensor_id);

// FR-10.4: publishes the info message (retained). Sent on every connection;
// call it again after a sensor change. Returns ESP_ERR_INVALID_STATE while
// not connected to the broker.
esp_err_t publish_info();

// FR-11.4: publishes the METAR check state (JSON) to
// weather-station/<device_id>/metar (retained). Returns
// ESP_ERR_INVALID_STATE while not connected to the broker.
esp_err_t publish_metar(const char *json);

// FR-14.3: publishes the health message (health::json) to
// weather-station/<device_id>/health (retained): on every connection and
// with the health log. Returns ESP_ERR_INVALID_STATE while not connected.
esp_err_t publish_health();

// FR-6.8: true for an mqtts:// URI (MQTT over TLS).
bool uses_tls(const char *uri);

// FR-6.8: for an mqtts:// URI, has the client check the server certificate
// against the ESP-IDF certificate bundle (chain and host name); there is no
// way to skip the check. Does nothing for mqtt://. Used by this module and by
// the broker test of the setup page (FR-12.5).
void configure_tls(esp_mqtt_client_config_t &cfg, const char *uri);

// FR-6.8: the cause of a failed connection in words, e.g. "refused: wrong
// user name or password", "certificate not accepted: ..." or "not reached:
// host name not found". `error` may be null.
void describe_error(const esp_mqtt_error_codes_t *error, char *text, size_t len);

// For the `sys` console command: client created, and connected to the broker.
bool enabled();
bool connected();
bool encrypted();  // FR-6.8: the broker URI is mqtts://
const char *client_id();

}  // namespace telemetry
