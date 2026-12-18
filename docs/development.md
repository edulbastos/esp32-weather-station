# Development

[← README](../README.md)

The requirements are in the [functional specification](../esp32-weather-station.md), the release workflow in [CLAUDE.md](../CLAUDE.md).

The BME280 and SSD1306 drivers are written directly on the ESP-IDF I2C driver. The only external components are `espressif/mqtt` and `espressif/qrcode`, which the build downloads from the ESP Component Registry.

## Tasks

| FreeRTOS task | Work | Runs |
|---|---|---|
| `taskMeasure` | reads the sensor and applies the calibration | every 2 s (configurable) |
| `taskDisplay` | draws the display | every 1 s and at each measurement |
| `taskPublish` | sends the latest reading by MQTT | every 60 s (configurable), with a broker set |
| `taskLog` | stores the latest reading in the history | every 60 s (configurable) |
| `taskHealth` | checks the network and logs the health line | every minute; log line every 10 minutes |
| `taskReplay` | sends the readings the broker missed | after an outage, with a broker set |
| `taskMetar` | compares the pressure with an airport | every hour, with an airport set |

- **Background:** Wi-Fi, NTP, the MQTT client, the web server and the serial console run in tasks of their own.
- **Locks:** `i2cMutex` protects the I2C bus, `dataMutex` the shared readings.
- **Watchdog:** all tasks in the table except `taskMetar` report at every cycle; one that stays silent restarts the station.
- **Device errors:** after 3 failures in a row, the sensor or the display is initialized again. If one of them fails at start-up, the station stops and blinks the blue LED.
- **Setup mode:** the network tasks do not run. The station opens its own access point with a DNS server and the setup page.

## Source files

```
main/
├── main.cpp           # app_main, initialization and FreeRTOS tasks
├── config.h           # central configuration
│
├── bme280.*           # BME280 driver
├── sim_sensor.*       # simulated sensor
├── quality.*          # calibration, sea-level pressure, dew point, `cal` command
├── forecast.*         # pressure tendency and Zambretti forecast
├── metar.*            # check against an airport
│
├── alarms.*           # local alarm, buzzer, `alarm` command
├── alarm_engine.h     # when an alarm starts and ends
│
├── ssd1306.*          # SSD1306 driver with a local frame buffer
├── font5x7.h          # 5x7 font
│
├── history.*          # history in flash, `log` command
├── charts.*           # chart data kept in RAM
├── gzip_stream.*      # compressor for the CSV download
├── gzip_file.py       # compresses the web page at build time
│
├── net_time.*         # Wi-Fi and time of day
├── telemetry.*        # MQTT client and messages
├── replay.*           # sends missed readings
├── gap_tracker.h      # which readings the broker missed
├── web_server.*       # web page, JSON and CSV
├── web_page.html      # the web page, embedded in the firmware
│
├── identity.*         # device and sensor identifiers
├── settings.*         # stored settings, or the menuconfig values
├── provisioning.*     # setup mode, `setup` command
├── setup_page.html    # the setup page, embedded in the firmware
├── health.*           # watchdogs, `sys`, `ping` and `arp` commands
│
├── Kconfig.projbuild  # menuconfig menu
└── idf_component.yml  # external components
partitions.csv         # flash layout: firmware (2 MB), history (5 MB)
frontend/              # web frontend, a separate application
```

## Testing without a sensor

A board without a BME280 can be tried end to end. In `idf.py menuconfig` → "Weather Station", switch on **Simulated sensor (tests without a BME280)**, then build and flash.

The simulated values follow a small weather model: a daily temperature cycle, a humidity that falls in the afternoon, and pressure fronts of a few days, so the tendency and the forecast change too. Its parameters are in [main/config.h](../main/config.h) (`SIM_*`).

It cannot be mistaken for real data:

- the sensor identifier starts with `sim-`;
- the display shows `SIM` in the header, and the web page `(simulated sensor)`;
- the airport check is off.

The option is never automatic: without it, a missing BME280 stops the station with `BME280 not found`. **Switch it off and rebuild** before the board goes into service.

To test the web frontend without any board, use the [station simulator](../frontend/README.md).
