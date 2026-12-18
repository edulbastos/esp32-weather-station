# MQTT

[← README](../README.md)

With a broker set on the setup page or in menuconfig, for example `mqtt://192.168.1.10:1883`, the station publishes its latest reading every 60 s (configurable). Without a broker or Wi-Fi nothing is sent, and a broker failure never stops the station.

To watch everything the stations send:

```bash
mosquitto_sub -h 192.168.1.10 -t 'weather-station/#' -v
```

## Topics

All topics start with `weather-station/<device_id>/`. All messages use QoS 1, and all are retained except replayed readings.

| Topic | Content | Sent |
|---|---|---|
| `data/<index>` | readings of the sensor at that position (`0` for the BME280) | every publish interval |
| `info` | name, firmware, intervals, altitude and sensors | on connection and after a sensor replacement |
| `status` | `online` or `offline` (plain text) | on connection; `offline` comes from the broker about 90 s after the station stops answering |
| `health` | memory, uptime, Wi-Fi figures | on connection and every 10 minutes |
| `metar` | [check against an airport](measurements.md#check-against-an-airport) | when an airport is set |

To find all stations, subscribe to `weather-station/+/info`.

## Identifiers

| Identifier | Example | Meaning |
|---|---|---|
| Device | `ws-a0b76551a842` | `ws-` plus the MAC address of the board. It never changes. Also the MQTT client ID. |
| Sensor | `bme280-3fa91c07` | type plus a checksum of the chip's factory calibration data. A replaced sensor gets a new identifier. |
| Name | `Varanda` | optional free text for people; never use it as a key. |

## Readings

```json
{"schema":3,"device_id":"ws-a0b76551a842","sensor_id":"bme280-3fa91c07","index":0,"time":1792161125,"temperature_c":23.41,"humidity_rh":56.12,"pressure_hpa":930.12,"pressure_msl_hpa":1016.78,"dew_point_c":14.16,"pressure_trend_hpa":-1.82,"pressure_trend":"falling","forecast_code":"O","forecast":"Showery, becoming less settled","rssi_dbm":-67}
```

| Field | Meaning |
|---|---|
| `schema` | version of the MQTT interface, first field of every JSON message; a message without it is version 2 |
| `device_id`, `sensor_id` | see [Identifiers](#identifiers) |
| `index` | sensor position, as in the topic |
| `time` | Unix time of the reading; left out until the clock is synchronized |
| `temperature_c`, `humidity_rh` | temperature and relative humidity |
| `pressure_hpa` | pressure measured at the station |
| `pressure_msl_hpa` | the same, reduced to sea level |
| `dew_point_c` | dew point |
| `pressure_trend_hpa`, `pressure_trend` | change of the sea-level pressure over 3 hours, and its class |
| `forecast_code`, `forecast` | Zambretti forecast |
| `rssi_dbm` | weakest Wi-Fi signal since the previous message |

The tendency, forecast and `rssi_dbm` describe the station, so they come only at position 0. The tendency and forecast are left out until there are [3 hours of measurements](measurements.md#pressure-tendency).

## Health

```json
{"schema":3,"device_id":"ws-a0b76551a842","time":1792161125,"uptime_s":86400,"reset_reason":"power-on","heap_free_kb":119,"heap_min_kb":78,"heap_largest_kb":108,"rssi_dbm":-59,"wifi_drops":0,"wifi_drop_reasons":{},"mqtt_tls":true,"rejected_samples":{"0":0}}
```

- `wifi_drop_reasons` counts the lost connections per Wi-Fi reason code, e.g. `{"8":1,"200":2}`.
- `rejected_samples` counts the [impossible readings](measurements.md#valid-range) per sensor position.
- `watchdog_task` is added after a restart by the task watchdog and names the task that stopped.

## Missed readings

When Wi-Fi or the broker is down, the readings stay in the flash history. Once the connection is back and a current reading has gone through, the station sends the missed ones:

```json
{"schema":3,"device_id":"ws-a0b76551a842","sensor_id":"bme280-3fa91c07","index":0,"time":1792161125,"replayed":true,"temperature_c":23.41,"humidity_rh":56.12,"pressure_hpa":930.10,"pressure_msl_hpa":1016.76,"dew_point_c":14.16}
```

- They go to the same topic, oldest first, marked with `"replayed":true` and not retained.
- At most 5 per second are sent, one per publish interval. An outage of one day takes about 5 minutes.
- Readings older than 30 days, or taken before the clock was synchronized, are not sent. They stay in the [CSV](history.md).
- `sys` shows what is still waiting, for example `Replay: 1 gap(s) waiting, the first from 2026-12-17 14:32:05 to 2026-12-17 16:40:11, 85 reading(s) of it sent`.

> A subscriber that shows current values **must ignore** messages with `"replayed":true`, or it shows old readings as current.

## Encryption

For a broker on the internet use `mqtts://`, for example `mqtts://iot.elbastos.com.br:8883`. The station then:

- connects with TLS 1.2;
- checks the certificate against the public roots of ESP-IDF (Let's Encrypt among them) and against the host name;
- refuses a self-signed certificate or one from a private CA;
- never falls back to an unencrypted connection.

With `mqtt://`, the user name and password travel in clear, and the log warns about it at start.

When a connection fails, the log and the broker test of the setup page give the cause:

```
MQTT connection error: certificate not accepted: The certificate Common Name (CN) does not match with the expected CN (flags 0x4)
```
