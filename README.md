# ESP32 Weather Station

An ESP32 weather station that measures **temperature**, **humidity** and **air pressure** with a BME280 sensor and shows them on the OLED display built into the board, on a web page in the local network, and to any MQTT subscriber.

<p align="center">
  <img src="images/station.jpeg" alt="The weather station: ideaspark ESP32 board with the BME280 wired to it, the OLED showing date, time, Wi-Fi signal, temperature, humidity and pressure" width="250" height="480">
  &nbsp;&nbsp;
  <img src="images/frontend.png" alt="The station page of the web frontend in a desktop browser: status, Wi-Fi signal, the current temperature, humidity and sea-level pressure with tendency, each with the icon of its quantity, the forecast with its weather icon, and the last-hour temperature, humidity and pressure charts" width="483" height="480">
</p>
<p align="center"><em>The station with the BME280 wired to the board (left) and its readings in the <a href="frontend/README.md">web frontend</a>, last-hour view (right).</em></p>

## Features

- **Display** with the current values, date and time, Wi-Fi signal and pressure tendency
- **Web page** on the local network with charts of the last hour, 24 hours and 7 days
- **History** of about 7 months in the internal flash, downloadable as CSV
- **MQTT** with optional TLS; readings missed during an outage are sent later
- **Weather forecast** (Zambretti) from the pressure and its 3-hour tendency
- **Calibration** per sensor, and an hourly check of the pressure against a nearby airport
- **Local alarm** on the display, with an optional buzzer, when a value leaves the limits you set
- **Setup from a phone**, without a computer
- **Recovers by itself** from network failures and stuck tasks

Written in C++ with **ESP-IDF v6.1** and **FreeRTOS**.

**Contents:** [Hardware](#hardware) · [Building and flashing](#building-and-flashing) · [Setup from a phone](#setup-from-a-phone) · [Using the station](#using-the-station) · [Configuration](#configuration) · [Documentation](#documentation) · [Roadmap](#roadmap)

## Hardware

| Component | Description |
|---|---|
| Board | ideaspark ESP32 development board with built-in 0.96" SSD1306 OLED (128x64, I2C) |
| Module | ESP-WROOM-32 (ESP32, Wi-Fi + Bluetooth) |
| Sensor | BME280 (temperature, humidity, pressure), I2C |
| Power supply | 3.3 V |

The BME280 shares the I2C bus with the display:

| BME280 | ESP32 |
|---|---|
| VCC | 3V3 |
| GND | GND |
| SDA | GPIO 21 |
| SCL | GPIO 22 |

A buzzer for the [local alarm](docs/alarm.md#buzzer) is optional.

The I2C addresses are `0x76` for the BME280 (SDO to GND; `0x77` if SDO is tied to VCC) and `0x3C` for the display. The full board pinout is in [pinout.png](pinout.png).

No sensor at hand? The firmware can be built with a [simulated one](docs/development.md#testing-without-a-sensor).

## Building and flashing

Prerequisite: [ESP-IDF v6.1](https://docs.espressif.com/projects/esp-idf/) installed.

```bash
# 1. Activate the ESP-IDF environment
source ~/.espressif/tools/activate_idf_v6.1.sh

# 2. Set the target (first time only)
idf.py set-target esp32

# 3. Optional: change intervals and factory defaults, "Weather Station" menu
idf.py menuconfig

# 4. Build
idf.py build

# 5. Flash and open the serial monitor (adjust the port)
idf.py -p /dev/ttyUSB0 flash monitor
```

The serial monitor (115200 baud) prints every reading:

```
I (1234) weather: 2026-10-15 14:32:05  T=23.41 C  H=56.12 %RH  Td=14.16 C  P=930.12 hPa  QNH=1016.78 hPa
```

`Td` is the dew point and `QNH` the pressure reduced to sea level. The time appears once the clock is synchronized over the internet.

> **VS Code with the ESP-IDF extension:** turn off the setting `idf.enableUpdateSrcsToCMakeListsFile`, or the extension changes the `CMakeLists.txt` of the downloaded components and the build fails.

Already have a station running? Read [Updating](docs/updating.md) first.

## Setup from a phone

1. **Hold the BOOT button for 5 seconds.** The station restarts in setup mode. A new station without a Wi-Fi network starts in it by itself.
2. **Join the station's Wi-Fi network**, `ws-setup-` plus 4 hex digits. The display shows a QR code for the phone camera in turn with the network name and password. If the phone warns that there is no internet, stay connected.
3. **Open the setup page.** Most phones open it by themselves; otherwise go to `http://192.168.4.1/`.
4. **Choose your Wi-Fi network**, fill in the other settings and tap **Test and save**. An empty password field keeps the stored password.
5. **Wait for the test.** If the station cannot join your network, the page says why and nothing is stored. Otherwise it shows the address of the station's web page and restarts.

The settings are stored even if the MQTT broker cannot be reached at that moment.

To leave without changes, hold BOOT for 5 seconds again. Setup mode also ends after 15 minutes without a phone connected, except on a station without a Wi-Fi network. Measuring continues meanwhile; MQTT and the web page are off.

On the serial console:

| Command | Effect |
|---|---|
| `setup` | enters setup mode |
| `setup cancel` | leaves it without changes |
| `setup show` | shows the settings, with the passwords masked |
| `setup clear` | erases the stored settings; the menuconfig values apply again |

> The settings, passwords included, are stored in the flash without encryption: anyone who can read the board's flash can read them.

## Using the station

### Display

```
+--------------------------------+
| *   15/10/2026 14:32      ((o  |  <- measurement dot, date and time, Wi-Fi signal
+--------------------------------+
| TEMP              23.4  oC     |
| HUM               56.1  %RH    |
| PRES ^          1012.8  hPa    |  <- arrow: pressure tendency
+--------------------------------+
```

- **Dot:** lights up for 0.5 s at each new measurement.
- **Wi-Fi icon:** 1 to 3 arcs for the signal strength, an X while disconnected.
- **Arrow:** the pressure is rising, falling or steady. It appears after 3 hours of measurements.
- **`WEATHER STATION`** in place of the date: the clock is not synchronized yet.

A short press of **BOOT** switches the display off and on. It also switches itself off after 5 minutes without a press; the station keeps working. The serial console offers `display on`, `display off` and `display status`.

During a [local alarm](docs/alarm.md) the affected value blinks and the display stays on; a short press of **BOOT** acknowledges the alarm.

The red PWR LED is wired to the supply and cannot be switched off. The blue LED blinks when the display or the sensor fails at start-up.

### Web page

The address appears in the serial monitor at every connection:

```
I (5321) web: Web page at http://192.168.1.42/
```

- The values, the Wi-Fi signal and the charts update at every measurement.
- The buttons above the charts choose 1 hour, 24 hours or 7 days.
- Point at a chart, or touch it, to see the values of that moment in all three.
- The footer shows the firmware version and memory, and has the link to download the history.

The page needs no internet. It is read-only and has no password, so anyone on the local network can see it.

**Tip:** reserve the station's IP address in your router, so the address does not change.

### From anywhere

The [web frontend](frontend/README.md) is a separate application for a server on the internet. It shows all stations behind a login, keeps their readings in a database, and can send alerts to a phone.

## Configuration

These options are in `idf.py menuconfig`, menu "Weather Station". Those marked with a phone can also be set on the [setup page](#setup-from-a-phone); once saved there, the stored set replaces all of the marked menuconfig values.

| Option | Range | Default | Phone |
|---|---|---|---|
| Wi-Fi network and password | | none | 📱 |
| MQTT broker, user and password | `mqtt://` or `mqtts://` | none (off) | 📱 |
| Station name | up to 32 characters | none | 📱 |
| Altitude | −500 to 9000 m | 0 m | 📱 |
| METAR airport | ICAO code, e.g. `SBGR` | none (off) | 📱 |
| Alarm limits (setup page only) | minimum and maximum per value | none (off) | 📱 |
| Measurement interval | 1 to 3600 s | 2 s | |
| MQTT publish interval | 1 to 86400 s | 60 s | |
| History log interval | 1 to 86400 s | 60 s | |
| Display switch-off after inactivity | 0 (never) to 1440 min | 5 min | |
| Buzzer for the alarm, and its active level | on or off | off | |
| Simulated sensor (tests only) | on or off | off | |

**Set the altitude:** without it, the sea-level pressure and the forecast are wrong.

Everything else, such as pins, I2C addresses, time zone (default UTC−3) and NTP server, is in [main/config.h](main/config.h).

## Documentation

| Document | Content |
|---|---|
| [MQTT](docs/mqtt.md) | topics, message fields, encryption, missed readings |
| [Measurements](docs/measurements.md) | sea-level pressure, calibration, airport check, tendency and forecast |
| [Local alarm](docs/alarm.md) | limits, display, buzzer wiring and test |
| [History](docs/history.md) | CSV download, console commands, HTTP addresses |
| [Troubleshooting](docs/troubleshooting.md) | Wi-Fi, web page and MQTT problems, diagnostic commands |
| [Development](docs/development.md) | architecture, source files, simulated sensor |
| [Updating](docs/updating.md) | what to do before installing a new version |
| [Web frontend](frontend/README.md) | installation on a server |
| Specifications | [station](esp32-weather-station.md) and [web frontend](weather-frontend.md) |

## Roadmap

- Hardware RTC module, so the time survives a power loss without Wi-Fi
- A second sensor (the history format and the identifiers already allow it)
