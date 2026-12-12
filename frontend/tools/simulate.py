#!/usr/bin/env python3
"""Station simulator: a test tool for the web frontend, not part of the product.

Plays up to 3 weather stations with up to 3 sensors each over MQTT, speaking
the MQTT interface version 3 of the station (station FR-14.x): info, status
with a last will, data per sensor position, health. The values come from a
small physical model, so they hang together as real weather does:

* temperature: a daily cycle plus a slow drift over days, plus noise;
* humidity: from a slowly drifting dew point (Magnus, as station FR-11.3), so
  it falls in the afternoon, rises at night and never exceeds 100 %;
* pressure: sea-level pressure with synoptic waves of a few days and the 12 h
  atmospheric tide; the station pressure follows from the altitude, and the
  tendency and Zambretti forecast are computed as in main/forecast.cpp.

The stations use device identifiers with the locally administered MAC bit
(ws-02...), which no ESP32 has, and the topic prefix weather-station-sim by
default, so the frontend on the server (prefix weather-station) never sees
them. It is not imported by the frontend service, which never publishes
(frontend FR-1.3). Usage: see frontend/README.md, "Testing with simulated
stations", or run with --help.
"""

from __future__ import annotations

import argparse
import asyncio
import collections
import getpass
import json
import math
import os
import random
import ssl
import sys
import time

DAY = 86400.0
HEALTH_PERIOD_S = 600
# Backfill: one reading per period for the last hour (the 1 h chart), one per
# 15 minutes before (the 24 h chart averages 15 min, the 7 d chart 2 h), so
# 7 days of 3 x 3 sensors are about 6,600 messages instead of 90,000.
BACKFILL_FINE_S = 3600
BACKFILL_COARSE_S = 900
TREND_SPAN_S = 3 * 3600

# main/config.h: pressure tendency classes (station FR-13.1) and forecast limits.
TREND_STEADY_HPA, TREND_SLOW_HPA, TREND_QUICK_HPA, TREND_VERY_RAPID_HPA = 0.5, 1.6, 3.6, 6.0
FORECAST_MIN_HPA, FORECAST_MAX_HPA = 947.0, 1050.0

# main/forecast.cpp: the Zambretti forecaster (station FR-13.2).
ZAMBRETTI = [
    "Settled fine", "Fine weather", "Becoming fine", "Fine, becoming less settled", "Fine, possible showers",
    "Fairly fine, improving", "Fairly fine, possible showers early", "Fairly fine, showery later",
    "Showery early, improving", "Changeable, mending", "Fairly fine, showers likely",
    "Rather unsettled, clearing later", "Unsettled, probably improving", "Showery, bright intervals",
    "Showery, becoming less settled", "Changeable, some rain", "Unsettled, short fine intervals",
    "Unsettled, rain later", "Unsettled, some rain", "Mostly very unsettled", "Occasional rain, worsening",
    "Rain at times, very unsettled", "Rain at frequent intervals", "Rain, very unsettled", "Stormy, may improve",
    "Stormy, much rain",
]
FALLING_CODES, STEADY_CODES, RISING_CODES = "ABDHORUXZ", "ABEKNPSWXZ", "ABCFGIJLMQTYZ"

# Station and sensor profiles. A station has an altitude; a sensor position a
# climate: mean temperature, daily amplitude, and offsets to the station's
# weather (index 1 as a sensor in the shade, index 2 as one indoors).
STATIONS = [("Sim 1", 85), ("Sim 2", 420), ("Sim 3", 900)]
SENSORS = [
    {"t_mean": 20.0, "t_amp": 5.0, "drift": 1.0, "td_offset": 0.0},
    {"t_mean": 18.0, "t_amp": 5.5, "drift": 1.0, "td_offset": -0.5},
    {"t_mean": 23.0, "t_amp": 1.2, "drift": 0.3, "td_offset": -2.0},
]
CHANNELS = [
    {"id": "temperature", "unit": "°C", "resolution": 0.01, "offset": 0.0},
    {"id": "humidity", "unit": "%RH", "resolution": 0.01, "offset": 0.0},
    {"id": "pressure", "unit": "hPa", "resolution": 0.1, "offset": 0.0},
]


def magnus_dew_point(t: float, rh: float) -> float:
    """Station FR-11.3 (main/quality.cpp)."""
    b, c = 17.62, 243.12
    g = math.log(rh / 100.0) + b * t / (c + t)
    return c * g / (b - g)


def magnus_rh(t: float, td: float) -> float:
    b, c = 17.62, 243.12
    return 100.0 * math.exp(b * td / (c + td) - b * t / (c + t))


def msl_factor(altitude_m: float) -> float:
    """Station FR-11.2: ICAO standard atmosphere."""
    return math.pow(1.0 - 2.25577e-5 * altitude_m, -5.25588)


def tendency(change: float) -> tuple[str, int]:
    """main/forecast.cpp classify(): the class name and the direction."""
    a = abs(change)
    if a < TREND_STEADY_HPA:
        return "steady", 0
    direction = 1 if change > 0 else -1
    level = 0 if a < TREND_SLOW_HPA else 1 if a < TREND_QUICK_HPA else 2 if a <= TREND_VERY_RAPID_HPA else 3
    word = "rising" if direction > 0 else "falling"
    return word + ["_slowly", "", "_quickly", "_very_rapidly"][level], direction


def zambretti(p: float, direction: int) -> str:
    """main/forecast.cpp zambretti(); round() differs from lroundf() only at exact halves."""
    p = min(max(p, FORECAST_MIN_HPA), FORECAST_MAX_HPA)
    if direction < 0:
        codes, first, z = FALLING_CODES, 1, 127.0 - 0.12 * p
    elif direction > 0:
        codes, first, z = RISING_CODES, 20, 185.0 - 0.16 * p
    else:
        codes, first, z = STEADY_CODES, 10, 144.0 - 0.13 * p
    n = min(max(int(math.floor(z + 0.5)), first), first + len(codes) - 1)
    return codes[n - first]


class Ou:
    """Ornstein-Uhlenbeck process: a random drift around 0 with standard deviation sigma."""

    def __init__(self, rng: random.Random, sigma: float, tau_s: float) -> None:
        self.rng, self.sigma, self.tau = rng, sigma, tau_s
        self.x = rng.gauss(0.0, sigma)

    def step(self, dt: float) -> float:
        a = math.exp(-dt / self.tau)
        self.x = self.x * a + self.sigma * math.sqrt(1.0 - a * a) * self.rng.gauss(0.0, 1.0)
        return self.x


class Station:
    def __init__(self, number: int, sensors: int, period: int, seed: str, tls: bool) -> None:
        self.device_id = f"ws-02{number:010x}"
        self.name, self.altitude = STATIONS[number - 1]
        self.sensors = sensors
        self.period = period
        self.tls = tls
        rng = self.rng = random.Random(f"{seed}/{self.device_id}")
        # Weather shared by the sensors of the station.
        self.t_drift = Ou(rng, 2.0, 2 * DAY)
        self.td = Ou(rng, 2.5, 1.5 * DAY)
        self.p_noise = Ou(rng, 0.3, 3600.0)
        self.rssi = Ou(rng, 3.0, 1800.0)
        self.waves = [(8.0, 3.1 * DAY, rng.uniform(0, 2 * math.pi)), (5.0, 4.7 * DAY, rng.uniform(0, 2 * math.pi))]
        self.td_mean = rng.uniform(10.0, 14.0)
        # Each sensor adds a little noise of its own.
        self.noise = [Ou(rng, 0.05, 300.0) for _ in range(sensors)]
        self.msl_history: collections.deque[tuple[float, float]] = collections.deque()
        self.last_t: float | None = None
        self.started = time.time()
        self.heap_min = 110

    def sensor_id(self, index: int) -> str:
        return f"sim-{self.device_id[3:]}-{index}"

    def topic(self, prefix: str, kind: str) -> str:
        return f"{prefix}/{self.device_id}/{kind}"

    def info(self) -> dict:
        return {
            "schema": 3, "device_id": self.device_id, "name": self.name, "firmware": "sim",
            "measure_period_s": self.period, "publish_period_s": self.period, "log_period_s": self.period,
            "health_period_s": HEALTH_PERIOD_S, "altitude_m": self.altitude,
            "sensors": [{"id": self.sensor_id(i), "type": "sim", "index": i, "address": "sim", "channels": CHANNELS}
                        for i in range(self.sensors)],
        }

    def readings(self, t: float) -> list[dict]:
        """The data messages of all sensors at Unix time t (t only moves forward)."""
        dt = self.period if self.last_t is None else max(1.0, t - self.last_t)
        self.last_t = t
        drift, td_station, p_noise, rssi = (self.t_drift.step(dt), self.td.step(dt), self.p_noise.step(dt),
                                            self.rssi.step(dt))
        lt = time.localtime(t)
        hour = lt.tm_hour + lt.tm_min / 60.0 + lt.tm_sec / 3600.0
        daily = math.cos(2 * math.pi * (hour - 15.0) / 24.0)  # maximum at 15:00, minimum at 03:00
        tide = math.cos(2 * math.pi * (hour - 10.0) / 12.0)  # maxima near 10:00 and 22:00
        msl = 1013.0 + sum(a * math.sin(2 * math.pi * t / p + ph) for a, p, ph in self.waves) + tide + p_noise
        station_p = msl / msl_factor(self.altitude)

        # Station FR-13.1: the change over the last 3 hours, once there are 3 hours.
        self.msl_history.append((t, msl))
        while self.msl_history and self.msl_history[0][0] < t - TREND_SPAN_S - self.period:
            self.msl_history.popleft()
        oldest_t, oldest_msl = self.msl_history[0]
        trend = None
        if t - oldest_t >= TREND_SPAN_S - self.period / 2:
            change = msl - oldest_msl
            name, direction = tendency(change)
            code = zambretti(msl, direction)
            trend = {"pressure_trend_hpa": round(change, 2), "pressure_trend": name, "forecast_code": code,
                     "forecast": ZAMBRETTI[ord(code) - ord("A")]}

        messages = []
        for i in range(self.sensors):
            s = SENSORS[i]
            temp = s["t_mean"] + s["t_amp"] * daily + s["drift"] * drift + self.noise[i].step(dt)
            td = min(self.td_mean + td_station + s["td_offset"], temp - 0.5)
            rh = min(max(magnus_rh(temp, td), 1.0), 100.0)
            temp, rh = round(temp, 2), round(rh, 2)
            pressure = round(station_p + 0.05 * i, 1)  # the BME280 resolution of 0.1 hPa (history)
            msg = {"schema": 3, "device_id": self.device_id, "sensor_id": self.sensor_id(i), "index": i,
                   "time": int(t), "temperature_c": temp, "humidity_rh": rh, "pressure_hpa": round(pressure, 2),
                   "pressure_msl_hpa": round(pressure * msl_factor(self.altitude), 2),
                   "dew_point_c": round(magnus_dew_point(temp, rh), 2)}
            if i == 0:  # station FR-14.1: the station fields come with position 0 only
                if trend:
                    msg.update(trend)
                msg["rssi_dbm"] = int(round(-60 + rssi))
            messages.append(msg)
        return messages

    def health(self, t: float) -> dict:
        free = 115 + self.rng.randint(-3, 3)
        self.heap_min = min(self.heap_min, free - self.rng.randint(5, 15))
        return {"schema": 3, "device_id": self.device_id, "time": int(t), "uptime_s": int(t - self.started),
                "reset_reason": "power-on", "heap_free_kb": free, "heap_min_kb": self.heap_min,
                "heap_largest_kb": free - 8, "rssi_dbm": int(round(-60 + self.rssi.x)), "wifi_drops": 0,
                "wifi_drop_reasons": {}, "mqtt_tls": self.tls,
                "rejected_samples": {str(i): 0 for i in range(self.sensors)}}


def dumps(obj: dict) -> str:
    return json.dumps(obj, separators=(",", ":"), ensure_ascii=False)


# -- publishing ---------------------------------------------------------------------


class Printer:
    """--dry-run: prints what would be published, one "topic payload" line each."""

    async def publish(self, topic: str, payload: str, qos: int = 1, retain: bool = False) -> None:
        print(f"{topic} {payload}{'  (retained)' if retain else ''}")


async def publish_many(client, items: list[tuple[str, str]], label: str, rate: float) -> None:
    """Backfill: many QoS 1 messages at `rate` per second.

    Faster than the subscriber can take them, the broker drops what exceeds its
    queue for that client (Mosquitto: 100 messages by default), and the
    frontend misses them: through an SSH tunnel it confirms only some 100 to
    200 messages per second.
    """
    batch = 10
    for start in range(0, len(items), batch):
        began = time.monotonic()
        await asyncio.gather(*(client.publish(t, p, qos=1) for t, p in items[start:start + batch]))
        if not isinstance(client, Printer):
            await asyncio.sleep(max(0.0, batch / rate - (time.monotonic() - began)))
        if not isinstance(client, Printer):
            print(f"{label}: backfill {min(start + batch, len(items))}/{len(items)}", end="\r", file=sys.stderr)
    if items and not isinstance(client, Printer):
        print(file=sys.stderr)


async def play(st: Station, client, args) -> None:
    """Connection start, backfill, then real time until cancelled."""
    p = args.prefix
    await client.publish(st.topic(p, "status"), "online", qos=1, retain=True)
    await client.publish(st.topic(p, "info"), dumps(st.info()), qos=1, retain=True)
    now = time.time()
    await client.publish(st.topic(p, "health"), dumps(st.health(now)), qos=1, retain=True)

    # Readings at whole multiples of the period, the backfill first (not retained).
    t = (now // st.period) * st.period
    if args.backfill_hours and st.last_t is None:
        items = []
        bt = t - args.backfill_hours * 3600
        while bt < t:
            items += [(st.topic(p, f"data/{m['index']}"), dumps(m)) for m in st.readings(bt)]
            bt += st.period if t - bt <= BACKFILL_FINE_S else max(st.period, BACKFILL_COARSE_S)
        await publish_many(client, items, st.device_id, args.rate / args.stations)
    next_health = now + HEALTH_PERIOD_S
    while True:
        if st.last_t is None or t > st.last_t:
            for m in st.readings(t):
                await client.publish(st.topic(p, f"data/{m['index']}"), dumps(m), qos=1, retain=True)
            if not isinstance(client, Printer):
                print(f"{st.device_id}: {st.sensors} readings at {time.strftime('%H:%M:%S')}",
                      file=sys.stderr)
        if isinstance(client, Printer):
            return  # --dry-run: one round in real time is enough
        if time.time() >= next_health:
            await client.publish(st.topic(p, "health"), dumps(st.health(time.time())), qos=1, retain=True)
            next_health += HEALTH_PERIOD_S
        t += st.period
        await asyncio.sleep(max(0.0, t - time.time()))


async def run_station(st: Station, args, password: str | None) -> None:
    import aiomqtt  # only needed with a broker

    will = aiomqtt.Will(st.topic(args.prefix, "status"), "offline", qos=1, retain=True)
    tls = ssl.create_default_context() if args.tls else None
    while True:
        try:
            async with aiomqtt.Client(hostname=args.host, port=args.port, username=args.username,
                                      password=password, identifier=st.device_id, will=will,
                                      tls_context=tls, keepalive=60, max_inflight_messages=20) as client:
                print(f"{st.device_id} ({st.name}, {st.sensors} sensors): connected to {args.host}:{args.port}",
                      file=sys.stderr)
                try:
                    await play(st, client, args)
                except asyncio.CancelledError:
                    # A clean disconnect does not send the last will: say it ourselves.
                    await client.publish(st.topic(args.prefix, "status"), "offline", qos=1, retain=True)
                    raise
        except aiomqtt.MqttError as e:
            print(f"{st.device_id}: {e}; retrying in 10 s", file=sys.stderr)
            await asyncio.sleep(10)


async def clear(stations: list[Station], args, password: str | None) -> None:
    """--clear: removes the retained messages of the simulated stations from the broker."""
    import aiomqtt

    tls = ssl.create_default_context() if args.tls else None
    for st in stations:
        async with aiomqtt.Client(hostname=args.host, port=args.port, username=args.username, password=password,
                                  identifier=st.device_id, tls_context=tls) as client:
            kinds = ["info", "status", "health"] + [f"data/{i}" for i in range(3)]
            for kind in kinds:
                await client.publish(st.topic(args.prefix, kind), b"", qos=1, retain=True)
        print(f"{st.device_id}: retained messages cleared", file=sys.stderr)


def main() -> int:
    ap = argparse.ArgumentParser(description="Simulated weather stations for testing the frontend (MQTT v3).")
    ap.add_argument("--stations", type=int, default=3, choices=range(1, 4), help="number of stations (1-3)")
    ap.add_argument("--sensors", type=int, default=2, choices=range(1, 4), help="sensors per station (1-3)")
    ap.add_argument("--period", type=int, default=60, help="seconds between readings (default 60)")
    ap.add_argument("--backfill-hours", type=int, default=0, help="first publish the past N hours (0-168)")
    ap.add_argument("--rate", type=float, default=50.0,
                    help="backfill messages per second, all stations together (default 50)")
    ap.add_argument("--prefix", default="weather-station-sim", help="topic prefix (default weather-station-sim)")
    ap.add_argument("--host", default="127.0.0.1")
    ap.add_argument("--port", type=int, help="default 1883, or 8883 with --tls")
    ap.add_argument("--tls", action="store_true", help="mqtts: TLS with the broker certificate checked")
    ap.add_argument("--username", help="broker account; the password comes from WS_SIM_PASSWORD or a prompt")
    ap.add_argument("--seed", default="1", help="same seed, same weather")
    ap.add_argument("--clear", action="store_true", help="remove the retained messages of the stations and exit")
    ap.add_argument("--dry-run", action="store_true", help="print the messages instead of publishing them")
    ap.add_argument("--yes", action="store_true", help="do not ask before using the production prefix")
    args = ap.parse_args()
    if not 0 <= args.backfill_hours <= 168:
        ap.error("--backfill-hours must be 0 to 168")
    if args.period < 1:
        ap.error("--period must be at least 1")
    if args.rate <= 0:
        ap.error("--rate must be above 0")
    args.port = args.port or (8883 if args.tls else 1883)
    stations = [Station(n, args.sensors, args.period, args.seed, args.tls) for n in range(1, args.stations + 1)]

    if args.dry_run:
        async def dry() -> None:
            for st in stations:
                await play(st, Printer(), args)
        asyncio.run(dry())
        return 0

    if args.prefix == "weather-station" and not args.yes:
        print("The prefix weather-station is the one of the real stations: the frontend on the server will store\n"
              "these stations, and it cannot delete a station. Continue? [y/N] ", end="", file=sys.stderr)
        if input().strip().lower() not in ("y", "yes"):
            return 1
    password = None
    if args.username:
        password = os.environ.get("WS_SIM_PASSWORD") or getpass.getpass(f"Password of {args.username}: ")

    async def run() -> None:
        if args.clear:
            await clear(stations, args, password)
            return
        await asyncio.gather(*(run_station(st, args, password) for st in stations))

    try:
        asyncio.run(run())
    except KeyboardInterrupt:
        print("stopped; connected stations were set offline", file=sys.stderr)
    return 0


if __name__ == "__main__":
    sys.exit(main())
