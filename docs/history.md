# Measurement history

[← README](../README.md)

Every 60 s (configurable) the latest reading is stored in the internal flash. There is room for about 325,000 readings, roughly 7.4 months at 60 s; then the oldest are overwritten. The history survives restarts and power loss.

## Downloading the CSV

Use the link in the footer of the web page, or curl:

```bash
curl --compressed -o history.csv http://<ip>/history.csv   # choose the name
curl -OJ --compressed http://<ip>/history.csv              # keeps the name history-<device_id>.csv
```

`--compressed` only makes the transfer faster (about 5 times less data); the saved file is the same. While the full CSV is downloading, the web page pauses, since the station answers one request at a time.

The file looks like this. The pressure is the one measured at the station, not reduced to sea level:

```
device_id,sensor_id,seq,time,temperature_c,humidity_rh,pressure_hpa
ws-a0b76551a842,bme280-3fa91c07,1520,2026-10-16 14:31:00,23.41,56.12,1012.8
ws-a0b76551a842,bme280-3fa91c07,1521,2026-10-16 14:32:00,23.44,56.05,1012.8
```

## Serial console

At the `weather> ` prompt of `idf.py monitor`:

| Command | Effect |
|---|---|
| `log info` | number of stored readings, space used, device and sensor |
| `log dump 100` | prints the last 100 readings as CSV |
| `log dump` | prints everything, which takes a while at 115200 baud |
| `log clear` | erases the history |

To save the output on the PC, press `Ctrl+T` then `Ctrl+L` in the monitor before `log dump`. It goes to a log file in the current directory until you press the shortcut again.

## HTTP addresses

| Address | Content |
|---|---|
| `/` | the web page |
| `/history.csv` | the whole history as CSV |
| `/api/current` | current values, identifiers, calibration, airport check, active alarms, Wi-Fi signal, firmware version and memory |
| `/api/info` | device, firmware, intervals and sensors, as the MQTT `info` message |
| `/api/charts` | the three chart periods of the page in one answer |
| `/api/history?hours=24&points=96` | the last N hours averaged into P points |

The `/api/` answers are JSON. `/api/history` defaults to 24 hours; without `points` it uses the number of the page's charts for 1, 24 and 168 hours, and 150 otherwise.

Each point of a chart is an average:

| Period | One point | Points |
|---|---|---|
| 1 hour | 1 minute | 60 |
| 24 hours | 15 minutes | 96 |
| 7 days | 2 hours | 84 |

The CSV keeps every stored reading.
