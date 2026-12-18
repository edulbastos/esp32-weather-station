# Troubleshooting

[← README](../README.md)

Start with `sys` on the serial console (`idf.py -p /dev/ttyUSB0 monitor`). It shows the state of the Wi-Fi link, MQTT, sensor, memory and tasks.

| Symptom | What to check |
|---|---|
| The web page is slow or stalls | [Wi-Fi signal](#wi-fi-signal) |
| The web page does not open any more | the address may have changed: see `sys`, and reserve the IP address in the router |
| One device cannot open the page, others can | [One device cannot reach the station](#one-device-cannot-reach-the-station) |
| The page stops during a CSV download | normal: the station answers one request at a time. Close the page during the download; `error in send : 104` in the log comes from this |
| No data at the broker | the `MQTT connection error:` line in the log gives the cause, see [MQTT](mqtt.md#encryption) |
| Wi-Fi is connected but nothing gets through | the station [recovers by itself](#automatic-recovery) in a few minutes |
| `SENSOR ERROR` on the display | the wiring of the BME280, see [Valid range](measurements.md#valid-range) |
| A value on the display blinks | a [local alarm](alarm.md): press BOOT to acknowledge it |
| The blue LED blinks | the display or the sensor did not start: check the wiring and the log |
| Old or missing values after an update | [Updating](updating.md) |

## Wi-Fi signal

The web page needs about −60 dBm or better. Between −65 and −75 dBm the link loses packets, and the page can take seconds.

- **Measure:** `sys`, the web page (top right) and the `health:` log line every 10 minutes show the signal.
- **Improve:** move the station or the access point closer. Keep the end of the ESP32 module, where the antenna is, free of cables and metal.
- **Confirm:** `ping` the station from a computer. More than a few percent of loss is too much. Many lines such as `Slow answer: /api/charts, 16384 bytes in 3.2 s` in the log mean the same.

Every connection and disconnection is logged with the access point, the signal and the reason:

```
Associated with "IoT" (ca:06:c3:51:a8:42), channel 6 HT20, WPA2, -57 dBm
Wi-Fi disconnected from "IoT" (ca:06:c3:51:a8:42, -61 dBm): reason 2, access point did not answer authentication
```

`sys` and the `health:` line count the lost connections per reason, for example `3 (reason 6: 2, reason 200: 1), last 420 s ago`.

## One device cannot reach the station

On the serial console:

1. Run `arp clear`.
2. Try to open the page from the device with the problem.
3. Run `arp` and look for the address of that device.

| Result | Meaning |
|---|---|
| The address is listed | its packets reach the station; the answers are lost on the way back |
| The address is missing | its packets never arrive |

`ping <ip>` from the station tests the other direction, and `ping <ip> 20 1400` sends 20 large packets:

```
weather> arp
IP address       MAC address        interface
192.168.0.1      02:10:18:51:79:8c  st
192.168.0.106    8c:17:59:3f:7e:9c  st
weather> ping 192.168.0.106 3
PING 192.168.0.106, 56 bytes, 3 times
64 bytes from 192.168.0.106: seq=1 ttl=128 time=12 ms
seq=2: no reply
64 bytes from 192.168.0.106: seq=3 ttl=128 time=9 ms
3 sent, 2 received, 33 % lost
```

**On a mesh network**, traffic between devices on different nodes can get lost. Compare the node of the computer with that of the station (`access point` in `sys`) and try both on the same node. A restart of the station only seems to fix it, when the station happens to join the other node.

## Automatic recovery

**Network.** Every minute the station looks for MQTT or web traffic, and pings the router when there is none. After about 3 minutes without any sign of traffic it reconnects Wi-Fi, and after two reconnections without success it restarts. This needs a router that answers `ping`: `sys` then shows `Network watchdog: armed`.

**Tasks.** A task that stops is noticed within its cycle plus 2 minutes, and the station restarts.

The history is kept in both cases. After a restart, the first log lines and `sys` show the reason:

```
health: Started by: software restart
health: Restarted by the task watchdog: taskLog was silent for 185 s (blocked)
```

## Diagnostic commands

| Command | Shows |
|---|---|
| `sys` | uptime, last start reason, memory, Wi-Fi, MQTT, missed readings, sensor, settings in use, tasks |
| `ping <ip> [count [size]]` | whether the station reaches a device |
| `arp`, `arp clear` | the devices the station knows on the network |
| `setup show` | the settings, with the passwords masked |
| `log info` | the state of the history |
| `cal` | the calibration |
| `alarm` | the alarm limits, the active alarms and the buzzer |
| `help` | all commands |
