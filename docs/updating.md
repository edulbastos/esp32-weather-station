# Updating

[← README](../README.md)

Settings, calibration and history are kept when you flash a new version, except where noted below. Find the version you have now (`sys` or the footer of the web page) and follow every section that applies, from the top.

## From v1.5.0 or earlier

v1.6.0 introduced its own partition table. In an existing local `sdkconfig`, choose it in `idf.py menuconfig` → "Partition Table" → "Custom partition table CSV" (file `partitions.csv`). `idf.py flash` writes the new table, and the Wi-Fi settings are kept.

## From v1.x

**Download the history first** (`/history.csv` or `log dump`). v2.0.0 uses a new format: the old readings are ignored and then overwritten. Going back to v1.x afterwards needs `log clear`.

Up to v1.9.1 the readings went to the MQTT topic `weather-station/data`, which is no longer used. An old reading retained there can be deleted by hand:

```bash
mosquitto_pub -h 192.168.1.10 -t weather-station/data -r -n
```

## From v2.x

v3.0.0 changed the MQTT interface. **Update the subscribers first**, then the stations:

- the readings moved from `weather-station/<device_id>/data` to `.../data/<index>`;
- every JSON message starts with `"schema":3`.

The web frontend reads both versions since frontend v1.1.0. The station removes its retained reading from the old topic.

## From v3.1.0 or earlier

Since v3.2.0 the station sends missed readings later, marked with `"replayed":true`. **Update the web frontend to frontend v1.2.0 or later first**, and make other subscribers [handle these messages](mqtt.md#missed-readings).
