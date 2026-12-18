# Measurements

[← README](../README.md)

## Valid range

A reading outside the range of the BME280 (−40 to 85 °C, 0 to 100 %RH, 300 to 1100 hPa) comes from a disturbance on the I2C bus or a damaged chip. It is rejected: the display keeps the previous reading, and nothing is sent or stored.

After 3 failed readings in a row the sensor is initialized again, and the display shows `SENSOR ERROR` until a valid reading arrives. `sys` counts the rejected readings (`rejected samples N`).

## Sea-level pressure

Weather services report the pressure reduced to sea level (QNH). At 900 m, the measured pressure is about 100 hPa lower.

Set the altitude of the station on the setup page or in menuconfig, in metres and including the floor it stands on. The display, the web page and `pressure_msl_hpa` in MQTT then show the sea-level pressure. The history and the CSV keep the measured one.

An altitude error of 8 m gives an error of about 1 hPa. A topographic map or Google Earth is more accurate than the GPS of a phone.

## Dew point

Computed from the temperature and the humidity (Magnus formula). It is shown on the web page below the humidity and sent by MQTT.

## Calibration

Each value can be corrected by an offset on the serial console:

| Command | Effect |
|---|---|
| `cal` | shows the offsets |
| `cal set temperature -1.25` | subtracts 1.25 °C from every reading |
| `cal set humidity 2` | adds 2 %RH |
| `cal clear pressure` | resets one offset |
| `cal clear` | resets all of them |

The limits are ±5 °C, ±10 %RH and ±10 hPa.

- The offsets apply to every reading before it is shown, sent or stored.
- They survive restarts and firmware updates.
- They belong to the chip: after a sensor replacement they return to 0, with a warning in the log.
- Every change is recorded in the history.

## Check against an airport

Set the ICAO code of an airport less than about 50 km away (for example `SBGR`) on the setup page or in menuconfig. Once an hour the station fetches the airport's weather report (METAR) from aviationweather.gov and compares the two sea-level pressures.

After a day of samples, `sys`, the footer of the web page and the MQTT topic `metar` show the median difference of the last 7 days, and two corrections that would cancel it: a pressure offset or a different altitude. The log warns when the median exceeds ±2 hPa.

The station never applies a correction by itself. Correct the altitude first if you are not sure of it, then use `cal set pressure ...` for what remains.

With an empty code the check is off and no request leaves the station.

## Pressure tendency

The station compares its sea-level pressure with that of 3 hours earlier. The result is an arrow on the display, a line on the web page (for example `↓ -1.8 hPa in 3 h, falling`) and two fields in MQTT.

| Change in 3 hours | Class |
|---|---|
| below 0.5 hPa | steady |
| 0.5 to below 1.6 hPa | rising or falling slowly |
| 1.6 to below 3.6 hPa | rising or falling |
| 3.6 to 6 hPa | rising or falling quickly |
| above 6 hPa | rising or falling very rapidly |

Falling pressure usually means worsening weather, rising pressure improving weather.

## Forecast

From the sea-level pressure and the tendency, the Zambretti forecaster picks one of its short texts, from "Settled fine" (A) to "Stormy, much rain" (Z). It is shown on the web page and sent by MQTT.

Take it as a rough indication for the next hours: the original also uses the wind direction and the season, which the station does not know. It needs the right altitude.

The tendency and the forecast need a synchronized clock and 3 hours of measurements. Until then the arrow is missing, the page says "needs 3 hours of measurements" and MQTT leaves the fields out.
