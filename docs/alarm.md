# Local alarm

[← README](../README.md)

The station warns on its own display when the temperature, the humidity or the sea-level pressure leaves the limits you set. It works without Wi-Fi, broker or server.

It is independent of the push alerts of the [web frontend](../frontend/README.md), which have limits of their own.

## Setting the limits

Open the [setup page](../README.md#setup-from-a-phone) and fill in "Alarm on the station". Every minimum and maximum is optional; an empty field means no alarm.

| Value | Range of the limits | Margin |
|---|---|---|
| Temperature | −40 to 85 °C | 0.5 °C |
| Humidity | 0 to 100 %RH | 2 %RH |
| Sea-level pressure | 800 to 1100 hPa | 0.5 hPa |

An alarm **starts** when the value stays beyond the limit for 60 s, in at least two readings. It **ends** when the value is back inside by the margin. With a maximum of 35 °C, it ends at 34.5 °C.

## During an alarm

- The display switches on and stays on, and the affected value blinks.
- The web page marks the card of the value, with the limit and the duration.
- `/api/current` lists the active alarms in `alarms`.

A short press of **BOOT** acknowledges all active alarms: the value stops blinking and shows `!` after its label until the alarm ends. `display off` on the serial console acknowledges too, and switches the display off.

If the value comes back and leaves the limit again, that is a new alarm. A restart clears the state; a value still beyond its limit raises the alarm again after 60 s.

In setup mode there are no alarms.

## Buzzer

Optional. Use an **active** buzzer module with its own transistor that works at 3.3 V:

| Buzzer module | ESP32 |
|---|---|
| VCC | 3V3 |
| GND | GND |
| Signal (I/O) | GPIO 27 |

Do not supply it with 5 V: some modules then never switch off with a 3.3 V signal. A passive buzzer does not work, since it needs a tone.

1. In `idf.py menuconfig` → "Weather Station", switch on **Buzzer for the local alarm**.
2. For a "low level trigger" module, also switch on **The buzzer sounds at low level**.
3. Build, flash and run `alarm test` on the serial console: it should beep three times.

If it sounds all the time and stops for the beeps, the level of step 2 is wrong.

The buzzer beeps three times when an alarm starts and again every 30 s, for at most 10 minutes or until you press BOOT.

**Testing without a buzzer:** set `BUZZER_PIN` to `GPIO_NUM_2` in [main/config.h](../main/config.h), leave the low level option off, and the blue LED of the board blinks in place of the beeps. Set it back to `GPIO_NUM_27` afterwards.

## Console commands

| Command | Effect |
|---|---|
| `alarm` | shows the limits, the active alarms and the buzzer |
| `alarm test` | sounds three beeps |
