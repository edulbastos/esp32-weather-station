"""The chart periods of 30 days and 1 year (FR-5.5 to FR-5.9): computed only on
request and kept for some minutes, since one reading hardly changes them."""

from __future__ import annotations

import datetime as dt
import sqlite3
import threading
import time
from zoneinfo import ZoneInfo

from . import db

# FR-5.5: name in the URL -> hours, number of buckets.
PERIODS = {"30d": (720, 120), "1y": (8760, 365)}


class LongCharts:
    def __init__(self, time_zone: str, keep_s: float) -> None:
        self.zone = ZoneInfo(time_zone)
        self.keep_s = keep_s
        self._guard = threading.Lock()
        self._locks: dict[tuple[str, str], threading.Lock] = {}
        self._kept: dict[tuple[str, str], tuple[float, tuple, dict]] = {}

    def get(self, conn: sqlite3.Connection, station: dict, period: str, now: int) -> dict:
        """The chart data in the format of `db.chart_period`, with the extremes in each record."""
        key = (station["device_id"], period)
        # A replaced sensor or another altitude changes the chart at once.
        made_for = (station.get("altitude_m"), station.get("publish_period_s"),
                    tuple((g["key"], g["sensor_id"], tuple(g["sensor_ids"])) for g in station["sensors"]))
        with self._guard:
            lock = self._locks.setdefault(key, threading.Lock())
        with lock:  # FR-5.7: simultaneous requests wait for one computation
            kept = self._kept.get(key)
            if kept and time.monotonic() - kept[0] < self.keep_s and kept[1] == made_for:
                return kept[2]
            hours, points = PERIODS[period]
            # FR-5.5: buckets from local midnight, with the UTC offset of today.
            offset = int(dt.datetime.fromtimestamp(now, self.zone).utcoffset().total_seconds())
            chart = db.chart_period(conn, station, hours, points, now, offset=offset, extremes=True)
            self._kept[key] = (time.monotonic(), made_for, chart)
            return chart
