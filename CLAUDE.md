# Project: Weather Station

## Project Overview

This project is a weather station built with an ESP32 and a BME280 sensor. The weather data (temperature, humidity, air pressure) is shown on an SSD1306 OLED display.

The project is built with ESP-IDF (v6.1) and uses FreeRTOS to run sensor measurement and display updates in separate tasks. This allows for a modular and extensible software architecture.

**Main components:**

*   **ideaspark ESP32 0.96" OLED board (ESP-WROOM-32):** Microcontroller board with the SSD1306 display built in
*   **BME280:** Sensor for temperature, humidity, and air pressure
*   **SSD1306:** OLED display (128x64, I2C)

## Project Structure

*   `weather-frontend.md`: Specification of the web frontend at `weather.elbastos.com.br` (MQTT consumer, Python + SQLite behind nginx, code in `frontend/`), versioned separately (tags `frontend-vX.Y.Z`).
*   `frontend/`: The web frontend (Python 3.11+, FastAPI, `aiomqtt`, SQLite), installed on the server as the `weather-frontend` systemd service behind nginx (`frontend/README.md`). Package `weather_frontend/`: `config.py` (TOML configuration, every default), `db.py` (schema, migrations, sensor cards per position, chart buckets and the lowest and highest reading of each period (FR-5.10), CSV), `longcharts.py` (30-day and 1-year charts with extremes, FR-5.5 to FR-5.9: computed on request per station, buckets from local midnight in `time_zone`, kept for `long_chart_cache_s`), `ingest.py` (MQTT topics `info`, `status`, `data`, `data/<index>`, `metar`, `health`, station interface versions 2 and 3, replayed readings stored but never current; `Ingestor.handle()` has no network, so tests feed it directly), `auth.py` (Argon2id users, sessions, login rate limit), `events.py` (broadcaster to the SSE streams), `alerts.py` (push notifications over ntfy, FR-6.x: `AlertEngine` decides without network and takes the time as a parameter, `Delivery` sends the stored messages with retries; off without `[alerts]` in the configuration; the topic URL is a secret, never logged), `web.py` (pages, API, SSE, security headers), `maintenance.py` (sessions, retention, backups), `cli.py` (`serve`, `user`, `import`, `backup`, `alert test`), `pages/` and `static/` (HTML, CSS and JavaScript without external resources; the look and chart code of `main/web_page.html`, but no inline script or style because of the CSP; `static/common.js` also draws the forecast icons of FR-4.10 as inline SVG from the Zambretti letter, and `static/station.js` the quantity icons of the station page cards, FR-4.11). Also `tools/simulate.py` (test tool, not part of the product or of `weather-frontend.md`: up to 3 simulated stations with up to 3 sensors each over MQTT interface version 3, topic prefix `weather-station-sim` by default, `--dry-run` without a broker; usage in `frontend/README.md`), `tools/backup-pull/` (runs on a PC, not on the server, and not part of `weather-frontend.md`: `fetch_backup.py` fetches the newest database backup over SSH with a key limited to that by a forced command, checks it and keeps 30 copies; systemd user timer; `tests/test_backup_pull.py` takes the forced command from `frontend/README.md`), `tests/` (`pytest`), `requirements.txt` (pinned), `requirements-dev.txt`, `pyproject.toml`, `config.example.toml`, `weather-frontend.service`. Local virtual environment in `frontend/.venv` (not committed).
*   `CMakeLists.txt`: ESP-IDF project file; sets the firmware version (`PROJECT_VER`) from the latest station tag (`git describe --tags --match 'v[0-9]*' --dirty`), not from a `frontend-v*` tag.
*   `sdkconfig.defaults`: Default configuration (target `esp32`, console at 115200 baud, custom partition table, TCP send buffer of 8 MSS, `SO_LINGER` to reset a failed web connection, 6 TCP retransmissions, fallback DNS server, Wi-Fi A-MPDU aggregation off when sending, mbedTLS with TLS 1.2 only and the certificate bundle for MQTT over TLS). It only applies to settings missing from the local `sdkconfig`; a changed default has to be set in an existing `sdkconfig` too (`idf.py menuconfig`).
*   `partitions.csv`: Flash layout (8 MB): `nvs`, `phy_init`, app `factory` (2 MB) and the `history` data partition (5 MB).
*   `README.md`: Short entry page for users (features, hardware, flashing, setup, daily use, configuration table). Details belong in `docs/`, not there; keep paragraphs short and prefer tables.
*   `docs/`: User documentation by subject: `mqtt.md` (topics, fields, TLS, replay), `measurements.md` (valid range, altitude, calibration, METAR, tendency, forecast), `history.md` (CSV, `log`, HTTP addresses), `alarm.md` (local alarm, buzzer wiring and test), `troubleshooting.md` (symptoms, recovery, diagnostic commands), `development.md` (tasks, source files, simulated sensor), `updating.md` (steps before installing a new version).
*   `images/`: Photos shown in `README.md` (the station, the station page of the web frontend).
*   `main/config.h`: Central configuration (I2C pins and addresses, display size, valid sensor range, calibration limits, setup mode and settings limits, setup QR code, pressure tendency limits, METAR check parameters, task watchdog, task periods, stack sizes and priorities).
*   `main/bme280.h`, `main/bme280.cpp`: BME280 driver with the Bosch datasheet compensation formulas; a sample outside the operating range of the chip (`SENSOR_MIN_*`/`SENSOR_MAX_*`) is rejected as a failed read (FR-1.6).
*   `main/sim_sensor.h`, `main/sim_sensor.cpp`: Simulated sensor (FR-15.1, FR-15.2), used in place of the BME280 only when the firmware is built with `CONFIG_WS_SENSOR_SIMULATED` (`config::SENSOR_SIMULATED`): weather model with a daily temperature cycle and drift, humidity from a drifting dew point (Magnus), sea-level pressure with synoptic waves and the 12 h tide, parameters `SIM_*` in `config.h`; type `sim` (code 2), identifier `sim-<CRC-32 of the MAC>`, `SIM` in the OLED header, METAR check off.
*   `main/ssd1306.h`, `main/ssd1306.cpp`: SSD1306 driver with a local frame buffer.
*   `main/font5x7.h`: 5x7 font (ASCII plus a degree sign at `0x7F`).
*   `main/net_time.h`, `main/net_time.cpp`: Wi-Fi station (all-channel scan, strongest access point, connection details logged, 802.11b/g/n, sending at a fixed rate of 6 Mbps) with automatic reconnection, signal level for the header icon, RSSI for MQTT and the web page (FR-5.8), the Wi-Fi drops since start per disconnection reason for the health log, `sys` (NFR-2.4) and the MQTT health message (`net_time::drops_json()`, FR-14.3), the DNS servers in use for the log and `sys`, and NTP time sync (time of day).
*   `main/identity.h`, `main/identity.cpp`: Device identifier (`ws-` + MAC), station name (from `settings`, set with `identity::set_name()`), sensor identifier (type + CRC-32 of the BME280 trimming parameters), the last sensor per position in NVS to detect a replacement (FR-10.7), and the info message JSON. `identity::init()` runs first in `app_main` and also initializes NVS.
*   `main/telemetry.h`, `main/telemetry.cpp`: MQTT client and the JSON payload; with an `mqtts://` URI over TLS 1.2 with the broker certificate checked against the ESP-IDF certificate bundle (FR-6.8, `telemetry::configure_tls()`, also used by the broker test of the setup page, and `telemetry::describe_error()`, the cause of a failed connection in words for the log and the setup page); MQTT interface version 3 since v3.0.0 (FR-14.x): every JSON message starts with `"schema":3` (`config::MQTT_SCHEMA`), on the topics `weather-station/<device_id>/data/<index>` (per sensor position; the v2 topic `.../data` is cleared with an empty retained message on every connection), `.../info` (retained, sent on every connection and after a sensor replacement), `.../status` (retained `online` on connection, `offline` as last will), `.../metar` (retained, the METAR check of FR-11.4) and `.../health` (retained, `health::json()`, on every connection and with every health log line, FR-14.3); data messages carry `pressure_msl_hpa` and `dew_point_c` (FR-11.2, FR-11.3), and the station fields (RSSI, tendency, forecast) only for position 0; an unconfirmed QoS 1 message is resent after `MQTT_RETRANSMIT_MS` (20 s, FR-14.4); since v2.8.1 the pre-v2.0.0 topic `weather-station/data` is no longer touched. Auto-reconnect of the client is off: the module reconnects at once when Wi-Fi gets an IP, retries every `MQTT_RECONNECT_MS` while it has one, and does not try while Wi-Fi is down.
*   `main/history.h`, `main/history.cpp`: Measurement history as a ring buffer of 16-byte records with CRC16 on the `history` partition (format 2, FR-10.6: 24-bit sequence numbers compared modulo 2^24, each sector starts with a header record holding the MAC and one definition record per sensor, plus a calibration record (kind 3, FR-11.1) per calibrated sensor; a changed definition or calibration is written before the next measurement; measurement records carry the sensor index), and the `log` console command (`info`, `dump [N]`, `clear`). Sectors of the pre-v2.0.0 format are ignored and erased when the ring reaches them.
*   `main/replay.h`, `main/replay.cpp`, `main/gap_tracker.h`: Replay of missed readings (FR-16.x): `telemetry` reports every live data message (`replay::on_live()`) and every PUBACK (`replay::on_confirmed()`); `GapTracker` (header only, no ESP-IDF, so it can be tested on a PC) turns them into gaps, kept in NVS (namespace `replay`) and, for the last confirmed reading, in RTC memory; `taskReplay` sends the readings of the first gap from the history (`history::visit_from()`, 16 at a time) with `telemetry::publish_replayed()`, one at a time, each after the confirmation of the one before, only once a live reading was confirmed on the connection. The lock of the module is never held around a call to the MQTT client, the history or NVS.
*   `main/web_server.h`, `main/web_server.cpp`: HTTP server (`esp_http_server`) started on the first IP address: `/`, `/api/current`, `/api/info`, `/api/charts` (the three chart periods in one answer), `/api/history?hours=N&points=P` (averaged into time buckets), `/history.csv` (named `history-<device_id>.csv`). Each answer is composed with its headers in one buffer and sent with one write per 4 KB (`ChunkWriter`; ESP-IDF's response functions send each header piece as a packet of its own), chunked when longer; answers slower than `WEB_SLOW_ANSWER_MS` are logged.
*   `main/gzip_stream.h`, `main/gzip_stream.cpp`: Streaming gzip compressor (deflate with a 4 KB window, one hash head per 3-byte prefix, fixed Huffman codes, about 16 KB of RAM) used by `/history.csv` for clients that accept gzip; the miniz compressor in the ROM needs about 300 KB.
*   `main/charts.h`, `main/charts.cpp`: Chart tables for the web page: per period in `WEB_CHART_PERIODS_H` (1 h, 24 h, 7 d) a ring of time buckets (`WEB_CHART_POINTS`: 60, 96 and 84) with running averages, fed by `taskMeasure` on every measurement and rebuilt from the history at start-up; `/api/charts` and `/api/history` serve these periods from RAM. `charts::pressure_change()` gives the 3-hour pressure change from the 24 h table (FR-13.1).
*   `main/forecast.h`, `main/forecast.cpp`: Pressure tendency (FR-13.1: change of the sea-level pressure over 3 hours, classes after the UK Met Office) and the Zambretti forecast (FR-13.2), derived where they are shown or sent (OLED arrow, MQTT data, `/api/current`); none while the clock is not synchronized or there are less than 3 hours of chart data.
*   `main/quality.h`, `main/quality.cpp`: Measurement quality (FR-11.1 to FR-11.3): calibration offsets per channel in the history resolution, stored in NVS (namespace `quality`, key `cal<index>`) with the chip they belong to and reset on a sensor replacement (`bind_sensor()`, called after every sensor initialization), the `cal` console command; the count of rejected samples per sensor for `sys` (FR-1.6); the sea-level pressure factor from `CONFIG_WS_ALTITUDE_M` (ICAO standard atmosphere); the dew point (Magnus).
*   `main/metar.h`, `main/metar.cpp`: `taskMetar` (FR-11.4), created only with `CONFIG_WS_METAR_STATION` set: at minute 10 of every hour (again at 25 when the observation was not new) fetches the METAR from aviationweather.gov over HTTPS (`esp_http_client`, certificate bundle; skipped when the largest heap block is below 48 KB), compares the station QNH from the 1-hour chart buckets with the airport QNH, keeps the median of the last 168 differences in RAM, and publishes the state to `.../metar`; also served in `/api/current` and `sys`. Never changes the calibration or the altitude.
*   `main/health.h`, `main/health.cpp`: `taskHealth` (MQTT health message `health::json()` with every health log line, FR-14.3; network check every `NET_CHECK_PERIOD_MS`: MQTT connected, web traffic, or gateway ping as last resort; forced Wi-Fi reconnect and then restart when Wi-Fi is associated but dead, health log every `HEALTH_LOG_PERIOD_MS`), the `sys` console command, the `ping <ip> [count [size]]` and `arp [clear]` console commands (NFR-2.5, `arp` reads the lwIP ARP table through `tcpip_callback`), the start reason at boot, `heap_now()` (also served by `/api/current`, FR-8.9), and the task watchdog (NFR-2.6: tasks call `health::watch()` once and `health::alive()` every cycle; an `esp_timer` check every `WATCHDOG_CHECK_MS` restarts when one stays silent for its cycle plus `WATCHDOG_GRACE_MS`, and keeps the task name in RTC memory for the next start and `sys`).
*   `main/web_page.html`: The web page (HTML, CSS and JavaScript in one file, no external resources), embedded in the firmware with `EMBED_FILES` and, gzip-compressed at build time by `main/gzip_file.py`, with `target_add_binary_data`; browsers that accept gzip get the compressed copy.
*   `main/idf_component.yml`: external components `espressif/mqtt` and `espressif/qrcode` from the ESP Component Registry (downloaded into `managed_components/`, not committed).
*   `main/alarms.h`, `main/alarms.cpp`, `main/alarm_engine.h`: Local alarm (FR-17.x): `taskMeasure` passes every valid calibrated reading to `alarms::update()` (nothing is judged in setup mode); `AlarmEngine` and `BeepPattern` (header only, no ESP-IDF, so they can be tested on a PC) decide when an alarm starts and ends and when the buzzer sounds; `taskDisplay` takes `alarms::view()` for the blinking value and calls `alarms::acknowledge()` on a BOOT press or `display off`. Optional active buzzer (`CONFIG_WS_BUZZER`, `CONFIG_WS_BUZZER_ACTIVE_LOW`, `BUZZER_PIN`) driven by a one-shot `esp_timer`; the `alarm` console command. The namespace is `alarms`, since `alarm()` is a POSIX function.
*   `main/settings.h`, `main/settings.cpp`: Per-installation settings (FR-12.1): Wi-Fi SSID and password, MQTT broker URI, user and password, station name, altitude, METAR airport, stored as one blob in NVS (namespace `settings`) or, while none is stored, the menuconfig values; read once by `settings::init()` right after `identity::init()` and fixed until the next start. Every module reads these through `settings::get()`, never the `config::` constants. `StoredSettings` is the NVS layout since v2.6.0 and must not change (checked by a `static_assert`), or an update would ignore the stored Wi-Fi settings; newer settings get an NVS key of their own, as the alarm limits (key `alarms`, no menuconfig values).
*   `main/provisioning.h`, `main/provisioning.cpp`: Setup mode (FR-12.2 to FR-12.7): entered and left through a restart (flag in `RTC_NOINIT_ATTR` memory); at start `provisioning::wanted_at_start()` decides, and `provisioning::start()` replaces the whole network path (access point `ws-setup-xxxx` in AP+STA mode with a random password, captive DNS task, its own `esp_http_server` with the setup page and `/api/settings`, `/api/scan`, `/api/save`, `/api/status`, and a task that tests new Wi-Fi credentials and the broker before `settings::save()`); the `setup` console command; the display lines of the setup screen and the QR code that joins the access point (FR-12.8, encoded once at entry with `espressif/qrcode`, shown by `main.cpp` in turn with the text while no device is connected); the access point password (11 characters, FR-12.9) is drawn with `bootloader_random_enable()` on, since the radio is still off.
*   `main/setup_page.html`: The setup page (one file, no external resources), embedded with `EMBED_FILES`.
*   `main/Kconfig.projbuild`: "Weather Station" menuconfig menu for the measurement interval, the simulated sensor (FR-15.1, tests only), the buzzer (FR-17.6), the MQTT publish interval, the history log interval, the display switch-off time, and the factory defaults of the station name, the altitude, the METAR airport, the Wi-Fi credentials and the MQTT broker (replaced by a set stored from the setup page).
*   `main/main.cpp`: `app_main`, initialization, and the FreeRTOS tasks.

## Build and Run Process

**Dependencies:**

The external components are `espressif/mqtt` (ESP-MQTT), which is no longer part of ESP-IDF since v6.0, and `espressif/qrcode` (QR code encoder for the setup screen); the build downloads them automatically from the ESP Component Registry. Everything else uses ESP-IDF components:

*   `esp_driver_i2c` (`driver/i2c_master.h`): I2C master driver
*   `esp_driver_gpio`
*   `esp_wifi`, `esp_netif` (including SNTP), `esp_event`, `lwip`, `nvs_flash`
*   `esp_partition` (history partition), `console` (serial console), `esp_http_server` (web page), `esp_app_format` (firmware version)
*   `esp_http_client`, `esp-tls`, `mbedtls` (HTTPS request of the METAR and MQTT over TLS, both with the certificate bundle)
*   `bootloader_support` (`bootloader_random_enable()`: entropy source while the setup access point password is drawn, before the radio is on)
*   FreeRTOS (part of ESP-IDF)

In VS Code, keep the ESP-IDF extension setting `idf.enableUpdateSrcsToCMakeListsFile` off: when on, it inserts every new source file into the nearest `CMakeLists.txt`, including those of `managed_components/`, and breaks the build.

The Arduino libraries (`Wire.h`, `Adafruit_GFX.h`, `Adafruit_SSD1306.h`, `Adafruit_BME280.h`) are not used.

**Steps:**

1.  Activate the ESP-IDF environment:
    `source ~/.espressif/tools/activate_idf_v6.1.sh`
2.  Set the target (only needed once): `idf.py set-target esp32`
3.  Set the Wi-Fi credentials and the MQTT broker (only needed once): `idf.py menuconfig` → "Weather Station". They are stored in the local `sdkconfig`, which is not committed.
4.  Build: `idf.py build`
5.  Flash and open the serial monitor (adjust the port):
    `idf.py -p /dev/ttyUSB0 flash monitor`

## Development Conventions

*   The code is written in C++; the entry point is `extern "C" void app_main(void)`.
*   All configurable values belong in `main/config.h`; do not hard-code them elsewhere. Exceptions come from Kconfig (`idf.py menuconfig`) and are read into `config.h`: the measurement, MQTT publish and history log intervals, the display switch-off time, the simulated sensor switch (`CONFIG_WS_SENSOR_SIMULATED`, tests only), and per-installation settings (altitude, METAR airport) and secrets (station name, Wi-Fi credentials, MQTT broker URI and credentials), which are never committed. Since v2.6.0 the per-installation values are only factory defaults: code reads them through `settings::get()`, which returns the set stored from the setup page when there is one.
*   Use `ESP_LOGI`/`ESP_LOGW`/`ESP_LOGE` for serial output and return `esp_err_t` from driver functions.

The code is divided into five tasks, plus `taskReplay` with an MQTT broker and `taskMetar` when a METAR airport is configured:

*   **`taskMeasure`:** Measures the weather data from the BME280 sensor at the measurement interval (`CONFIG_WS_MEASURE_PERIOD_S`, default 2 seconds) and applies the calibration (`quality::apply`), so every consumer gets calibrated values; the sea-level pressure, the dew point, the pressure tendency and the forecast are derived where they are shown or sent. It also samples the Wi-Fi RSSI and keeps the lowest value since the last MQTT message in `SharedData::rssi_min` (FR-5.8).
*   **`taskDisplay`:** Updates the OLED display with the current weather data every 1 second. `taskMeasure` also wakes it with a task notification on each new measurement, so the measurement icon appears immediately and is cleared after `MEASURE_ICON_MS`. It also owns the display power (FR-9.x): the BOOT button ISR and the `display` console command post a request in `s_display_request` and notify it; it switches the panel off after `CONFIG_WS_DISPLAY_TIMEOUT_MIN` without interaction, and while off it draws nothing and sleeps until notified (at most `DISPLAY_OFF_WAKE_MS`, for the task watchdog).
*   **`taskPublish`:** Sends the latest valid measurement, with the lowest RSSI of the interval, to the MQTT broker at the publish interval (`CONFIG_WS_MQTT_PUBLISH_PERIOD_S`, default 60 seconds). Created only when Wi-Fi and a broker URI are configured.
*   **`taskLog`:** Stores the latest valid measurement in the flash history at the log interval (`CONFIG_WS_LOG_PERIOD_S`, default 60 seconds).
*   **`taskHealth`:** Network watchdog and health log (NFR-2.3, NFR-2.4), see `main/health.cpp`.
*   **`taskReplay`:** Sends the readings the broker missed from the flash history (FR-16.x), see `main/replay.cpp`. Created only with an MQTT broker and a working history.
*   **`taskMetar`:** Hourly check of the sea-level pressure against an airport METAR (FR-11.4), see `main/metar.cpp`.

The HTTP server runs in its own ESP-IDF task and reads the current data through `current_for_web()` in `main.cpp` (under `dataMutex`) the chart periods through `charts::snapshot()`, and the history (CSV, other periods) through `history::visit()`.

The ESP-IDF console REPL runs on the serial port (prompt `weather> `) with the `help`, `log`, `display`, `sys`, `cal`, `setup`, `alarm`, `ping` and `arp` commands; `log dump` silences other log output while it prints.

`taskMeasure`, `taskDisplay`, `taskPublish`, `taskLog`, `taskHealth` and `taskReplay` report to the task watchdog (NFR-2.6) at every cycle; a new periodic task should do the same with its longest regular cycle.

The tasks are synchronized via a mutex (`i2cMutex`) to control access to the I2C bus. A second mutex (`dataMutex`) protects the shared measurement data.

Wi-Fi and SNTP (`net_time`) and the MQTT client (`telemetry`) run in the background, driven by ESP-IDF events; network failures are never critical errors.

In setup mode (`provisioning`, after holding BOOT for 5 s, `setup`, or without an SSID) none of `net_time`, `telemetry`, `web_server`, `taskPublish`, `taskReplay`, `taskMetar` and the network watchdog start; `taskMeasure`, `taskDisplay` (setup screen, always on) and `taskLog` run as usual. The BOOT ISR also resets a one-shot FreeRTOS timer (`SETUP_HOLD_MS`); when it fires with the button still pressed, `provisioning::on_long_press()` restarts into or out of setup mode.

## Specification and Release Workflow

The functional specification of the station is `esp32-weather-station.md`. It is the only place where requirements of the station are added. Specification and firmware share one version number (SemVer), and each release is an annotated git tag `vX.Y.Z`.

The web frontend (`weather.elbastos.com.br`, fed by the MQTT messages, code in `frontend/`) has its own specification, `weather-frontend.md`, the only place where its requirements are added, and its own version number (SemVer). Its releases are annotated git tags `frontend-vX.Y.Z`, and its commits are named `Release frontend-vX.Y.Z: <summary>`. The workflow below applies to both, each with its own specification, version and tags (for the frontend, `git describe --tags --abbrev=0 --match 'frontend-v*'`; for the station, `--match 'v*'`).

**Version bump rules:**
*   New functional requirement → MINOR (1.0.0 → 1.1.0)
*   Fix, clarification, or refactoring without a new requirement → PATCH (1.1.0 → 1.1.1)
*   Incompatible change (hardware, pinout, removed functionality) → MAJOR

**When asked to process the proposed requirements:**
1.  Find every `[PROPOSED]` marker in the specification. If there is more than one, ask whether to release them together or one version each.
2.  Compute the new version from the latest tag of that product (`git describe --tags --abbrev=0 --match 'v*'` for the station, `--match 'frontend-v*'` for the frontend).
3.  Implement the code, following the conventions above.
4.  Update the specification:
    *   Replace `[PROPOSED]` with `[vX.Y.Z]`.
    *   Update the **Version** field.
    *   Add a row to the Revision History.
    *   Update the affected sections (architecture, interfaces).
    *   Remove items from section 7 that are now implemented.
5.  Update `CLAUDE.md`, `README.md` and `docs/` if the structure or usage changed.
6.  Run `idf.py build` (station) or the `pytest` tests in `frontend/` (frontend) and fix any errors.
7.  Stop and report what changed. Do not commit yet; the user tests on the board (or the server) first.
8.  After the user approves:
    *   Set the release date in the Revision History.
    *   Commit with the message `Release vX.Y.Z: <summary>`.
    *   Create an annotated tag: `git tag -a vX.Y.Z -m "<summary>"`.
    *   Do not push unless asked.

Older requirements and texts are never deleted, only marked; history lives in the git tags.
