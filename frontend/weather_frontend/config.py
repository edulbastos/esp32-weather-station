"""Configuration file (TOML), with the defaults of the specification.

Every configurable value of the frontend lives here (NFR-4.2); the file
`/etc/weather-frontend/config.toml` overrides any of them.
"""

from __future__ import annotations

import math
import os
import re
import tomllib
from dataclasses import dataclass, field, fields
from urllib.parse import urlsplit
from zoneinfo import ZoneInfo

DEFAULT_PATH = "/etc/weather-frontend/config.toml"
ENV_PATH = "WEATHER_FRONTEND_CONFIG"


@dataclass
class MqttConfig:
    host: str = "127.0.0.1"
    port: int = 1883
    username: str = ""
    password: str = ""
    client_id: str = "weather-frontend"  # FR-3.2; another one for a local test (section 6.6)
    topic_prefix: str = "weather-station"  # MQTT_TOPIC_PREFIX of the station
    keepalive_s: int = 60
    reconnect_min_s: float = 1.0  # NFR-2.1: 1 s, doubling...
    reconnect_max_s: float = 60.0  # ...up to 60 s


@dataclass
class LimitConfig:
    """FR-6.3: one [[alerts.limits]] entry."""

    station: str
    value: str
    position: int = 0
    min: float | None = None
    max: float | None = None
    hysteresis: float = 0.5  # in the unit of the value


@dataclass
class AlertsConfig:
    url: str = ""  # FR-6.1: ntfy topic URL, a secret; empty = no [alerts] section, no alerts
    token: str = ""
    offline_after_min: int = 10  # FR-6.2
    limit_after_min: int = 5  # FR-6.3
    ignore: list[str] = field(default_factory=list)  # device identifiers
    limits: list[LimitConfig] = field(default_factory=list)
    reading_max_age_s: int = 600  # FR-6.3: older readings are not judged
    check_every_s: int = 10
    timeout_s: int = 20
    retry_min_s: int = 60  # FR-6.5: 1 min, doubling...
    retry_max_s: int = 3600  # ...up to 1 h...
    retry_for_s: int = 86400  # ...for at most 24 h

    @property
    def enabled(self) -> bool:
        return bool(self.url)


@dataclass
class Config:
    public_origin: str = "https://weather.elbastos.com.br"  # FR-2.7
    listen_host: str = "127.0.0.1"  # FR-1.1: never a public address
    listen_port: int = 8081
    trusted_proxies: list[str] = field(default_factory=lambda: ["127.0.0.1", "::1"])  # FR-2.6
    db_path: str = "/var/lib/weather-frontend/weather.db"
    backup_dir: str = "/var/lib/weather-frontend/backup"  # NFR-2.3
    backup_keep: int = 7
    backup_hour: int = 3  # local time of the daily maintenance (backup, retention)
    retention_days: int = 0  # FR-5.1: 0 = keep forever
    session_days: int = 30  # FR-2.4
    session_renew_s: int = 3600  # FR-2.4: renewed at most once per hour
    login_max_failures: int = 5  # FR-2.6
    login_window_s: int = 900
    password_min_length: int = 10  # FR-2.3
    sse_keepalive_s: int = 25  # section 6.2
    log_throttle_s: int = 60  # FR-3.7
    time_zone: str = "America/Sao_Paulo"  # FR-5.5: days of the 30-day and 1-year charts
    long_chart_cache_s: int = 600  # FR-5.7
    history_totals_cache_s: int = 60  # NFR-1.1: number of stored readings on the station page
    replay_notice_s: int = 30  # FR-3.12: chart reloads of open pages during a replay
    mqtt: MqttConfig = field(default_factory=MqttConfig)
    alerts: AlertsConfig = field(default_factory=AlertsConfig)

    @property
    def cookie_name(self) -> str:
        return "ws_session"


def _apply(obj, values: dict, where: str) -> None:
    known = {f.name: f for f in fields(obj)}
    for key, value in values.items():
        if key not in known:
            raise ValueError(f"unknown setting {where}{key}")
        current = getattr(obj, key)
        if isinstance(current, (MqttConfig, AlertsConfig)):
            if not isinstance(value, dict):
                raise ValueError(f"[{key}] must be a table")
            _apply(current, value, f"{key}.")
        else:
            if isinstance(current, bool) or not isinstance(value, type(current)):
                if isinstance(current, float) and isinstance(value, int):
                    value = float(value)
                else:
                    raise ValueError(f"{where}{key} must be of type {type(current).__name__}")
            setattr(obj, key, value)


ALERT_VALUES = ("temperature_c", "humidity_rh", "pressure_msl_hpa", "dew_point_c")  # FR-6.3
_DEVICE_ID = re.compile(r"ws-[0-9a-f]{12}")
_NTFY_TOPIC = re.compile(r"[-_A-Za-z0-9]{1,64}")


def _limit(entry, where: str) -> LimitConfig:
    """One [[alerts.limits]] table, checked (FR-6.7)."""
    if not isinstance(entry, dict):
        raise ValueError(f"{where} must be a table, written as [[alerts.limits]]")
    known = {f.name for f in fields(LimitConfig)}
    for key, value in entry.items():
        if key not in known:
            raise ValueError(f"unknown setting {where}.{key}")
        if key in ("station", "value"):
            ok = isinstance(value, str)
        elif key == "position":
            ok = isinstance(value, int) and not isinstance(value, bool) and value >= 0
        else:
            ok = isinstance(value, (int, float)) and not isinstance(value, bool) and math.isfinite(value)
        if not ok:
            raise ValueError(f"{where}.{key} has a value that is not allowed")
    for key in ("station", "value"):
        if key not in entry:
            raise ValueError(f"{where}.{key} is missing")
    limit = LimitConfig(**entry)
    if not _DEVICE_ID.fullmatch(limit.station):
        raise ValueError(f"{where}.station must be a device identifier, e.g. ws-a0b76551a842")
    if limit.value not in ALERT_VALUES:
        raise ValueError(f"{where}.value must be one of {', '.join(ALERT_VALUES)}")
    if limit.min is None and limit.max is None:
        raise ValueError(f"{where} needs min, max or both")
    if limit.min is not None and limit.max is not None and limit.min >= limit.max:
        raise ValueError(f"{where}.min must be below max")
    if limit.hysteresis < 0:
        raise ValueError(f"{where}.hysteresis must not be negative")
    return limit


def _check_alerts(a: AlertsConfig) -> None:
    """FR-6.7. The messages never show the URL or the token, which are secrets."""
    try:
        url = urlsplit(a.url)
        valid = url.scheme == "https" and bool(url.hostname) and not url.query and not url.fragment
    except ValueError:
        valid = False
    if not valid or not _NTFY_TOPIC.fullmatch(url.path.rsplit("/", 1)[-1]):
        raise ValueError("alerts.url must be the https URL of an ntfy topic, e.g. https://ntfy.sh/<topic>")
    if not a.token.isascii() or not a.token.isprintable():
        raise ValueError("alerts.token holds a character that is not allowed")
    for key in ("offline_after_min", "limit_after_min"):
        if getattr(a, key) < 0:
            raise ValueError(f"alerts.{key} must not be negative")
    for key in ("reading_max_age_s", "check_every_s", "timeout_s", "retry_min_s", "retry_max_s", "retry_for_s"):
        if getattr(a, key) < 1:
            raise ValueError(f"alerts.{key} must be at least 1")
    for device_id in a.ignore:
        if not isinstance(device_id, str) or not _DEVICE_ID.fullmatch(device_id):
            raise ValueError("alerts.ignore must hold device identifiers, e.g. ws-a0b76551a842")
    a.limits = [_limit(entry, f"alerts.limits[{i}]") for i, entry in enumerate(a.limits)]
    sides = [(x.station, x.position, x.value) for x in a.limits]
    if len(set(sides)) != len(sides):
        raise ValueError("alerts.limits names the same value of a sensor twice; put min and max into one entry")


def load(path: str | None = None) -> Config:
    """Reads the configuration file; a missing file at the default path gives the defaults."""
    path = path or os.environ.get(ENV_PATH) or DEFAULT_PATH
    cfg = Config()
    try:
        with open(path, "rb") as f:
            values = tomllib.load(f)
    except FileNotFoundError:
        if path != DEFAULT_PATH:
            raise
        return cfg
    _apply(cfg, values, "")
    try:
        ZoneInfo(cfg.time_zone)
    except (OSError, ValueError, KeyError):  # ZoneInfoNotFoundError is a KeyError
        raise ValueError(f"time_zone: {cfg.time_zone!r} is not a known IANA time zone") from None
    if "alerts" in values:
        _check_alerts(cfg.alerts)
    cfg.public_origin = cfg.public_origin.rstrip("/")
    return cfg
