// Central configuration of the weather station (FR-3.1, NFR-3.2).
// All tunable values live here; do not hard-code them elsewhere.
#pragma once

#include <cstddef>
#include <cstdint>
#include "driver/gpio.h"
#include "driver/i2c_types.h"
#include "esp_log.h"
#include "esp_wifi_types.h"
#include "freertos/FreeRTOS.h"
#include "sdkconfig.h"

namespace config {

// ---------------------------------------------------------------------------
// I2C bus (shared by the BME280 and the on-board SSD1306)
// ---------------------------------------------------------------------------
constexpr i2c_port_num_t I2C_PORT        = 0;            // I2C controller 0
constexpr gpio_num_t     I2C_SDA_PIN     = GPIO_NUM_21;  // OLED-SDA on the board
constexpr gpio_num_t     I2C_SCL_PIN     = GPIO_NUM_22;  // OLED-SCL on the board
constexpr uint32_t       I2C_FREQ_HZ     = 400000;       // 400 kHz fast mode
constexpr bool           I2C_INTERNAL_PULLUP = true;
constexpr int            I2C_TIMEOUT_MS  = 100;          // per transaction

// ---------------------------------------------------------------------------
// Devices
// ---------------------------------------------------------------------------
constexpr uint8_t BME280_ADDR  = 0x76;  // 0x76 (SDO=GND) or 0x77 (SDO=VCC)
constexpr uint8_t SSD1306_ADDR = 0x3C;  // usually 0x3C, sometimes 0x3D

// ---------------------------------------------------------------------------
// Identification (FR-10.x)
// ---------------------------------------------------------------------------
// FR-10.2: free-text name, set via `idf.py menuconfig` -> "Weather Station"
constexpr const char *DEVICE_NAME     = CONFIG_WS_DEVICE_NAME;
constexpr size_t      DEVICE_NAME_MAX = 32;  // longer names are cut

// ---------------------------------------------------------------------------
// Display
// ---------------------------------------------------------------------------
constexpr int     DISPLAY_WIDTH    = 128;
constexpr int     DISPLAY_HEIGHT   = 64;   // 64 or 32
constexpr uint8_t DISPLAY_CONTRAST = 0xCF;
// Two-color panels: the top rows are yellow, the rest blue. The header is
// drawn inside the yellow band and the values below it. 0 = single color.
constexpr int     DISPLAY_YELLOW_ROWS = 16;

// ---------------------------------------------------------------------------
// Energy saving (FR-9.x)
// ---------------------------------------------------------------------------
// BOOT button of the board, active low; toggles the display after start-up.
// (Held during reset it still selects the download mode, as always.)
constexpr gpio_num_t BUTTON_PIN          = GPIO_NUM_0;
constexpr uint32_t   BUTTON_DEBOUNCE_MS  = 250;
// FR-9.2: set via `idf.py menuconfig` -> "Weather Station" (default 5 min, 0 = never)
constexpr uint32_t   DISPLAY_TIMEOUT_MS  = CONFIG_WS_DISPLAY_TIMEOUT_MIN * 60 * 1000;

// ---------------------------------------------------------------------------
// Measurement quality (FR-1.6, FR-11.x)
// ---------------------------------------------------------------------------
// FR-1.6: operating range of the BME280 (datasheet), limits included; a
// sample outside it is rejected as a failed read
constexpr float SENSOR_MIN_TEMP_C   = -40.0f;   // degC
constexpr float SENSOR_MAX_TEMP_C   = 85.0f;    // degC
constexpr float SENSOR_MIN_HUM_RH   = 0.0f;     // %RH
constexpr float SENSOR_MAX_HUM_RH   = 100.0f;   // %RH
constexpr float SENSOR_MIN_PRESS_HPA = 300.0f;  // hPa
constexpr float SENSOR_MAX_PRESS_HPA = 1100.0f; // hPa

// FR-15.1: simulated sensor in place of the BME280, chosen at build time
// (menuconfig), never automatically.
#ifdef CONFIG_WS_SENSOR_SIMULATED
constexpr bool  SENSOR_SIMULATED = true;
#else
constexpr bool  SENSOR_SIMULATED = false;
#endif
// FR-15.2: the weather model of the simulated sensor
constexpr float SIM_TEMP_MEAN_C       = 20.0f;   // daily mean
constexpr float SIM_TEMP_AMPLITUDE_C  = 5.0f;    // daily cycle, +/-
constexpr float SIM_TEMP_DRIFT_C      = 2.0f;    // drift over days (standard deviation)
constexpr float SIM_DEW_POINT_C       = 12.0f;   // mean dew point
constexpr float SIM_DEW_POINT_DRIFT_C = 2.5f;    // its drift over days (standard deviation)
constexpr float SIM_PRESSURE_MSL_HPA  = 1013.0f; // mean sea-level pressure
constexpr float SIM_WAVE1_HPA         = 8.0f;    // synoptic wave of 3.1 days
constexpr float SIM_WAVE2_HPA         = 5.0f;    // synoptic wave of 4.7 days
constexpr float SIM_TIDE_HPA          = 1.0f;    // semidiurnal atmospheric tide
// FR-11.1: largest calibration offsets accepted by the `cal` command
constexpr float CAL_MAX_TEMP_C    = 5.0f;   // degC
constexpr float CAL_MAX_HUM_RH    = 10.0f;  // %RH
constexpr float CAL_MAX_PRESS_HPA = 10.0f;  // hPa
// FR-11.2: altitude of the station, set via `idf.py menuconfig` -> "Weather
// Station" (metres, default 0); reduces the pressure to sea level (QNH)
constexpr int   ALTITUDE_M        = CONFIG_WS_ALTITUDE_M;

// ---------------------------------------------------------------------------
// Check of the sea-level pressure against a nearby airport (FR-11.4)
// ---------------------------------------------------------------------------
// ICAO code of the airport, set via `idf.py menuconfig` -> "Weather Station";
// empty = check disabled, no request leaves the station
constexpr const char *METAR_STATION     = CONFIG_WS_METAR_STATION;
// API of the Aviation Weather Center (aviationweather.gov/data/api): latest
// METAR of one airport as JSON; at most 100 requests per minute (the station
// makes 2 per hour at most); 204 = no recent observation
constexpr const char *METAR_URL_FORMAT  = "https://aviationweather.gov/api/data/metar?ids=%s&format=json";
// The API asks automated clients for a User-Agent of their own; the firmware
// version is appended. No identifier of the station is sent.
constexpr const char *METAR_USER_AGENT  = "esp32-weather-station";
constexpr uint32_t    METAR_FETCH_MINUTE = 10;   // minute of the hour of the request
constexpr uint32_t    METAR_RETRY_MINUTE = 25;   // second try when the observation was not new
constexpr int         METAR_TIMEOUT_MS   = 10000;
constexpr size_t      METAR_MAX_ANSWER   = 2048;          // bytes; longer answers are refused
constexpr size_t      METAR_MIN_HEAP_BLOCK = 48 * 1024;   // the TLS handshake needs about 40 KB
constexpr uint32_t    METAR_MATCH_S      = 120;   // station data within +/- this of the observation
constexpr float       METAR_QNH_MIN_HPA  = 850.0f;  // plausible reference values
constexpr float       METAR_QNH_MAX_HPA  = 1090.0f;
constexpr size_t      METAR_WINDOW       = 168;   // samples kept (7 days of hourly samples)
constexpr size_t      METAR_MIN_SAMPLES  = 24;    // before the median is reported
constexpr float       METAR_WARN_HPA     = 2.0f;  // |median| above this is logged as a warning

// ---------------------------------------------------------------------------
// Local alarm (FR-17.x); the limits are set on the setup page
// ---------------------------------------------------------------------------
// FR-17.3: an alarm starts after this long beyond the limit, in at least this
// many readings, and ends when the value is back inside by the margin
constexpr int64_t     ALARM_CONFIRM_MS       = 60 * 1000;
constexpr int         ALARM_CONFIRM_READINGS = 2;
constexpr float       ALARM_MARGIN_TEMP_C    = 0.5f;   // degC
constexpr float       ALARM_MARGIN_HUM_RH    = 2.0f;   // %RH
constexpr float       ALARM_MARGIN_PRESS_HPA = 0.5f;   // hPa
// FR-17.2: range of the limits of the sea-level pressure; those of the
// temperature and the humidity are SENSOR_MIN_*/SENSOR_MAX_*
constexpr float       ALARM_MIN_PRESS_HPA    = 800.0f;
constexpr float       ALARM_MAX_PRESS_HPA    = 1100.0f;
// FR-17.4: the affected value is shown and hidden for this long each
constexpr uint32_t    ALARM_BLINK_MS         = 500;
// FR-17.6: optional active buzzer, switched on via `idf.py menuconfig`. GPIO 27
// is free on the board and has no function at start-up. For a test without a
// buzzer, GPIO_NUM_2 makes the blue LED of the board blink instead.
#ifdef CONFIG_WS_BUZZER
constexpr bool        BUZZER_ENABLED         = true;
#else
constexpr bool        BUZZER_ENABLED         = false;
#endif
#ifdef CONFIG_WS_BUZZER_ACTIVE_LOW
constexpr bool        BUZZER_ACTIVE_LOW      = true;
#else
constexpr bool        BUZZER_ACTIVE_LOW      = false;
#endif
constexpr gpio_num_t  BUZZER_PIN             = GPIO_NUM_27;
constexpr uint32_t    BUZZER_BEEP_MS         = 150;        // a beep, and the pause after it
constexpr uint32_t    BUZZER_BEEPS           = 3;
constexpr uint32_t    BUZZER_REPEAT_MS       = 30 * 1000;
constexpr int64_t     BUZZER_MAX_MS          = 10 * 60 * 1000;  // per alarm

// ---------------------------------------------------------------------------
// Provisioning (FR-12.x)
// ---------------------------------------------------------------------------
// FR-12.1: limits of the settings entered on the setup page (DEVICE_NAME_MAX
// above for the name); the menuconfig values are the factory defaults
constexpr size_t      SETTINGS_SSID_MAX       = 32;   // bytes (802.11 limit)
constexpr size_t      SETTINGS_WIFI_PASS_MIN  = 8;    // WPA2; empty = open network
constexpr size_t      SETTINGS_WIFI_PASS_MAX  = 63;
constexpr size_t      SETTINGS_MQTT_URI_MAX   = 128;
constexpr size_t      SETTINGS_MQTT_USER_MAX  = 64;
constexpr size_t      SETTINGS_MQTT_PASS_MAX  = 64;
constexpr int         SETTINGS_ALTITUDE_MIN_M = -500;
constexpr int         SETTINGS_ALTITUDE_MAX_M = 9000;
// FR-12.2: entering and leaving setup mode
constexpr uint32_t    SETUP_HOLD_MS          = 5000;            // BOOT held this long
constexpr uint32_t    SETUP_IDLE_TIMEOUT_MS  = 15 * 60 * 1000;  // no client -> back to normal
// FR-12.3: access point of setup mode, "ws-setup-" + last 2 bytes of the MAC
constexpr const char *SETUP_AP_PREFIX        = "ws-setup-";
constexpr uint8_t     SETUP_AP_CHANNEL       = 1;
// FR-12.9: 11 characters of 5 bits, about 55 bits; the longest password whose
// QR code text (31 bytes + password) fits version 3 with medium ECC (42 bytes).
constexpr size_t      SETUP_AP_PASS_LEN      = 11;
constexpr char        SETUP_AP_PASS_CHARS[]  = "23456789abcdefghijkmnpqrstuvwxyz";  // no 0 o 1 l; 32 symbols
// FR-12.4, FR-12.5: setup page, scan and test of new settings
constexpr size_t      SETUP_SCAN_MAX         = 20;      // networks listed
constexpr size_t      SETUP_FORM_MAX_BYTES   = 1536;    // body of a save request
constexpr uint32_t    SETUP_WIFI_TEST_MS     = 30000;   // connect and get an IP address
constexpr int         SETUP_WIFI_AUTH_FAILS  = 3;       // password rejected this often -> wrong
constexpr uint32_t    SETUP_BROKER_TEST_MS   = 10000;
constexpr uint32_t    SETUP_RESTART_DELAY_MS = 5000;    // after a successful save
// FR-12.8: QR code that joins the access point. Its text, about 40 bytes,
// fits version 3 (29 x 29 modules) with medium error correction; drawn at
// 2 pixels per module it takes 58 x 58 pixels, dark modules on a lit square
// with a quiet zone of 3 pixels. Shown in turn with the text screen while no
// device is connected to the access point.
constexpr int         SETUP_QR_MAX_VERSION   = 3;
constexpr int         SETUP_QR_SCALE         = 2;       // pixels per module
constexpr int         SETUP_QR_QUIET_PX      = 3;       // lit border around the code
constexpr uint32_t    SETUP_SCREEN_SWITCH_MS = 6000;    // QR code <-> text screen

// ---------------------------------------------------------------------------
// Pressure tendency and forecast (FR-13.x)
// ---------------------------------------------------------------------------
// FR-13.1: change of the sea-level pressure over 3 hours (WMO pressure
// tendency), from the chart buckets; classes as in the shipping forecast of
// the UK Met Office, with a wider "steady" band (the Met Office uses 0.1 hPa)
// for the noise of the sensor and of the averages.
constexpr uint32_t    TREND_SPAN_S           = 3 * 3600;
constexpr float       TREND_STEADY_HPA       = 0.5f;  // |change| below: steady
constexpr float       TREND_SLOW_HPA         = 1.6f;  // below: slowly
constexpr float       TREND_QUICK_HPA        = 3.6f;  // from here: quickly
constexpr float       TREND_VERY_RAPID_HPA   = 6.0f;  // above: very rapidly
// FR-13.2: Zambretti forecast, valid for sea-level pressures in this range
constexpr float       FORECAST_MIN_HPA       = 947.0f;
constexpr float       FORECAST_MAX_HPA       = 1050.0f;

// ---------------------------------------------------------------------------
// Time of day via Wi-Fi + NTP (FR-5.x)
// ---------------------------------------------------------------------------
// Credentials come from `idf.py menuconfig` -> "Weather Station" and live only
// in the local sdkconfig, so they are never committed (FR-5.6). Since v2.6.0
// they are the factory defaults; the setup page stores its own (FR-12.1).
constexpr const char *WIFI_SSID           = CONFIG_WS_WIFI_SSID;
constexpr const char *WIFI_PASSWORD       = CONFIG_WS_WIFI_PASSWORD;
constexpr uint32_t    WIFI_RETRY_DELAY_MS = 10000;
constexpr size_t      WIFI_DROP_REASONS   = 6;  // counters: 5 reasons apart, the last sums the others (NFR-2.4)
constexpr const char *NTP_SERVER          = "pool.ntp.org";
// POSIX TZ string: UTC-3, Brasilia time, no daylight saving time
constexpr const char *TIMEZONE            = "<-03>3";
// Signal strength thresholds for the Wi-Fi header icon (FR-5.7):
// >= GOOD -> 3 arcs, >= FAIR -> 2 arcs, below -> 1 arc
constexpr int8_t      WIFI_RSSI_GOOD_DBM  = -60;
constexpr int8_t      WIFI_RSSI_FAIR_DBM  = -70;
// Wi-Fi modem power save (radio sleeps between beacons). With some routers
// the station then stops receiving while it can still send; off by default
// on mains power. Turn on to save energy (e.g. on battery).
constexpr bool        WIFI_POWER_SAVE     = false;
// Wi-Fi rates (section 6.4). The station sends little data, but on a link
// that passes small packets and loses large ones (over 85 % of the pings of
// 1400 bytes at -61 dBm) the web page stalls while MQTT works, so everything
// is sent at a fixed rate: 6 Mbps OFDM, a basic rate every 802.11g access
// point receives. Needs A-MPDU off when sending (sdkconfig.defaults).
// Since v2.6.0 the station joins with 802.11n again, the most widely
// supported mode; the access point picks the rates it sends to the station.
// v2.3.4 .. v2.5.0: WIFI_PROTOCOL_11B | WIFI_PROTOCOL_11G (no 802.11n).
constexpr uint8_t     WIFI_PROTOCOLS      = WIFI_PROTOCOL_11B | WIFI_PROTOCOL_11G | WIFI_PROTOCOL_11N;
constexpr wifi_phy_rate_t WIFI_TX_RATE    = WIFI_PHY_RATE_6M;
// Log level of the Wi-Fi driver (tag "wifi"). Its INFO lines (Block Ack
// sessions "ba-add"/"ba-del"/"DELBA", power save, state changes) are routine;
// the association is logged by net_time instead.
constexpr esp_log_level_t WIFI_DRIVER_LOG_LEVEL = ESP_LOG_WARN;

// ---------------------------------------------------------------------------
// Data transmission via MQTT (FR-6.x)
// ---------------------------------------------------------------------------
// Broker and credentials come from `idf.py menuconfig` -> "Weather Station"
// and live only in the local sdkconfig (FR-6.6). Empty URI = disabled.
constexpr const char *MQTT_BROKER_URI     = CONFIG_WS_MQTT_BROKER_URI;
constexpr const char *MQTT_USERNAME       = CONFIG_WS_MQTT_USERNAME;
constexpr const char *MQTT_PASSWORD       = CONFIG_WS_MQTT_PASSWORD;
// FR-10.4, FR-14.1: topics <prefix>/<device_id>/data/<index>, .../info,
// .../status, .../metar and .../health
constexpr const char *MQTT_TOPIC_PREFIX   = "weather-station";
// FR-14.2: version of the MQTT interface, first field of every JSON message
constexpr int         MQTT_SCHEMA         = 3;
// FR-14.3: health message, composed in a fixed buffer
constexpr size_t      MQTT_HEALTH_MAX_BYTES = 512;
// FR-14.4: an unconfirmed QoS 1 message is resent no sooner than this
// (ESP-MQTT default 1 s); it expires after 30 s, so it goes out at most twice.
constexpr int         MQTT_RETRANSMIT_MS  = 20000;
// FR-6.7: retained payloads of <prefix>/<device_id>/status
constexpr const char *MQTT_STATUS_ONLINE  = "online";
constexpr const char *MQTT_STATUS_OFFLINE = "offline";  // last will, sent by the broker
constexpr int         MQTT_QOS            = 1;     // 1 = acknowledged by the broker, resent if not
constexpr bool        MQTT_RETAIN         = true;  // new subscribers get the last reading
constexpr uint32_t    MQTT_RECONNECT_MS   = 10000;
// FR-6.8: the cause of a failed connection in words (log, setup page);
// long enough for a refused certificate with two failed checks.
constexpr size_t      MQTT_ERROR_TEXT_BYTES = 192;
constexpr int         MQTT_KEEPALIVE_S    = 60;  // ESP-MQTT default 120
// A send that makes no progress for this long drops the connection
// (ESP-MQTT default 10 s); covers link stalls of up to about 30 s.
constexpr int         MQTT_NETWORK_TIMEOUT_MS = 30000;
constexpr uint32_t    MQTT_OUTBOX_LIMIT   = 4096;  // bytes of unacknowledged messages kept

// ---------------------------------------------------------------------------
// Replay of missed readings (FR-16.x)
// ---------------------------------------------------------------------------
constexpr size_t      REPLAY_MAX_GAPS       = 8;      // one more merges the two closest
constexpr int64_t     REPLAY_MAX_AGE_S      = 30 * 86400;  // older readings are left out
constexpr uint32_t    REPLAY_MIN_INTERVAL_MS = 200;   // at most 5 messages per second
// A message not confirmed by then is lost: ESP-MQTT drops it after 30 s.
constexpr uint32_t    REPLAY_ACK_TIMEOUT_MS = 45 * 1000;
constexpr size_t      REPLAY_BATCH          = 16;     // readings taken from the history at a time
constexpr uint32_t    REPLAY_SAVE_PERIOD_MS = 5 * 60 * 1000;  // progress kept in NVS
constexpr uint32_t    REPLAY_CHECK_PERIOD_MS = 1000;
constexpr uint32_t    REPLAY_RETRY_MS       = 10 * 1000;  // history not readable
// Longest regular cycle for the task watchdog: a send that waits for the link
constexpr uint32_t    REPLAY_CYCLE_MS       = MQTT_NETWORK_TIMEOUT_MS;

// ---------------------------------------------------------------------------
// Measurement history in the internal flash (FR-7.x)
// ---------------------------------------------------------------------------
// Data partition defined in partitions.csv (project root)
constexpr const char *HISTORY_PARTITION_LABEL = "history";
// A long read of the history gives up the CPU for HISTORY_YIELD_MS after this
// much work, so the idle task runs and its watchdog (5 s) stays quiet (FR-8.5).
constexpr uint32_t    HISTORY_WORK_MS        = 500;
constexpr uint32_t    HISTORY_YIELD_MS       = 10;    // at least one tick (100 Hz)
static_assert(pdMS_TO_TICKS(HISTORY_YIELD_MS) >= 1, "HISTORY_YIELD_MS is shorter than a tick");
// Serial console used to read the history (`log` command)
constexpr const char *CONSOLE_PROMPT      = "weather> ";

// ---------------------------------------------------------------------------
// Web page on the local network (FR-8.x)
// ---------------------------------------------------------------------------
constexpr uint16_t    WEB_SERVER_PORT        = 80;
// Simultaneous connections; lwIP has 10 sockets, shared with MQTT and SNTP
constexpr uint16_t    WEB_MAX_CLIENTS        = 4;
constexpr uint16_t    WEB_MAX_ROUTES         = 10;    // registered URIs (9 in use)
constexpr uint16_t    WEB_SEND_TIMEOUT_S     = 15;    // give up sending after this
constexpr size_t      WEB_CHUNK_BYTES        = 4096;  // answer bytes per write (FR-8.6)
constexpr uint32_t    WEB_SLOW_ANSWER_MS     = 1000;  // log answers slower than this (FR-8.6)
// The TCP send buffer (CONFIG_LWIP_TCP_SND_BUF_DEFAULT, 11520 bytes = 8 MSS
// in sdkconfig.defaults) bounds how much can be in flight per connection.
constexpr uint32_t    WEB_HISTORY_HOURS      = 24;    // default window of /api/history
constexpr uint32_t    WEB_HISTORY_MAX_HOURS  = 8760;  // limit of /api/history?hours= (1 year)
constexpr uint32_t    WEB_HISTORY_POINTS     = 150;   // default points of /api/history, other periods
// Chart periods kept ready in RAM (charts.cpp) and their numbers of points
// (FR-8.4): 1 h -> 1 min, 24 h -> 15 min, 7 d -> 2 h per point. Few points
// keep /api/charts small: fewer TCP segments to lose on a weak link.
constexpr uint32_t    WEB_CHART_PERIODS_H[]  = {1, 24, 168};
constexpr uint32_t    WEB_CHART_POINTS[]     = {60, 96, 84};
constexpr uint32_t    WEB_CHART_MAX_POINTS   = 96;    // largest of WEB_CHART_POINTS
constexpr uint32_t    WEB_HISTORY_MAX_POINTS = 1440;  // limit of /api/history?points=

// ---------------------------------------------------------------------------
// System health and network watchdog (NFR-2.3, NFR-2.4)
// ---------------------------------------------------------------------------
constexpr uint32_t    HEALTH_LOG_PERIOD_MS = 10 * 60 * 1000;  // health line in the log
constexpr uint32_t    NET_CHECK_PERIOD_MS  = 60 * 1000;       // gateway ping
constexpr uint32_t    NET_PING_COUNT       = 5;     // pings per check; one reply is enough
constexpr uint32_t    NET_PING_TIMEOUT_MS  = 2000;
// NFR-2.5: console commands `ping <ip> [count [size]]` and `arp`
constexpr uint32_t    DIAG_PING_COUNT      = 5;     // default number of pings
constexpr uint32_t    DIAG_PING_MAX_COUNT  = 100;
constexpr uint32_t    DIAG_PING_SIZE       = 56;    // default payload bytes, as Linux ping
constexpr uint32_t    DIAG_PING_MAX_SIZE   = 1472;  // largest payload in one 1500-byte frame
constexpr uint32_t    DIAG_PING_INTERVAL_MS = 1000;
constexpr uint32_t    DIAG_PING_TIMEOUT_MS = 1000;
constexpr uint32_t    DIAG_PING_TASK_STACK = 3072;  // the ping callbacks print
constexpr int         NET_CHECK_FAILS      = 3;  // failed checks in a row -> Wi-Fi reconnect
constexpr int         NET_MAX_RECONNECTS   = 2;  // reconnects without recovery -> restart
// NFR-2.6: task watchdog. Each watched task reports at every cycle; one that
// stays silent for its cycle plus the grace time restarts the station. The
// grace covers the longest legitimate wait: an MQTT publish may wait 30 s
// for the link (MQTT_NETWORK_TIMEOUT_MS), the network check about 30 s for
// the gateway pings.
constexpr uint32_t    WATCHDOG_CHECK_MS    = 10 * 1000;   // checked in the esp_timer task
constexpr uint32_t    WATCHDOG_GRACE_MS    = 120 * 1000;
constexpr size_t      WATCHDOG_MAX_TASKS   = 8;
// taskDisplay wakes at least this often while the display is off
constexpr uint32_t    DISPLAY_OFF_WAKE_MS  = 60 * 1000;

// ---------------------------------------------------------------------------
// Status LED (blue LED on GPIO2 of the board), used to signal error mode
// ---------------------------------------------------------------------------
constexpr gpio_num_t STATUS_LED_PIN          = GPIO_NUM_2;
constexpr uint32_t   ERROR_BLINK_PERIOD_MS   = 250;

// ---------------------------------------------------------------------------
// Tasks
// ---------------------------------------------------------------------------
// FR-1.4, FR-3.2: set via `idf.py menuconfig` -> "Weather Station" (default 2 s)
constexpr uint32_t    MEASURE_PERIOD_MS   = CONFIG_WS_MEASURE_PERIOD_S * 1000;
constexpr uint32_t    DISPLAY_PERIOD_MS   = 1000;  // FR-2.4: at least every 1 s
constexpr uint32_t    MEASURE_ICON_MS     = 500;   // FR-2.6: measurement icon duration
// FR-6.2: set via `idf.py menuconfig` -> "Weather Station" (default 60 s)
constexpr uint32_t    MQTT_PUBLISH_PERIOD_MS = CONFIG_WS_MQTT_PUBLISH_PERIOD_S * 1000;
// FR-7.2: set via `idf.py menuconfig` -> "Weather Station" (default 60 s)
constexpr uint32_t    LOG_PERIOD_MS       = CONFIG_WS_LOG_PERIOD_S * 1000;

constexpr uint32_t    MEASURE_TASK_STACK  = 5120;  // MQTT info message on a sensor change
constexpr uint32_t    DISPLAY_TASK_STACK  = 4096;
constexpr uint32_t    PUBLISH_TASK_STACK  = 4096;
constexpr uint32_t    LOG_TASK_STACK      = 4096;
constexpr uint32_t    CONSOLE_TASK_STACK  = 6144;  // `log dump` formats floats
constexpr uint32_t    HEALTH_TASK_STACK   = 4096;
constexpr uint32_t    WEB_TASK_STACK      = 6144;  // JSON/CSV formatting + 1 KB send buffer
constexpr uint32_t    METAR_TASK_STACK    = 8192;  // HTTPS client and TLS handshake (FR-11.4)
constexpr uint32_t    SETUP_TASK_STACK    = 6144;  // MQTT client of the broker test (FR-12.5)
constexpr uint32_t    SETUP_DNS_STACK     = 3072;  // captive portal DNS (FR-12.3)
constexpr uint32_t    SETUP_WEB_STACK     = 6144;  // setup page and JSON (FR-12.4)
constexpr uint32_t    REPLAY_TASK_STACK   = 5120;  // JSON and TLS send (FR-16.x)
constexpr UBaseType_t MEASURE_TASK_PRIO   = 5;
constexpr UBaseType_t DISPLAY_TASK_PRIO   = 4;
constexpr UBaseType_t PUBLISH_TASK_PRIO   = 3;
constexpr UBaseType_t LOG_TASK_PRIO       = 3;
constexpr UBaseType_t CONSOLE_TASK_PRIO   = 2;
constexpr UBaseType_t WEB_TASK_PRIO       = 2;
constexpr UBaseType_t HEALTH_TASK_PRIO    = 2;
constexpr UBaseType_t METAR_TASK_PRIO     = 1;
constexpr UBaseType_t REPLAY_TASK_PRIO    = 1;
constexpr UBaseType_t SETUP_TASK_PRIO     = 2;

// Max time a task waits for a mutex before giving up on the current cycle
constexpr uint32_t    MUTEX_TIMEOUT_MS    = 500;

// Consecutive failures before a device is re-initialized (NFR-2.2)
constexpr int         MAX_CONSECUTIVE_ERRORS = 3;

}  // namespace config
