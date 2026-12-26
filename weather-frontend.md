# Functional Specification: Weather Station Frontend

**Version:** 1.7.0

## Document Control

### Revision History

| Version | Date       | Changes                                   |
|---------|------------|-------------------------------------------|
| 1.0.0   | 2026-11-20 | Initial specification: authenticated, read-only web frontend at `weather.elbastos.com.br` fed by the MQTT messages of the stations. |
| 1.0.1   | 2026-11-20 | Broker access list optional: the broker is shared with other services and has none, so the backend account is protected by its password only (FR-1.3, FR-3.1 changed; section 6.5). Access list and TLS moved to section 7. |
| 1.0.2   | 2026-11-20 | Documentation only: the installation guide (`frontend/README.md`) rewritten as one sequence from `git clone` to the first login, with a check per step, the three accounts explained, Python older than 3.11 (`uv`), and troubleshooting. |
| 1.0.3   | 2026-11-25 | Station page: chart grid lines at round values, so a point lies at the height of the value its label shows, as on station v2.8.2 (station FR-8.4); the footer as a list of labelled lines aligned to the left, with the label above its text on a phone (FR-4.2 changed). |
| 1.0.4   | 2026-11-25 | The pages link their style sheet, scripts and icon with the frontend version as a query (`/static/style.css?v=1.0.4`), so a browser that keeps an older copy loads the new files after a release; Chrome showed the v1.0.3 footer with the v1.0.2 style sheet until a forced reload (FR-4.8 changed). |
| 1.0.5   | 2026-11-25 | Station page: the chart cursor shows its value with two decimals (`26.17 °C`), so the label matches the height of its dot, as on station v2.8.3 (station FR-8.7; FR-4.2 changed). |
| 1.0.6   | 2026-12-09 | Overview and station page: values with two decimals (`23.45 °C`, `1013.25 hPa`), as the chart cursor and as station v2.8.5 (FR-4.5 changed). |
| 1.0.7   | 2026-12-12 | Documentation only: the broker now also has a TLS listener on port 8883 (Let's Encrypt certificate, TLS 1.2 kept for an older device), which the stations use since station v2.9.0 (station FR-6.8). The backend stays on the plain local listener, which never leaves the server (section 6.5). The TLS part of the section 7 item is done; the access list stays open. |
| 1.1.0   | 2026-12-12 | Reads the MQTT interface version 3 of the station (station v3.0.0) next to version 2: data per sensor position (`.../data/<index>`), the version field `schema` (a later version is dropped and logged), the cleared v2 data topic ignored, and the new `health` message, kept per station (FR-3.10, FR-3.11; FR-3.1, FR-3.4, FR-3.5, FR-3.7 changed). The station footer shows the heap, the uptime and start reason, TLS, Wi-Fi drops and rejected samples, and the age of the health message (FR-4.9; FR-4.2 changed). Database schema 2 (table `health`). Installed before any station runs v3.0.0. |
| 1.2.0   | 2026-12-17 | Alerts as push notifications to a phone over ntfy: a station not online for 10 minutes, the broker not reachable, or a value beyond a configured limit, each reported once at its start and once at its end, also across restarts; off until `[alerts]` is configured (FR-6.1 to FR-6.7), with the command `alert test`. Readings a station replays after a connection loss (station FR-16.3) are stored but never shown or judged as current (FR-3.12; FR-3.4, FR-4.3 changed). Database schema 3 (tables `alerts`, `alert_messages`). Installed before any station replays readings (station FR-16.6). |
| 1.3.0   | 2026-12-17 | Station page: the chart periods 30 days (points of 6 hours) and 1 year (points of a day), with a band from the lowest to the highest reading of each point; loaded only when chosen, kept by the backend for 10 minutes (FR-5.5 to FR-5.9; FR-4.2, FR-5.2, NFR-1.1 changed). New settings `time_zone` and `long_chart_cache_s`, both with defaults. The database schema is unchanged. |
| 1.4.0   | 2026-12-23 | Overview and station page: a weather icon next to the forecast, from the Zambretti letter in six groups (sunny, partly cloudy, showers, cloudy, rain, storm), drawn as inline SVG in the colors of the theme (FR-4.10; FR-4.1, FR-4.2 changed). The page built into the station keeps its text-only card. No change of the backend or the database. |
| 1.5.0   | 2026-12-23 | Station page: the Temperature, Humidity and Pressure cards show an icon for their quantity (thermometer, drop, barometer dial) at the right of the label line, in the color of their chart line (FR-4.11; FR-4.2 changed). The overview and the page built into the station keep their cards without these icons. No change of the backend or the database. |
| 1.6.0   | 2026-12-23 | Station page: every chart shows the lowest and the highest reading of the chosen period (1 hour to 1 year) with its time, from the stored readings, not the averaged points; updated by live readings, and every 5 minutes while 1 hour is chosen (FR-5.10; FR-4.2, FR-5.6 changed). The chart endpoints carry `extremes` per sensor (section 6.2). The database schema is unchanged. |
| 1.6.1   | 2026-12-26 | Fixes, no new requirement. Logins sent at the same time no longer pass the limit of 5 failures together, and passwords are checked one at a time (FR-2.6 changed). A message with a number that is not finite or too large, or with text that is not valid Unicode, is malformed; one such value broke the overview for every station (FR-3.7 changed). A reading dated more than 5 minutes ahead of the server clock is malformed; it stayed the current one until that time (FR-3.4, FR-3.7 changed). The stored readings are counted only for the station page and at most once per minute, no longer for every chart (NFR-1.1 changed; new setting `history_totals_cache_s`). The database schema is unchanged. |
| 1.6.2   | 2026-12-26 | `/healthz` also answers `503` while received messages cannot be stored, e.g. with a full disk; it answered `ok` while readings were lost (NFR-2.4 changed). The database index on the time alone is dropped at start-up: only the retention used it, which now deletes sensor by sensor, and it took about a third of the database. The file shrinks only with a `VACUUM` (`frontend/README.md`). The data and the schema version are unchanged. |
| 1.7.0   | 2026-12-26 | The overview and the station page show the version of the frontend at their foot; before, it could only be found in `/api/me` and in the page source (FR-4.12; FR-4.1, FR-4.2 changed). Documentation: the optional daily copy of the backups to a PC, which runs outside the service (NFR-2.3 changed); history of the health figures and an external monitor added to section 7. The database schema is unchanged. |

### Requirement Markers
*   **`[PROPOSED]`**: The requirement is new and not implemented yet.
*   **`[vX.Y.Z]`**: The requirement was added in this version of the frontend.
*   **`[CHANGED vX.Y.Z]`**: The requirement was modified in this version.
*   **`[REMOVED vX.Y.Z]`**: The requirement was dropped in this version. Its text is kept and struck through (`~~...~~`).
*   Requirement IDs are never reused or renumbered.

### Relation to the Station Specification
The station firmware is specified in `esp32-weather-station.md` (referred to here as **the station spec**; its requirements are cited as "station FR-x.y"). This document specifies a separate product, the **frontend**, with its own requirement IDs and its own SemVer version. Releases are annotated git tags `frontend-vX.Y.Z`, so they never collide with the firmware tags `vX.Y.Z`. The version bump rules of the station spec apply unchanged.

The frontend depends only on the MQTT interface of the station (station FR-6.x, FR-10.4, FR-6.7, FR-11.4, FR-13.x). It never talks to a station directly.

## 1. Introduction

### 1.1 Purpose of the Document
This document describes the functional and non-functional requirements of the weather station frontend: a web application on the internet that shows the data of every station, published over MQTT, behind a login.

### 1.2 Scope
In scope: receiving the MQTT messages of all stations, storing them, the web page with current values and charts per station and per sensor, user authentication, and the deployment behind the existing nginx server.

Out of scope: any action that changes a station (calibration, settings, setup mode, display); the frontend is read-only (FR-1.3). The nginx installation, the TLS certificates and the DNS name `weather.elbastos.com.br` exist already. The MQTT broker exists already and runs on the same server.

### 1.3 Target Audience
Developers and testers of the frontend, and the administrator of the server.

## 2. Product Overview

### 2.1 Brief Description
A backend service on the server subscribes to the topics of all stations on the local MQTT broker, stores every reading in an SQLite database and serves a web page through nginx at `https://weather.elbastos.com.br/`. After login, the page shows one card per station and, inside it, one card per sensor, with the same values, charts and details as the page built into the station (station FR-8.x), updated live as new messages arrive.

```
 Stations (ESP32)              Server (internet)
 ┌──────────────┐   mqtts    ┌───────────────────────────────────────────────┐
 │ ws-a0b7…a842 │──────────▶ │ MQTT broker ──localhost──▶ weather-frontend   │
 └──────────────┘            │  (existing)   subscribe     (Python service)  │
 ┌──────────────┐   mqtts    │                             │     ▲           │
 │ ws-…         │──────────▶ │                       SQLite DB    │ HTTP      │
 └──────────────┘            │                                    │ 127.0.0.1 │
                             │ Browser ──https──▶ nginx (existing)┘           │
                             └───────────────────────────────────────────────┘
```

### 2.2 Goals and Vision
*   See every station from anywhere, without opening ports on the home network.
*   Keep a history longer than the 7 days of charts the station serves, independent of the station's own flash history.
*   Be ready for several stations and several sensors per station, which the station spec already allows in its identifiers (station FR-10.3) but the hardware does not have yet (station section 7).
*   Later: become the place where stations are managed (see section 7); version 1 stays read-only.

## 3. Functional Requirements

### 3.1 General
*   **FR-1.1** [v1.0.0]: The frontend MUST be served at `https://weather.elbastos.com.br/` through the existing nginx server, which terminates TLS and forwards to the backend on `127.0.0.1` (section 6.3). The backend MUST NOT listen on a public address.
*   **FR-1.2** [v1.0.0]: Every page and every API endpoint except the login page (FR-2.2), the static files under `/static/` (style sheet, scripts, icon; they hold no data) and `/healthz` (NFR-2.4) MUST require an authenticated session (FR-2.x). An unauthenticated request for a page is redirected to `/login?next=<path>`; one for an API endpoint gets `401 Unauthorized` with no data.
*   **FR-1.3** [v1.0.0, CHANGED v1.0.1]: Since v1.0.1 the read-only behavior is enforced by the code alone: the broker is shared with other services and has no access list, and adding one would restrict every account (section 6.5); a read-only access list for the backend account is optional and planned for a later version (section 7). The frontend MUST be read-only toward the stations: it offers no control that sends anything to a station, and the backend MUST NOT publish any MQTT message; the code has no publish call. Before v1.0.1: "This is enforced twice: the code has no publish call, and the broker account of the backend may only subscribe (FR-3.1)."
*   **FR-1.4** [v1.0.0]: All texts of the page are in English, as on the station. Times are shown in the time zone of the browser, in 24-hour format, as on the station page.

### 3.2 Authentication
*   **FR-2.1** [v1.0.0]: Access MUST be limited to user accounts created by the administrator. There is no self-registration and no password reset by e-mail. All users have the same rights: they see every station (roles and per-user station lists: section 7).
*   **FR-2.2** [v1.0.0]: The login page (`/login`) MUST ask for a user name and a password and, on success, create a session and redirect to `next` (only a path on the same site; anything else goes to `/`). A failure shows `Invalid user name or password` without saying which of the two was wrong.
*   **FR-2.3** [v1.0.0]: Passwords MUST be stored only as Argon2id hashes (`argon2-cffi` defaults). A password needs at least 10 characters.
*   **FR-2.4** [v1.0.0]: A session MUST be a random token of 256 bits in a cookie `ws_session` with the attributes `Secure`, `HttpOnly`, `SameSite=Lax` and `Path=/`. The database keeps only the SHA-256 of the token, the user, the creation time, the time of the last request and the expiry. A session expires 30 days after its last use (`session_days` in the configuration) and is renewed at most once per hour, so not every request writes to the database. Every page load sends the cookie again with a fresh lifetime, so it lasts as long as the session on the server.
*   **FR-2.5** [v1.0.0]: The page MUST show the user name and a `Log out` link in its header. Logging out (`POST /logout`) deletes the session in the database and the cookie. Changing a user's password or deleting the user ends all of their sessions.
*   **FR-2.6** [v1.0.0, CHANGED v1.6.1]: Since v1.6.1 an attempt counts from its start and is taken back when it succeeds, so attempts sent at the same time cannot pass the limit together; passwords are checked one at a time, since each check takes 64 MiB of RAM (NFR-1.3), and further logins wait. Repeated failures MUST be slowed down: after 5 failed logins for the same user name or from the same client address within 15 minutes, further attempts for that name or address are refused (`429 Too Many Requests`, `Too many attempts, try again later`) until the 15 minutes have passed. Each failure is logged with the address and the user name; the password never is. The client address comes from `X-Forwarded-For` only when the request arrives from the trusted proxy (`127.0.0.1`).
*   **FR-2.7** [v1.0.0]: Requests that change state (`POST /login`, `POST /logout`) MUST be refused when their `Origin` header is present and is not the public origin of the frontend (protection against cross-site request forgery in addition to `SameSite`). The public origin is `public_origin` in the configuration file, default `https://weather.elbastos.com.br`; a local test sets `http://localhost:8081` (section 6.6).
*   **FR-2.8** [v1.0.0]: Users MUST be managed on the server with a command-line tool (section 6.4): `user add <name>`, `user passwd <name>`, `user del <name>`, `user list` (name, creation time, last login, number of open sessions). Passwords are read from the terminal without echo, never from the command line.

### 3.3 MQTT Ingestion
*   **FR-3.1** [v1.0.0, CHANGED v1.0.1, CHANGED v1.1.0]: Since v1.1.0 it also subscribes to `weather-station/+/data/+` and `weather-station/+/health` (FR-3.10). Since v1.0.1 the access list is optional (FR-1.3); before, the text read "whose access list allows only reading `weather-station/#`". The backend MUST connect to the Mosquitto broker on the same server (default `mqtt://127.0.0.1:1883`, configurable) with a user name and password of its own (Mosquitto `password_file`). It subscribes with QoS 1 to:
    *   `weather-station/+/info` (station FR-10.4),
    *   `weather-station/+/status` (station FR-6.7),
    *   `weather-station/+/data` (station FR-6.3, FR-10.4),
    *   `weather-station/+/metar` (station FR-11.4).
    The prefix `weather-station` is configurable, like `MQTT_TOPIC_PREFIX` of the station.
*   **FR-3.2** [v1.0.0]: The backend MUST use a persistent MQTT session (client ID `mqtt.client_id` of the configuration, default `weather-frontend`, clean session off), so the broker queues the QoS 1 messages that arrive while the backend restarts and delivers them on reconnection; no reading is lost by an update of the frontend. Retained messages received on (re)subscription are handled like any other message; a reading already stored is not stored twice (FR-3.4).
*   **FR-3.3** [v1.0.0]: Stations MUST be discovered automatically: the first message of any of the four topics with a new `<device_id>` creates the station. The `info` message fills or replaces its name, firmware, intervals, altitude and sensor list; the `status` message its online status with the time it was received. A station whose `info` has not arrived yet is shown with its device identifier only.
*   **FR-3.4** [v1.0.0, CHANGED v1.1.0, CHANGED v1.2.0, CHANGED v1.6.1]: Since v1.6.1 a message whose `time` is more than 5 minutes ahead of the server clock is malformed (FR-3.7) and not stored. Since v1.2.0 a replayed reading is stored as well, but never as the latest one (FR-3.12). Since v1.1.0 this also holds for the data messages of version 3 on `.../data/<index>`, where `rssi_dbm` comes only with position 0 (FR-3.10). Every `data` message MUST be stored as one reading, keyed by device, sensor (`sensor_id` of the message) and `time`: `temperature_c`, `humidity_rh`, `pressure_hpa`, `pressure_msl_hpa`, `dew_point_c` and `rssi_dbm` as received, plus the time the backend received it. A reading with a key already stored is ignored (QoS 1 may deliver a message twice; retained messages come again on every connection). A message without `time` (station clock not synchronized, station FR-5.1) is stored with the receive time and marked, so it is shown but can be told apart; it is left out of the live chart update, and a retained copy of it that arrives again on reconnection is not stored a second time.
*   **FR-3.5** [v1.0.0, CHANGED v1.1.0]: Since v1.1.0 these fields come only with position 0 from a station of v3.x (FR-3.10). The tendency and forecast fields of a `data` message (`pressure_trend_hpa`, `pressure_trend`, `forecast_code`, `forecast`, station FR-13.1, FR-13.2) are kept only with the latest reading of each sensor, not in the history: they are derived values that the station computes from its own history, and the frontend shows them as received.
*   **FR-3.6** [v1.0.0]: The latest `metar` message of each station MUST be kept (one per station, replaced by each new one) and shown in the station details (FR-4.6).
*   **FR-3.7** [v1.0.0, CHANGED v1.1.0, CHANGED v1.6.1]: Since v1.6.1 also malformed: a message of any type with a number that is not finite (`NaN`, `Infinity`) or does not fit into 64 bits, in any field, or with text that is not valid Unicode, and a reading dated ahead of the server clock (FR-3.4). Since v1.1.0 also malformed: a `schema` that is not a version number or is above 3, and a version 3 data message whose `index` differs from the position in its topic; an empty payload on `.../data` is not malformed but ignored (FR-3.10). Malformed messages (not JSON, `device_id` in the payload different from the topic, values out of the station's sensor range, station FR-1.6) MUST be dropped and logged with the topic and the reason, at most once per minute per station and reason. They never stop the ingestion.
*   **FR-3.8** [v1.0.0]: A station sensor is any `sensor_id` listed in the `info` message or seen in a `data` message. When the `info` message of a station lists, at a position (`index`), a sensor identifier different from the one before, the change is recorded with its time (a sensor replacement, station FR-10.7); the readings of the old sensor stay in the history under its identifier. The charts of a position continue across a replacement, as on the station (station FR-10.5).
*   **FR-3.9** [v1.0.0]: Fields of a station with an older firmware that does not send them (e.g. `pressure_msl_hpa` before station v2.4.0) are stored as empty and shown as `–`. Stations before v2.0.0 (topic `weather-station/data` without a device identifier) are not supported.
*   **FR-3.10** [v1.1.0]: The backend MUST read the MQTT interface version 3 of the station (station FR-14.1 to FR-14.5) next to version 2, so it is installed before any station is updated, and stations of v2.x and v3.x can share the broker. Changes FR-3.1, FR-3.4, FR-3.5 and FR-3.7.
    *   **Topics:** it also subscribes with QoS 1 to `weather-station/+/data/+` (data per sensor position, station FR-14.1) and `weather-station/+/health` (station FR-14.3). The subscription to `weather-station/+/data` stays for the stations of v2.x.
    *   **Version:** a JSON message without `schema` is read as version 2, with `"schema":3` as version 3 (station FR-14.2). A higher version is dropped and logged as malformed (FR-3.7, reason `schema N not supported`), so a later station firmware cannot be misread. Fields the backend does not know are ignored.
    *   **Data of version 3:** stored as in FR-3.4. The position in the topic has to equal `index` in the payload, otherwise the message is malformed (FR-3.7). `rssi_dbm` and the tendency and forecast fields (FR-3.5) come only with position 0; a reading without them stores them as empty.
    *   **Cleared topic:** an empty retained message on `weather-station/<device_id>/data` is the station of v3.x clearing its v2 topic (station FR-14.1). It is ignored without a log entry; until now an empty payload was malformed.
*   **FR-3.11** [v1.1.0]: The latest `health` message of each station (station FR-14.3) MUST be kept, one per station, replaced by each new one, with its receive time (table `health`, section 5.2). It is not kept as history. The info message gives the period of the health messages (`health_period_s`).

*   **FR-3.12** [v1.2.0]: The backend and the pages MUST handle the readings a station replays after a connection loss (data messages with `"replayed":true`, station FR-16.3). Installed before any station sends them (station FR-16.6). Changes FR-3.4 and FR-4.3.
    *   **Stored** like any other reading (FR-3.4), so charts and CSV have no gap. A reading already stored is skipped.
    *   **Never current:** a replayed reading does not become the latest reading of its sensor, does not count for the station state (FR-4.4) and does not trigger a value alert (FR-6.3). Before, an open page showed any reading that arrived as the current one, whatever its time.
    *   **Open pages:** replayed readings are not sent to the pages one by one. While they arrive, the pages of the station are told at most every 30 s, and once at the end, to reload their charts.
    *   A replayed message without a valid `time` is malformed (FR-3.7).

### 3.4 Web Page
The layout has two levels: the **overview** (`/`) with one card per station, and the **station page** (`/station/<device_id>`) that shows one station as the page built into the station does, with one card per sensor. Both share the look of the station page: the same colors, fonts, light/dark theme and chart drawing (the code of `main/web_page.html` is reused).

*   **FR-4.1** [v1.0.0, CHANGED v1.4.0, CHANGED v1.7.0]: [v1.7.0] The version of the frontend stands at the foot of the page (FR-4.12). [v1.4.0] The forecast line starts with a weather icon (FR-4.10). The **overview** MUST show one card per station, sorted by name (stations without a name by device identifier, after the named ones). Mock-up (wide screen; on a phone the station cards stack in one column):

    ```
    ┌ Weather Stations ───────────────────────────────────────── admin · Log out ┐
    │ ┌ Varanda ───────────────── ● online ─┐ ┌ Escritório ──────── ○ offline ──┐ │
    │ │ ws-a0b76551a842 · -67 dBm · 12 s ago│ │ ws-0c8b95f1e2d0 · last 2 h ago  │ │
    │ │ ┌ bme280-3fa91c07 ────────────────┐ │ │ ┌ bme280-91aa0e33 ────────────┐ │ │
    │ │ │ 23.4 °C   56.1 %RH  1012.9 hPa ↓│ │ │ │ 21.0 °C  48.3 %RH 1013.4 hPa│ │ │
    │ │ │ dew 14.2  falling −1.8 in 3 h   │ │ │ │ (greyed: offline)           │ │ │
    │ │ │ Showery, becoming less settled  │ │ │ └─────────────────────────────┘ │ │
    │ │ └─────────────────────────────────┘ │ └─────────────────────────────────┘ │
    │ │ ┌ (second sensor, when present) ──┐ │                                     │
    │ └─────────────────────────────────────┘                                     │
    └─────────────────────────────────────────────────────────────────────────────┘
    ```

    *   **Station card:** the name (or the device identifier when there is none) as a link to the station page; the status (FR-4.4); the device identifier; the RSSI of the latest reading (`rssi_dbm`, with the signal bars of station FR-5.7 derived from it); the age of the latest reading (`12 s ago`).
    *   **Sensor card**, one per sensor position of the station, in the order of `index`: the sensor identifier, and one value per channel of the sensor as listed in the `info` message (`channels`: identifier, unit, resolution). For the BME280 channels this is the temperature; the humidity with the dew point below it; the sea-level pressure with the tendency arrow and text below it (station FR-13.1); and the forecast text (station FR-13.2) on a line of its own. A channel the frontend does not know is shown with its identifier, value and unit as received, so a new sensor type needs no change of the layout.
*   **FR-4.2** [v1.0.0, CHANGED v1.0.3, CHANGED v1.0.5, CHANGED v1.1.0, CHANGED v1.3.0, CHANGED v1.4.0, CHANGED v1.5.0, CHANGED v1.6.0, CHANGED v1.7.0]: [v1.7.0] The version of the frontend stands below the footer (FR-4.12). [v1.6.0] Each chart shows the lowest and the highest reading of the chosen period in its title line (FR-5.10). [v1.5.0] The Temperature, Humidity and Pressure cards show an icon for their quantity in the label line (FR-4.11). [v1.4.0] The Forecast card shows a weather icon to the left of its text, which the page of the station does not (FR-4.10). [v1.3.0] The page has two more chart periods than the page of the station, 30 days and 1 year (FR-5.5). [v1.1.0] For a station of v3.x the footer also shows the heap figures and the other health figures (FR-4.9). The **station page** MUST show the same content as the page of the station (station FR-8.2 to FR-8.9, FR-10.5, FR-11.x, FR-13.x), with these differences:
    *   **Header:** `Weather Station · <name>` and, on the right, the status (FR-4.4), the RSSI and the age of the latest reading, plus a link back to the overview.
    *   **One sensor card per sensor position**, each holding its value cards (as on the station: Temperature, Humidity with dew point, Pressure (sea level) with station pressure and tendency, Forecast) and below them its three charts (temperature, humidity, sea-level pressure). With a single sensor the page looks like the station page; with several, each sensor card has a heading with the sensor identifier and position (`bme280-3fa91c07 · position 0 · i2c@0x76`).
    *   **Chart periods:** 1 hour, 24 hours (default) and 7 days, chosen with buttons shared by all charts of the page and remembered by the browser, as in station FR-8.4. One cursor is shared by all charts of the page, with the behavior of station FR-8.7 (mouse and touch). [v1.0.3] The value axis has its grid lines at round values, as in station FR-8.4 since station v2.8.2; before, the lines were at thirds of the range and only their labels were rounded, so a point could lie off the line of its value. [v1.0.5] The cursor label shows two decimals, as in station FR-8.7 since station v2.8.3; with one decimal a point of 26.17 was labelled `26.2` but lay below the `26.2` line.
    *   **Footer:** device identifier, firmware, the intervals (measure, publish, log), the altitude, per sensor its identifier with `calibrated` and the offsets as tooltip when any offset is not 0 (from `info`, station FR-11.1), the METAR check (FR-4.6), and the CSV download link (FR-4.7). The heap figures of station FR-8.9 are not shown: they are not part of the MQTT messages. [CHANGED v1.0.3] The footer is a list of labelled lines, all aligned to the left, as on station v2.8.2: **Station** (name, device identifier, sensors with `calibrated`), **System** (firmware, intervals, altitude), **METAR** (FR-4.6), **Charts** (what a chart point is), **History** (CSV link, FR-4.7, and the number of stored readings) and **Sensors** (sensor replacements, only when there are any). On a screen narrower than 560 px the label stands above its text. Before v1.0.3 the firmware line, aligned to the right, dropped below the CSV link when both did not fit on one line, and on a phone it broke into right-aligned lines between left-aligned ones.
*   **FR-4.3** [v1.0.0, CHANGED v1.2.0]: Since v1.2.0 replayed readings do not go to the pages one by one; the pages reload their charts instead (FR-3.12). The pages MUST update live: the browser keeps one Server-Sent Events connection (`/api/events`, section 6.2) and applies each new reading, status, info or METAR message to the cards at once, and adds each new reading to the charts as the station page does (averaged into the last point while it is younger than one bucket). When the connection drops, the browser reconnects (after 5 s, then doubling up to 60 s) and reloads the current data and the charts, since events may have been missed. The page also reloads them when it becomes visible again (browsers slow down hidden pages, station FR-8.4 since v1.8.5) and every 30 minutes.
*   **FR-4.4** [v1.0.0]: Each station MUST show one of three states:
    *   **online** (green dot): the latest `status` message is `online` and a reading arrived within 3 publish intervals plus 10 s (`publish_period_s` of `info`, 60 s if unknown);
    *   **no data** (amber dot): the latest `status` is `online`, but no reading arrived within that time (e.g. sensor error, station FR-6.2);
    *   **offline** (grey ring): the latest `status` is `offline` (the last will of the station, station FR-6.7), with `last seen <age>` from the latest message of any kind.
    The cards of a station that is not online are shown greyed, with the last values and their age. A station without any `status` message yet counts as online while its readings are recent.
*   **FR-4.5** [v1.0.0, CHANGED v1.0.6]: [v1.0.6] Temperature, humidity, dew point and pressure (also the station pressure and values of other channels) are shown with two decimals on the overview and the station page, as on the station page since station v2.8.5 and as the chart cursor (FR-4.2); the tendency and the METAR check keep one decimal. On the overview the values of a sensor sit in columns as wide as their value line, wrapping when they do not fit, so `1013.25 hPa ↓` stays inside its card. Before v1.0.6: Values MUST be shown with the precision of the station page: one decimal for temperature, humidity, dew point and pressure; the tendency with one decimal and its class, e.g. `↓ -1.8 hPa in 3 h, falling`; `–` for a value that is missing.
*   **FR-4.6** [v1.0.0]: The station footer MUST show the METAR check as the station page does (station FR-11.4): airport, time of the observation, reference QNH, station QNH, difference, the median with the number of samples, and the two suggestions; `–` when the station has no METAR airport.
*   **FR-4.7** [v1.0.0]: The station page MUST offer the stored readings of the station as a CSV file, `history-<device_id>.csv`, with the columns `device_id,sensor_id,time,temperature_c,humidity_rh,pressure_hpa,pressure_msl_hpa,dew_point_c,rssi_dbm`, sent gzip-compressed by the backend to clients that accept it. The file covers the whole stored history by default; `from` and `to` (Unix times) limit it.
*   **FR-4.8** [v1.0.0, CHANGED v1.0.4]: The page MUST work without external resources (no CDN, no web fonts, no analytics), adapt to phone screens and follow the light/dark setting of the browser, like the station page (station FR-8.2). It carries the tab icon of the station page. [v1.0.4] The pages MUST link their files under `/static/` with the frontend version as a query (`/static/style.css?v=1.0.4`), so each release changes their addresses and every browser loads the new files; the pages themselves are never cached (`no-store`). Before v1.0.4 a browser could keep using an older style sheet or script after a release: Chrome showed the footer of v1.0.3 with the style sheet of v1.0.2 (labels not bold, texts indented) until a forced reload.
*   **FR-4.9** [v1.1.0]: The station footer MUST show the health of a station of v3.x (FR-3.11), so its memory and stability can be followed without the local network. Before, the heap figures of station FR-8.9 were not shown, because the MQTT messages did not carry them (FR-4.2).
    *   **System line:** after the firmware, the intervals and the altitude: `heap 119 KB free (min 78 KB, largest block 108 KB)` as on the station page, then `up 3 d 4 h` and the start reason (`power-on`; `task watchdog (taskLog)` with the silent task of station NFR-2.6), then `MQTT TLS` or `MQTT unencrypted`.
    *   **Problems only:** `Wi-Fi drops N` and `rejected samples N` are added only when they are above 0, with the count per reason as a tooltip.
    *   **Age:** the time of the health message, e.g. `health 4 min ago`. It is marked `late` when it is older than twice `health_period_s` while the station is online (FR-4.4).
    *   **Stations of v2.x:** no health line, as before.
*   **FR-4.10** [v1.4.0]: The forecast (station FR-13.2) MUST be shown with a **weather icon** next to its text, so the expected weather can be read at a glance. Changes FR-4.1 and FR-4.2. The page built into the station keeps its text-only card.
    *   **Icon from the letter:** the icon follows from `forecast_code` (the Zambretti letter), never from the text, in six groups:

        | Icon            | Drawing                          | Letters             | Meaning (examples)                                   |
        |-----------------|----------------------------------|---------------------|------------------------------------------------------|
        | `sunny`         | sun                              | A B C               | `Settled fine`, `Becoming fine`                      |
        | `partly-cloudy` | sun partly behind a cloud        | D F J               | `Fine, becoming less settled`, `Changeable, mending` |
        | `showers`       | sun, cloud and a few drops       | E G H I K N         | `Fine, possible showers`, `Showery, bright intervals` |
        | `cloudy`        | two clouds                       | L M Q T             | `Unsettled, probably improving`, `Mostly very unsettled` |
        | `rain`          | cloud with many drops            | O P R S U V W X     | `Changeable, some rain`, `Rain, very unsettled`      |
        | `storm`         | dark cloud with lightning and rain | Y Z               | `Stormy, may improve`, `Stormy, much rain`           |

        V never occurs (station FR-13.2) but has its group, so the table covers A to Z. A letter outside A to Z, or none, gives no icon.
    *   **Station page:** in the Forecast card, the icon (about 40 px high) stands to the left of the forecast text, centred on it; the note `Zambretti O, from pressure and tendency` stays below. On a narrow screen the icon keeps its size and the text wraps beside it. Mock-up:

        ```
        ┌ Forecast ──────────────────────────┐
        │  ☁   Showery, becoming less       │
        │ ╱╱╱  settled                       │
        │ Zambretti O, from pressure and     │
        │ tendency                           │
        └────────────────────────────────────┘
        ```
    *   **Overview:** the forecast line of a sensor card (FR-4.1) starts with the icon at the height of the text (about 1.2 em).
    *   **Without a forecast** (no tendency yet, `–`, station FR-13.1) there is no icon and the card keeps its current text. A live update (FR-4.3) changes the icon with the text; a station that is not online (FR-4.4) shows the icon of its last forecast, greyed with the card.
    *   **Drawing:** simple line icons drawn as inline SVG by the page scripts, from one table shared by both pages; no image files from elsewhere, no icon font, no inline style (FR-4.8, NFR-3.2). The lines use the text color of the theme; the sun is amber, the drops blue and the lightning yellow, with enough contrast in both the light and the dark theme. The icon is decorative (`aria-hidden`), since the text next to it says the same; its tooltip is the forecast text.
    *   **No day and night:** the icon shows a sun also at night. The forecast is a tendency for the next hours, not the sky of now, and the station sends no sunrise or sunset.
*   **FR-4.11** [v1.5.0]: The value cards of the **station page** MUST show an icon for their quantity, so each card can be told apart at a glance and matched to its chart. Changes FR-4.2. The overview (FR-4.1) and the page built into the station keep their cards without these icons.
    *   **Icons:**

        | Card                     | Drawing                                  | Color                                   |
        |--------------------------|------------------------------------------|-----------------------------------------|
        | Temperature              | thermometer with a bulb                  | the temperature series (`--temp`)       |
        | Humidity                 | water drop                               | the humidity series (`--hum`)           |
        | Pressure (sea level)     | barometer dial with a needle             | the pressure series (`--pres`)          |

        The color is that of the card's line in the charts (FR-4.2), so a card and its chart belong together visually. The icons are fixed drawings: the thermometer does not fill with the temperature, the needle does not follow the pressure.
    *   **Placement:** in the label line of the card, at its right end, about 22 px high; the label stays at the left. The value, unit and sub lines keep their place and size, so the value `1013.25 hPa` still fits in the narrowest card. Mock-up (▮ ◆ ◔ stand for the three icons):

        ```
        ┌ Temperature ──────────── ▮ ┐ ┌ Humidity ─────────────── ◆ ┐ ┌ Pressure (sea level) ─── ◔ ┐
        │ 25.78 °C                   │ │ 43.35 %RH                  │ │ 1009.20 hPa                │
        │                            │ │ dew point 12.37 °C         │ │ station 999.07 hPa         │
        └────────────────────────────┘ └────────────────────────────┘ └────────────────────────────┘
        ```
    *   **Other cards:** the Forecast card keeps the weather icon of FR-4.10 and gets no icon in its label line; a channel the frontend does not know (FR-4.1) gets no icon.
    *   **States:** the icon is shown also while the card has no value (`--.--`), and is greyed with the card when the station is not online (FR-4.4).
    *   **Drawing:** as in FR-4.10: simple line icons drawn as inline SVG by the page scripts, no image files, no icon font, no inline style (FR-4.8, NFR-3.2), with enough contrast in the light and the dark theme. The icon is decorative (`aria-hidden`), since the label says the same.
*   **FR-4.12** [v1.7.0]: The overview and the station page MUST show the version of the frontend at their foot, e.g. `Weather frontend v1.7.0`, in small muted text, so the administrator sees after an update which release is running. It is the version of the page as it was loaded; a page left open during an update shows the new one after a reload. The station footer keeps the version of the station firmware (FR-4.2). The login page does not show it. Changes FR-4.1 and FR-4.2.

### 3.5 History and Charts
*   **FR-5.1** [v1.0.0]: The backend MUST keep every reading for as long as the configuration says (`retention_days`, default 0 = forever). At the default publish interval of 60 s a sensor produces about 525,600 readings a year, some 40 MB of database with indexes. A daily job deletes readings older than the retention, when one is set.
*   **FR-5.2** [v1.0.0, CHANGED v1.3.0]: Since v1.3.0 there are also periods of 30 days and 1 year, with buckets aligned to local midnight (FR-5.5). The chart data MUST be averaged into time buckets by the backend, with the numbers of the station (station FR-8.4 since v2.3.2): 60 buckets of 1 minute for 1 hour, 96 of 15 minutes for 24 hours, 84 of 2 hours for 7 days, aligned to the bucket size in UTC. A bucket without readings is left out, and the page breaks the line after a gap longer than three buckets or three publish intervals, as on the station. The pressure chart shows `pressure_msl_hpa` (for readings without it, the station pressure reduced with the `altitude_m` of `info` and the formula of station FR-11.2).
*   **FR-5.3** [v1.0.0]: The resolution of the frontend charts follows the publish interval, not the measurement interval: with the default 60 s, the 1-hour chart has one reading per bucket, while the station page, fed every 2 s, is smoother. This is expected and is stated below the charts (`each point is the average of N minutes; readings every 60 s`).
*   **FR-5.4** [v1.0.0]: The administrator MUST be able to import a CSV file downloaded from a station (`/history.csv`, station FR-10.6 format: `device_id,sensor_id,seq,time,temperature_c,humidity_rh,pressure_hpa`) with the command-line tool (`import <file>`), so the frontend holds the history from before it was started. Rows already stored (same device, sensor and time) are skipped; rows without a time are skipped; `pressure_msl_hpa` and `dew_point_c` are computed from the station's `altitude_m` (from the latest `info`) and the formulas of station FR-11.2 and FR-11.3. The tool reports the rows read, stored and skipped.

*   **FR-5.5** [v1.3.0]: The station page MUST also offer the chart periods **30 days** and **1 year**, as two more buttons next to 1 hour, 24 hours and 7 days, for all charts of the page and remembered by the browser like these (FR-4.2). Changes FR-4.2 and FR-5.2. The page built into the station keeps its three periods.

    | Period  | Buckets | Each point    | Alignment |
    |---------|---------|---------------|-----------|
    | 30 days | 120     | 6 hours       | local midnight |
    | 1 year  | 365     | 1 day         | local midnight |

    *   **Local midnight:** in the time zone `time_zone` of the configuration (an IANA name, default `America/Sao_Paulo`), so a point of the 1-year chart is a calendar day. The shorter periods stay aligned in UTC. The UTC offset of today applies to the whole period; in a zone with daylight saving time, the days of the other half of the year are therefore shifted by an hour.
    *   **Less data than the period:** the chart begins with the first stored reading, as today. The history reaches back to the first reading the frontend received, or further with an import (FR-5.4), and is limited by `retention_days` (FR-5.1).
*   **FR-5.6** [v1.3.0, CHANGED v1.6.0]: [v1.6.0] The note below the charts ends with `min and max of the readings every 60 s`, and the lowest and highest reading of the whole period stand in the chart title line (FR-5.10). In these two periods each chart MUST show, besides the line of the averages, a **band from the lowest to the highest reading** of each bucket, in the color of the series with low opacity. An average of 6 hours or a day hides the extremes: a day from 15 to 32 °C is a point at about 23 °C.
    *   **Value axis:** covers the band, with grid lines at round values as in the other periods (FR-4.2).
    *   **Gaps:** the band breaks where the line breaks (longer than three buckets, FR-5.2).
    *   **Cursor:** its label also gives the extremes and, for 1 year, the date without a time, e.g. `23.41 °C (15.20 to 32.05) · 17/12/2026`.
    *   **Accuracy:** the extremes are those of the published readings (one per 60 s by default, FR-5.3), which is stated below the charts: `each point is the average of 1 d, the band its lowest and highest reading`.
    *   **Phone:** the cursor label is wider than half a chart there, so it is moved to stay inside the chart.
    *   The shorter periods have no band.
*   **FR-5.7** [v1.3.0]: The two periods MUST be loaded only when they are chosen, with an endpoint of their own (section 6.2), so opening a station page does not become slower.
    *   **While loading** the charts show `Loading…`; after a failure the page tries again as for the other periods.
    *   **Kept by the backend** for 10 minutes per station and period (`long_chart_cache_s`), since one reading changes a point of 6 hours or a day very little. Simultaneous requests for the same chart compute it only once. Readings imported or replayed (FR-3.12) appear at the latest after that time.
    *   **Live updates:** new readings go to the value cards and the shorter periods as before, not to these two; while one of them is shown, the page loads it again every 10 minutes.
*   **FR-5.8** [v1.3.0]: The time axis of the two periods MUST be readable on a phone: day and month for 30 days, month and year for 1 year, with as many labels as fit without overlapping. The labels of the 1-year chart stand at the first day of a month. While its data span less than about 100 days, it shows day and month instead.
*   **FR-5.9** [v1.3.0]: The first computation of a 1-year chart may take up to 3 s for a station with 4 sensors, and one from the cache at most 1 s; meanwhile other pages, the live updates and the ingestion go on. Changes NFR-1.1, whose 1 s stays for the other periods. No change of the database schema: the charts are computed from the stored readings. If the server turns out to be slower than this, a table of daily values is the next step.
*   **FR-5.10** [v1.6.0]: Each chart of the station page MUST show the **lowest and the highest reading of the chosen period**, with the time it was measured, for every period: 1 hour, 24 hours, 7 days, 30 days and 1 year. Changes FR-4.2, FR-5.6 and section 6.2. The page built into the station keeps its charts as they are.
    *   **What is shown:** in the title line of the chart, at its right end, `min 25.40 °C 13:07 · max 27.48 °C 13:30`, with two decimals as the cards (FR-4.5). On a screen narrower than 560 px it moves to a line of its own below the title. Mock-up:

        ```
        ┌──────────────────────────────────────────────────────────────────────────┐
        │ Temperature (°C)                 min 25.40 °C 13:07 · max 27.48 °C 13:30 │
        │ 27.5 ┤                                              ╭──╮                 │
        │ 26.5 ┤──╮                                    ╭─────╯   ╰──────           │
        │ 25.5 ┤   ╰──────────────────╮       ╭───────╯                            │
        │      └────────────────────────╰─────╯──────────────────────────────────  │
        │       12:38          12:53          13:07          13:22          13:36  │
        └──────────────────────────────────────────────────────────────────────────┘
        ```
    *   **Time of the extreme**, in the local time of the browser as the chart axis: `13:07` for 1 hour and 24 hours; `21/12 13:07` for 7 and 30 days; `21/12/2026` for 1 year. When the same value occurs more than once, the most recent one is shown. The full date and time is the tooltip of each value.
    *   **Which value:** the extremes of the stored readings (one per publish interval, 60 s by default, FR-5.3), not of the chart points: a point of the 1-hour to 7-day charts is an average, and the lowest point of a 7-day chart is the lowest 2-hour average, not the lowest reading. For 30 days and 1 year they are the ends of the band of FR-5.6. The station measures every 2 s, so a short peak between two published readings is not seen; this is stated below the charts with the existing note: `…; min and max of the readings every 60 s`. Readings replayed by the station (FR-3.12) count like the others.
    *   **Channels:** temperature, humidity and the sea-level pressure, as drawn in the chart (FR-5.2, with the same reduction for readings without `pressure_msl_hpa`); a channel the frontend does not know has no chart and no extremes.
    *   **Period:** the time span of the chart: the last 1, 24 or 168 hours up to now; for 30 days and 1 year from the start of the first bucket (local midnight, FR-5.5). With less data than the period, the extremes of the data there are.
    *   **Live updates:** in the periods of 1 hour to 7 days, a new reading (FR-4.3) that is lower than the minimum or higher than the maximum replaces it at once; an extreme that leaves the period is replaced when the charts are reloaded (FR-4.3), and while 1 hour is chosen the page also reloads them every 5 minutes, so they never lag the period by more than that. The extremes of 30 days and 1 year follow their charts, loaded again every 10 minutes (FR-5.7).
    *   **Without readings in the period:** `min – · max –`.
    *   **Greyed** with the chart when the station is not online (FR-4.4), with the extremes of its stored readings.
    *   **Backend:** the answers of the chart endpoints (section 6.2) carry per sensor and period an object `extremes` with, for `temperature_c`, `humidity_rh` and `pressure_msl_hpa`, the lowest and the highest value and their times: `{"temperature_c":{"min":25.40,"min_time":1798031220,"max":27.48,"max_time":1798032600},…}`; a channel without readings is left out. The extremes of 1 hour to 7 days are taken from the readings with the index on (device, sensor, time), within the 1 s of NFR-1.1; those of 30 days and 1 year are computed with their charts and kept in the same cache (FR-5.9). No change of the database schema.

### 3.6 Alerts
The frontend tells the administrator about a problem without anyone having to open the page. The alerts are configured on the server and only report; they send nothing to a station (FR-1.3).

*   **FR-6.1** [v1.2.0]: The backend MUST be able to send alerts as push notifications to a phone, set in the section `[alerts]` of the configuration file (NFR-3.3). Without it, no alert is sent.
    *   **Channel:** an HTTPS `POST` (certificate checked) to one topic of an [ntfy](https://ntfy.sh) server, set as the topic URL and an optional access token. The ntfy app shows it as a notification on every phone subscribed to the topic. The public server `ntfy.sh` and a server of one's own work alike.
    *   **Topic name is a secret:** on the public server, whoever knows the name of a topic without access control can read its messages and send others to it. The name therefore has to be long and random (e.g. from `openssl rand -hex 16`), and is treated like a password: only in the configuration file, never committed or logged.
    *   **Recipients:** whoever subscribes to the topic gets all alerts of all stations; this is not tied to the user accounts (FR-2.1).
    *   **Text:** in English (FR-1.4), with the station name (the device identifier when there is none), what happened, since when (server time zone) and the link to the station page, which opens when the notification is tapped and still asks for the login (FR-1.2). Example: `Varanda: offline since 14:32 (last reading 23.41 °C, 56.12 %RH, 1016.78 hPa)`.
*   **FR-6.2** [v1.2.0]: An alert MUST be sent when a station has not been online (FR-4.4: `offline` or `no data`) for 10 minutes without interruption (`offline_after_min`), and a second message when it is online again, with the length of the outage.
    *   **Short drops** below that time send nothing: a station reconnects on its own, and `offline` is also what the last will reports during a short Wi-Fi drop.
    *   **Exceptions:** stations listed in `ignore` (device identifiers), e.g. one taken out of service, send no alert of any kind.
    *   **Broker lost:** while the backend has no connection to the broker, it cannot judge the stations. It sends one alert for the broker after the same time instead of one per station, and a second message when the broker is reachable again. The 10 minutes of each station count anew from the reconnection, and from a start of the service.
    *   **Imported only:** a station known only from an imported file (FR-5.4), without any status or live reading, is not judged.
*   **FR-6.3** [v1.2.0]: An alert MUST be sent when a value of a sensor crosses a configured limit. A limit names the station, the sensor position (default 0), the value (`temperature_c`, `humidity_rh`, `pressure_msl_hpa` or `dew_point_c`), and `min`, `max` or both. There are none by default.
    *   **Not on one reading:** the value has to stay beyond the limit for 5 minutes (`limit_after_min`) and at least 2 readings. The time starts again when a reading is back inside the limit, or when readings are missing for longer than 3 publish intervals plus 10 s.
    *   **End:** a second message when the value is back inside by a margin (`hysteresis`, default 0.5 in the unit of the value), so a value that hovers at the limit does not send a series of alerts.
    *   **Live readings only:** replayed readings (FR-3.12), imported ones (FR-5.4) and those older than 10 minutes are not judged. While a station is not online its value alerts keep their state.
*   **FR-6.4** [v1.2.0]: Each problem MUST be reported once at its start and once at its end, also across restarts of the service: the open alerts and the messages not delivered yet are kept in the database (tables `alerts` and `alert_messages`, schema version 3, NFR-4.3). There are no reminders. An open alert whose limit was removed from the configuration, or whose station was added to `ignore`, ends without a message.
*   **FR-6.5** [v1.2.0]: Sending MUST NOT hold up the ingestion or the pages. A failed delivery is logged and repeated after 1 minute, doubling up to 1 hour, for at most 24 hours; the messages keep their order. A redirect counts as a failure. The topic URL and the token are never logged. Every alert is also written to the service log.
*   **FR-6.6** [v1.2.0]: The command `alert test` (section 6.4) MUST send a test notification and print the result, so the setup can be checked without waiting for a failure.
*   **FR-6.7** [v1.2.0]: A mistake in `[alerts]` (unknown value name, limit without `min` and `max`, missing or non-HTTPS topic URL) MUST stop the service at start-up with a message that names the setting, like any other error in the configuration file. A device identifier not seen yet is only a warning.
    *   **Not covered:** alerts run on the same server as the broker and the frontend, so they cannot report that this server is down. `/healthz` (NFR-2.4) is there for an external monitor.

## 4. Non-Functional Requirements

### 4.1 Performance
*   **NFR-1.1** [v1.0.0, CHANGED v1.3.0, CHANGED v1.6.1]: Since v1.6.1 the number of stored readings, which takes longer with every year of history, is counted only for the station page and kept for `history_totals_cache_s` (default 60 s). Since v1.3.0 the charts of 30 days and 1 year may take longer (FR-5.9). The overview and a station page MUST be complete (values and the charts of the selected period) within 1 s on a broadband connection, for up to 20 stations with 4 sensors each and one year of readings. The chart query uses an index on (device, sensor, time).
*   **NFR-1.2** [v1.0.0]: A new reading MUST appear on an open page within 2 s of its arrival at the broker.
*   **NFR-1.3** [v1.0.0]: The backend MUST run on a small server: below 150 MB of RAM and with negligible CPU at idle.

### 4.2 Reliability
*   **NFR-2.1** [v1.0.0]: The backend MUST run as a systemd service that restarts on failure, and reconnect to the broker automatically (after 1 s, doubling up to 60 s), logging each disconnection and reconnection.
*   **NFR-2.2** [v1.0.0]: The web part MUST keep serving the stored data while the broker is unreachable; the page then shows `live data unavailable` in its header instead of the station states.
*   **NFR-2.3** [v1.0.0, CHANGED v1.7.0]: The database MUST use SQLite in WAL mode, so page requests read while the ingestion writes; besides the readings, only sessions and logins are written. A daily online backup (`sqlite3 .backup`) to a configurable directory keeps the last 7 copies. [v1.7.0] These copies lie on the same server as the database. To survive its loss, the newest one can be copied to a PC once a day with `frontend/tools/backup-pull/` (optional; setup and restore in `frontend/README.md`): the PC fetches it over SSH with a key that can do nothing else on the server, keeps a copy only when SQLite finds it intact, holds the last 30, and shows a notification when the newest is older than 3 days. This tool runs on the PC and is not part of the service.
*   **NFR-2.4** [v1.0.0, CHANGED v1.6.2]: Since v1.6.2 it also answers `503`, with `messages not stored`, from the first message that could not be written to the database (e.g. disk full) until one is stored again. `/healthz` MUST answer without authentication with `200 ok` while the database is readable and the MQTT client is connected, `503` with the reason otherwise, and reveal nothing else, for external monitoring.

### 4.3 Security
*   **NFR-3.1** [v1.0.0]: Only nginx is reachable from the internet; the backend listens on `127.0.0.1`, and the broker port of the backend account is not exposed beyond what the stations already use.
*   **NFR-3.2** [v1.0.0]: Every answer MUST carry `Strict-Transport-Security`, `X-Content-Type-Options: nosniff`, `Referrer-Policy: same-origin` and a `Content-Security-Policy` that allows only resources of the same origin (`default-src 'self'`; inline scripts and styles only with a nonce or hash). The page inserts MQTT values (e.g. the station name) as text, never as HTML.
*   **NFR-3.3** [v1.0.0]: Secrets (broker password, database path) live in the configuration file `/etc/weather-frontend/config.toml`, readable only by the service user, and are never committed. The repository holds an example file with placeholders.
*   **NFR-3.4** [v1.0.0]: The service MUST run as an unprivileged user of its own (`weather-frontend`), with systemd hardening (`ProtectSystem=strict`, `ProtectHome=yes`, `NoNewPrivileges=yes`, `PrivateTmp=yes`, write access only to the database and backup directories).

### 4.4 Maintainability
*   **NFR-4.1** [v1.0.0]: Python 3.11 or later; dependencies pinned in `frontend/requirements.txt`: FastAPI with Uvicorn (web and SSE), `python-multipart` (login form), `aiomqtt` (MQTT), `argon2-cffi` (passwords); SQLite through the standard `sqlite3` module. Test tools in `frontend/requirements-dev.txt`. No JavaScript build step and no front-end framework: the page is plain HTML, CSS and JavaScript, like the station page.
*   **NFR-4.2** [v1.0.0]: The code lives in `frontend/` of this repository, divided into modules: `config` (configuration file), `db` (schema and queries), `ingest` (MQTT), `auth` (users, sessions, rate limit), `web` (pages, API, SSE), `cli` (command-line tool), and the static files. All configurable values are in the configuration file, with defaults in `config`.
*   **NFR-4.3** [v1.0.0]: The database schema carries a version number; each release that changes it migrates an existing database at start-up.
*   **NFR-4.4** [v1.0.0]: Tests (`pytest`) cover the parsing of each MQTT message type, including those of older firmware, the bucket averaging, the authentication and the CSV import.

## 5. Technical Architecture (Summary)

### 5.1 Components
*   **MQTT broker** (existing, same server): receives the messages of the stations; one extra account for the frontend, subscribe-only on `weather-station/#`.
*   **`weather-frontend` service** (Python, one process): an asyncio MQTT task that writes to SQLite and publishes events to an in-process broadcaster; a FastAPI application for the pages, the API and the SSE stream; a periodic task for retention, backups and session clean-up. [v1.2.0] With `[alerts]` configured, also a task that judges the stations every 10 s and sends the alerts (section 3.6).
*   **ntfy server** (external, or one's own) [v1.2.0]: takes the alerts over HTTPS and passes them to the subscribed phones.
*   **SQLite database** `/var/lib/weather-frontend/weather.db`.
*   **nginx** (existing): TLS, HTTP/2, gzip, reverse proxy to `127.0.0.1:8081`.

### 5.2 Data Model

| Table          | Key                              | Content |
|----------------|----------------------------------|---------|
| `stations`     | `device_id`                      | name, firmware, intervals, `altitude_m`, latest `info` JSON and its time, status and its time, last message time |
| `sensors`      | `device_id`, `sensor_id`         | type, position (`index`), address, channels JSON (with offsets), first and last seen |
| `readings`     | `device_id`, `sensor_id`, `time` | `temperature_c`, `humidity_rh`, `pressure_hpa`, `pressure_msl_hpa`, `dew_point_c`, `rssi_dbm`, `received_at`, `time_from_receipt` flag |
| `latest`       | `device_id`, `sensor_id`         | the latest `data` payload as received (with tendency and forecast) |
| `metar`        | `device_id`                      | the latest `metar` payload and its receive time |
| `health`       | `device_id`                      | [v1.1.0] the latest `health` payload and its receive time (FR-3.11) |
| `sensor_changes` | `device_id`, `index`, `time`   | old and new sensor identifier (FR-3.8) |
| `alerts`       | `key`                            | [v1.2.0] the open alerts: broker, station or limit, since when, when reported (FR-6.4) |
| `alert_messages` | `id`                           | [v1.2.0] notifications not delivered yet: creation time, text, link (FR-6.5) |
| `users`        | `name`                           | Argon2id hash, created, last login |
| `sessions`     | SHA-256 of the token             | user, created, last used, expiry |
| `meta`         | `key`                            | schema version |

## 6. Interfaces

### 6.1 MQTT (input)
As defined by the station spec: topics `weather-station/<device_id>/{info,status,data,metar}`, JSON payloads of station FR-6.3, FR-10.4, FR-11.4, FR-13.1, FR-13.2; status payloads `online` / `offline`. [v1.1.0] Also the version 3 topics `weather-station/<device_id>/data/<index>` and `weather-station/<device_id>/health` (station FR-14.1 to FR-14.3), and the `schema` field (FR-3.10). [v1.2.0] Also `"replayed":true` in a data message (station FR-16.3, FR-3.12).

### 6.2 HTTP API (internal to the page)
All endpoints need a session (FR-1.2) and answer JSON, except where noted. Besides these: `GET /login`, `POST /login` (form fields `username`, `password`, `next`), `POST /logout`, the pages `/` and `/station/<device_id>`, and `/static/`.

| Endpoint | Answer |
|----------|--------|
| `GET /api/me` | The user of the session; the page uses it to find out whether a lost event stream was a logout. |
| `GET /api/stations` | All stations with status, `info`, and per sensor the latest reading (overview). |
| `GET /api/stations/<device_id>` | One station: `info`, status, latest reading per sensor, `metar`, sensor changes. |
| `GET /api/stations/<device_id>/charts` | The three periods of FR-5.2 in one answer, per sensor: `{"periods":[{"hours":24,"bucket_s":900,"publish_period_s":60,"sensors":[{"key":"p0","sensor_id":…,"index":0,"records":[[time,t,rh,p_msl],…]}]}]}` (format of the station's `/api/charts`, grouped by sensor). [v1.6.0] Each sensor also carries `extremes`, the lowest and highest reading of the period per channel with their times (FR-5.10): `{"temperature_c":{"min":25.40,"min_time":…,"max":27.48,"max_time":…},"humidity_rh":{…},"pressure_msl_hpa":{…}}`. |
| `GET /api/stations/<device_id>/charts/<period>` | [v1.3.0] One of the two periods of FR-5.5, `30d` or `1y`: `{"server_time":…,"period":{…}}`, the period in the format above; each record continues with the extremes: `[time,t,rh,p_msl,t_min,t_max,rh_min,rh_max,p_min,p_max]`. [v1.6.0] With `extremes` per sensor as above, from the bucket extremes. Another period answers 404. |
| `GET /api/stations/<device_id>/history?hours=N&points=P` | One period, same format (N 1 to 8760, P 10 to 1440), [v1.6.0] with `extremes` of the last N hours. |
| `GET /api/events` | Server-Sent Events: `reading`, `status`, `info`, `metar`, `health`, each with the device identifier and the payload; [v1.2.0] `history` with the device identifier only, when replayed readings were stored (FR-3.12); a comment line every 25 s keeps the connection open. |
| `GET /stations/<device_id>/history.csv` | CSV of FR-4.7. |
| `GET /healthz` | `ok` or the reason (NFR-2.4), no session needed. |

### 6.3 nginx (example)
```nginx
server {
    listen 443 ssl http2;
    server_name weather.elbastos.com.br;
    # ssl_certificate … (existing)

    location / {
        proxy_pass http://127.0.0.1:8081;
        proxy_set_header Host $host;
        proxy_set_header X-Forwarded-For $remote_addr;
        proxy_set_header X-Forwarded-Proto https;
    }
    location = /api/events {
        proxy_pass http://127.0.0.1:8081;
        proxy_set_header Host $host;
        proxy_set_header X-Forwarded-For $remote_addr;
        proxy_buffering off;
        proxy_read_timeout 1h;
    }
}
```

### 6.4 Command-Line Tool
`weather-frontend [--config FILE] <command>` (installed with the package; `python -m weather_frontend` in a checkout), run as the service user on the server: `serve` (used by systemd), `user add|passwd|del|list`, `import <csv>`, `backup`, [v1.2.0] `alert test` (FR-6.6). It reads the same configuration file.

### 6.5 Broker Account (Mosquitto)
[CHANGED v1.0.7] Since v1.0.7 the broker also has a TLS listener on port 8883, with the Let's Encrypt certificate of `iot.elbastos.com.br`. TLS 1.2 is kept for an older device, and TLS 1.3 is offered too. The stations connect there with `mqtts://iot.elbastos.com.br:8883` since station v2.9.0, which checks the certificate (station FR-6.8). Plain port 1883 stays for the older services. The backend keeps using the plain local listener (`127.0.0.1:1883`): that traffic never leaves the server, so TLS would protect nothing there. The frontend code and its configuration are unchanged. There is still no access list.

[CHANGED v1.0.1] The broker is Mosquitto on port 1883, shared with other services, with user name and password authentication (`allow_anonymous false`, `password_file /etc/mosquitto/pwfile`) and without TLS or an access list, on purpose: older clients of other services do not support TLS. Without `per_listener_settings true` these settings apply to every listener, so the local listener the backend uses also asks for the password. The frontend gets an account of its own:

```
# add the account (password prompted); never -c, which recreates the file without the other accounts
mosquitto_passwd /etc/mosquitto/pwfile weather-frontend
systemctl reload mosquitto      # rereads the password file without dropping connections
```

The broker credentials go into `/etc/weather-frontend/config.toml` (`[mqtt] host`, `port`, `username`, `password`; NFR-3.3). The backend connects to `127.0.0.1`; when the listener is declared as `listener 1883 localhost` and the name resolves to `::1` only, `host = "::1"` is set instead (check with `ss -ltnp | grep 1883`).

**Optional access list** (planned for a later version, section 7). With an `acl_file`, everything not granted is denied to every account, and the rules add up (a `pattern` line also grants the frontend). On a shared broker each existing account therefore needs its own lines, e.g. `user <account>` followed by `topic readwrite #` (and `topic read $SYS/#` where `$SYS` is used), anonymous clients the same lines before the first `user` line, and every account created later as well; the backend account then gets only:

```
user weather-frontend
topic read weather-station/#
```

Before v1.0.1 this section made the access list part of the installation (`mosquitto_passwd /etc/mosquitto/passwd weather-frontend` and the read-only lines above, with `topic write weather-station/<device_id>/#` or `pattern write weather-station/%c/#` for the stations when the broker had no `acl_file` yet).

### 6.6 Local Test
The frontend can be run on a development machine without nginx, at `http://localhost:8081`, with a configuration file of its own:

*   `public_origin = "http://localhost:8081"` (FR-2.7); browsers accept the `Secure` session cookie on `localhost`.
*   The broker of the server reached through an SSH tunnel, `ssh -L 1883:127.0.0.1:1883 <server>`, with the account of section 6.5, so the test receives the real messages of the stations without affecting them (the frontend never publishes, FR-1.3). A second backend connected this way MUST use another client ID (`mqtt.client_id` in the configuration, default `weather-frontend`), or the broker would close the session of the service on the server (FR-3.2).
*   A database file of its own.

A local test covers the pages, the authentication, the live updates, the charts, the CSV download and import, and the `pytest` tests. The release is approved only after a test on the server behind nginx at `https://weather.elbastos.com.br`, which also covers what a local test cannot: the SSE stream through the proxy (`proxy_buffering off`), the client address from `X-Forwarded-For` for the rate limit (FR-2.6), TLS with HSTS, and the systemd service with its hardening (NFR-3.4).

## 7. Open Issues / Future Extensions

*   **Broker access list ~~and TLS~~:** a read-only access list for the backend account, so the broker enforces FR-1.3 as well (section 6.5 describes what it requires on the shared broker)~~, and a TLS listener (`mqtts://`, port 8883) for the stations and other clients that support it, next to the plain listener for the older ones~~. [CHANGED v1.0.7] The TLS listener exists since v1.0.7 and is used by the stations since station v2.9.0 (section 6.5); the access list stays open.
*   ~~**Per-sensor data topic in the station:** all sensors of a station publish to the same retained topic `weather-station/<device_id>/data`, so the broker keeps only the latest reading of the last sensor that published. The frontend does not depend on it (it is always subscribed and stores every reading), but a new subscriber would only see one sensor at once. A station requirement such as `weather-station/<device_id>/data/<index>` would fix this when a second sensor exists.~~ [CHANGED v1.1.0] Done: station v3.0.0 publishes per position to `.../data/<index>` (station FR-14.1), read since v1.1.0 (FR-3.10).
*   ~~**Heap and diagnostics over MQTT:** the station page shows the heap (station FR-8.9), which the MQTT messages do not carry; a periodic `.../health` message would let the frontend show it.~~ [CHANGED v1.1.0] Done: the `health` message of station FR-14.3, shown since v1.1.0 (FR-4.9).
*   **Station management** (no longer read-only): calibration, name, altitude, METAR airport, display, over MQTT commands to the station. Needs a station requirement for a command topic and roles in the frontend.
*   **Roles and per-user station lists:** e.g. a user who sees only some stations.
*   ~~**Longer chart periods:** 30 days and 1 year, which the stored history allows.~~ [CHANGED v1.3.0] Done (FR-5.5 to FR-5.9).
*   **Comparing sensors:** one chart with a line per sensor or per station (indoor vs. outdoor).
*   **Alerts by e-mail:** ~~e-mail or push when a station goes offline or a value crosses a limit.~~ [CHANGED v1.2.0] Push is done (FR-6.1 to FR-6.7); e-mail over SMTP stays open.
*   **History of the health figures:** the frontend keeps only the latest `health` message of each station (FR-3.11). Stored over time, heap, Wi-Fi signal and Wi-Fi drops could be shown as charts, which would help to find network faults. Needs a table of its own and a limit on its age.
*   **External monitor:** a service outside the server that reads `/healthz` (NFR-2.4) every few minutes and reports when it is not `ok` or not reachable, which the alerts cannot do (section 3.6). Needs no change of the frontend, only a chosen service and its setup in `frontend/README.md`.
