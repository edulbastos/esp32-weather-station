"""Alerts as push notifications over ntfy (section 3.6).

`AlertEngine` decides what to report. It has no network and takes the time as a
parameter, so tests drive it directly. What it reports goes to the table
`alert_messages`, from which `deliver()` sends it; `run()` is the loop of the
service.
"""

from __future__ import annotations

import asyncio
import datetime as dt
import logging
import sqlite3
import time
import urllib.error
import urllib.request

from . import __version__, db
from .config import AlertsConfig, Config, LimitConfig
from .events import Broadcaster

log = logging.getLogger(__name__)

# Text of the values a limit can name: name, unit.
VALUE_TEXT = {
    "temperature_c": ("temperature", "°C"),
    "humidity_rh": ("humidity", "%RH"),
    "pressure_msl_hpa": ("pressure", "hPa"),
    "dew_point_c": ("dew point", "°C"),
}


class DeliveryError(Exception):
    """A notification the server did not take. The text never holds the topic URL or the token (FR-6.5)."""


# -- sending --------------------------------------------------------------------


class _NoRedirect(urllib.request.HTTPRedirectHandler):
    """A redirected POST would arrive as a GET, which publishes nothing but answers 200."""

    def redirect_request(self, *args, **kwargs):
        return None


def send(cfg: AlertsConfig, text: str, click: str) -> None:
    """FR-6.1: one HTTPS POST to the ntfy topic; `click` opens when the notification is tapped."""
    # Header values are ASCII; the station name goes into the body, which is UTF-8.
    headers = {"Title": "Weather Station", "Click": click, "Content-Type": "text/plain; charset=utf-8",
               "User-Agent": f"weather-frontend/{__version__}"}
    if cfg.token:
        headers["Authorization"] = f"Bearer {cfg.token}"
    request = urllib.request.Request(cfg.url, data=text.encode("utf-8"), headers=headers, method="POST")
    try:
        with urllib.request.build_opener(_NoRedirect).open(request, timeout=cfg.timeout_s) as answer:
            answer.read(4096)
    except urllib.error.HTTPError as e:
        raise DeliveryError(f"the server answered {e.code}") from None
    except urllib.error.URLError as e:
        raise DeliveryError(f"not reached: {e.reason}") from None
    except Exception as e:  # e.g. a timeout while reading, or an answer that is not HTTP
        raise DeliveryError(f"not reached: {type(e).__name__}") from None


# -- texts ----------------------------------------------------------------------


def _clock(t: int, now: int) -> str:
    """Server time zone; with the date when it is not today."""
    when, today = dt.datetime.fromtimestamp(t), dt.datetime.fromtimestamp(now)
    return when.strftime("%H:%M" if when.date() == today.date() else "%Y-%m-%d %H:%M")


def _span(seconds: int) -> str:
    minutes = max(0, int(seconds)) // 60
    if minutes < 60:
        return f"{minutes} min"
    hours, minutes = divmod(minutes, 60)
    if hours < 24:
        return f"{hours} h {minutes} min"
    return f"{hours // 24} d {hours % 24} h"


def _station_name(st: dict) -> str:
    return st["name"] or st["device_id"]


def _last_values(st: dict) -> str:
    """The latest values of the first sensor that has any."""
    for g in st["sensors"]:
        if g["latest"]:
            parts = [f"{g['latest'][key]:.2f} {unit}"
                     for key, unit in (("temperature_c", "°C"), ("humidity_rh", "%RH"), ("pressure_msl_hpa", "hPa"))
                     if isinstance(g["latest"].get(key), (int, float))]
            if parts:
                return f" (last reading {', '.join(parts)})"
    return ""


def station_state(st: dict, now: int) -> str:
    """FR-4.4, as `stationState()` of static/common.js: online, no data or offline."""
    if st["status"] == "offline":
        return "offline"
    if st["last_reading"] is not None and now - st["last_reading"] <= _reading_gap(st):
        return "online"
    return "no data" if st["status"] == "online" else "offline"


def _reading_gap(st: dict) -> int:
    return 3 * (st["publish_period_s"] or 60) + 10


# -- decisions --------------------------------------------------------------------


class AlertEngine:
    def __init__(self, conn: sqlite3.Connection, cfg: Config, now: int) -> None:
        self.conn = conn
        self.cfg = cfg.alerts
        self.origin = cfg.public_origin
        self.ignore = set(self.cfg.ignore)
        self._connected = False
        self._broker_lost_since = now
        # FR-6.2: when each station was first seen not online, counted anew after
        # a restart of the service and after a reconnection to the broker.
        self._down_since: dict[str, int] = {}
        # FR-6.3: per limit and side, the first and the last reading beyond it and their number.
        self._beyond: dict[str, tuple[int, int, int]] = {}
        self._last_time: dict[tuple[str, int, str], int] = {}
        self._close_removed()
        self._warn_unknown()

    # -- open alerts and messages (FR-6.4) ---------------------------------------

    def _open(self, key: str) -> sqlite3.Row | None:
        return self.conn.execute("SELECT * FROM alerts WHERE key = ?", (key,)).fetchone()

    def _report(self, text: str, path: str, now: int) -> None:
        log.warning("Alert: %s", text)  # FR-6.5
        self.conn.execute("INSERT INTO alert_messages (created, text, click) VALUES (?, ?, ?)",
                          (now, text, self.origin + path))

    def _start(self, key: str, since: int, text: str, path: str, now: int) -> None:
        with _transaction(self.conn):
            self.conn.execute("INSERT INTO alerts (key, since, reported) VALUES (?, ?, ?)", (key, since, now))
            self._report(text, path, now)

    def _end(self, key: str, text: str, path: str, now: int) -> None:
        with _transaction(self.conn):
            self.conn.execute("DELETE FROM alerts WHERE key = ?", (key,))
            self._report(text, path, now)

    def _close_removed(self) -> None:
        """Open alerts of limits no longer configured and of ignored stations end without a message."""
        limits = {key for limit in self.cfg.limits for key, _, _ in self._sides(limit)}
        for row in self.conn.execute("SELECT key FROM alerts").fetchall():
            kind, _, rest = row["key"].partition(":")
            if rest.split(":")[0] in self.ignore or (kind == "limit" and row["key"] not in limits):
                self.conn.execute("DELETE FROM alerts WHERE key = ?", (row["key"],))

    def _warn_unknown(self) -> None:
        """FR-6.7: a station that has not been seen yet may still come."""
        known = {r["device_id"] for r in self.conn.execute("SELECT device_id FROM stations")}
        for device_id in sorted((self.ignore | {limit.station for limit in self.cfg.limits}) - known):
            log.warning("[alerts] names the station %s, which has not been seen yet", device_id)

    # -- broker and stations (FR-6.2) ---------------------------------------------

    def tick(self, now: int, connected: bool) -> None:
        """Judges the broker and every station; called every few seconds."""
        if connected != self._connected:
            self._connected = connected
            self._down_since.clear()
            if not connected:
                self._broker_lost_since = now
        after = self.cfg.offline_after_min * 60
        alert = self._open("broker")
        if not connected:
            if alert is None and now - self._broker_lost_since >= after:
                since = self._broker_lost_since
                self._start("broker", since, f"Broker not reachable since {_clock(since, now)}: "
                                             "the stations cannot be judged until it is back", "/", now)
            return
        if alert is not None:
            self._end("broker", f"Broker reachable again after {_span(now - alert['since'])}", "/", now)
        for st in db.list_stations(self.conn):
            self._judge_station(st, now, after)

    def _judge_station(self, st: dict, now: int, after: int) -> None:
        device_id = st["device_id"]
        if device_id in self.ignore or (st["status"] is None and st["last_reading"] is None):
            return  # the second: known only from an imported file (FR-5.4)
        key, path = f"station:{device_id}", f"/station/{device_id}"
        state = station_state(st, now)
        alert = self._open(key)
        if state == "online":
            self._down_since.pop(device_id, None)
            if alert is not None:
                self._end(key, f"{_station_name(st)}: online again after {_span(now - alert['since'])}", path, now)
            return
        down = self._down_since.setdefault(device_id, now)
        if alert is not None or now - down < after:
            return
        since = (st["status_time"] if st["status"] == "offline" else st["last_reading"]) or down
        self._start(key, since, f"{_station_name(st)}: {state} since {_clock(since, now)}{_last_values(st)}", path, now)

    # -- limits (FR-6.3) ------------------------------------------------------------

    @staticmethod
    def _sides(limit: LimitConfig) -> list[tuple[str, str, float]]:
        base = f"limit:{limit.station}:{limit.position}:{limit.value}"
        return [(f"{base}:{side}", side, bound) for side, bound in (("min", limit.min), ("max", limit.max))
                if bound is not None]

    def on_reading(self, device_id: str, sensor_id: str, reading: dict, now: int) -> None:
        """Judges one live reading. Replayed readings never get here (FR-3.12)."""
        if device_id in self.ignore:
            return
        limits = [limit for limit in self.cfg.limits if limit.station == device_id]
        t = reading.get("time")
        if not limits or t is None or now - t > self.cfg.reading_max_age_s:
            return
        row = self.conn.execute(
            "SELECT s.name, s.publish_period_s, n.idx FROM stations s LEFT JOIN sensors n "
            "ON n.device_id = s.device_id AND n.sensor_id = ? WHERE s.device_id = ?", (sensor_id, device_id)).fetchone()
        position = reading.get("index")  # MQTT interface version 3; version 2 from the info message
        if position is None:
            position = row["idx"] if row["idx"] is not None else 0
        for limit in limits:
            value = reading.get(limit.value)
            if limit.position != position or isinstance(value, bool) or not isinstance(value, (int, float)):
                continue
            seen = (device_id, position, limit.value)
            if t < self._last_time.get(seen, 0):
                continue  # out of order
            self._last_time[seen] = t
            for key, side, bound in self._sides(limit):
                self._judge_value(limit, key, side, bound, float(value), t, row, now)

    def _judge_value(self, limit: LimitConfig, key: str, side: str, bound: float, value: float, t: int,
                     station: sqlite3.Row, now: int) -> None:
        # With the sign turned for a minimum, "beyond" is always "above".
        sign = 1 if side == "max" else -1
        name, unit = VALUE_TEXT[limit.value]
        where = (station["name"] or limit.station) + (f" (position {limit.position})" if limit.position else "")
        path = f"/station/{limit.station}"
        alert = self._open(key)
        if alert is not None:
            if sign * value <= sign * bound - limit.hysteresis:
                self._end(key, f"{where}: {name} back to {value:.2f} {unit}, {side} {bound:g} {unit}, "
                               f"after {_span(t - alert['since'])}", path, now)
            return
        if sign * value <= sign * bound:
            self._beyond.pop(key, None)
            return
        first, last, count = self._beyond.get(key, (t, t, 0))
        if t - last > _reading_gap(station):
            first, count = t, 0  # readings are missing in between: it may have been back inside
        if count and t == last:
            return  # the same reading again
        count += 1
        self._beyond[key] = (first, t, count)
        if count >= 2 and t - first >= self.cfg.limit_after_min * 60:
            del self._beyond[key]
            self._start(key, first, f"{where}: {name} {value:.2f} {unit}, {'above' if sign > 0 else 'below'} the "
                                    f"{side} of {bound:g} {unit} since {_clock(first, now)}", path, now)


class _transaction:
    """Both writes of an alert or none, so a restart neither repeats nor loses it."""

    def __init__(self, conn: sqlite3.Connection) -> None:
        self.conn = conn

    def __enter__(self) -> None:
        self.conn.execute("BEGIN")

    def __exit__(self, kind, *_) -> None:
        self.conn.execute("COMMIT" if kind is None else "ROLLBACK")


# -- delivery (FR-6.5) --------------------------------------------------------------


class Delivery:
    """Sends the stored messages in order, with the pauses after a failure."""

    def __init__(self, conn: sqlite3.Connection, cfg: AlertsConfig) -> None:
        self.conn = conn
        self.cfg = cfg
        self.delay = cfg.retry_min_s
        self.next_try = 0.0

    async def deliver(self, now: float, sender=send) -> None:
        if now < self.next_try:
            return
        dropped = self.conn.execute("DELETE FROM alert_messages WHERE created < ?",
                                    (now - self.cfg.retry_for_s,)).rowcount
        if dropped:
            log.error("%d alert(s) could not be sent for %s and were dropped", dropped, _span(self.cfg.retry_for_s))
        for row in self.conn.execute("SELECT * FROM alert_messages ORDER BY id").fetchall():
            try:
                await asyncio.to_thread(sender, self.cfg, row["text"], row["click"])
            except DeliveryError as e:
                log.warning("Alert not sent: %s; retrying in %s", e, _span(self.delay))
                self.next_try = now + self.delay
                self.delay = min(self.delay * 2, self.cfg.retry_max_s)
                return
            self.conn.execute("DELETE FROM alert_messages WHERE id = ?", (row["id"],))
            self.delay = self.cfg.retry_min_s


async def run(cfg: Config, conn: sqlite3.Connection, engine: AlertEngine, broadcaster: Broadcaster) -> None:
    """Judges and sends in two loops, so a slow server does not delay the judging."""

    async def every(action) -> None:
        while True:
            try:
                await action()
            except Exception:
                log.exception("Alerts failed")
            await asyncio.sleep(cfg.alerts.check_every_s)

    async def judge() -> None:
        engine.tick(int(time.time()), broadcaster.mqtt_connected)

    delivery = Delivery(conn, cfg.alerts)

    async def deliver() -> None:
        await delivery.deliver(time.time())

    await asyncio.gather(every(judge), every(deliver))
