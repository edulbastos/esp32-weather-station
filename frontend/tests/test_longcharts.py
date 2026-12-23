import json
import threading
import time

import pytest

from conftest import DEV, INFO, SENSOR, data_msg
from test_web import client, login  # noqa: F401  (fixture)
from weather_frontend import db
from weather_frontend.config import load
from weather_frontend.longcharts import LongCharts

TOPIC = f"weather-station/{DEV}/"
MIDNIGHT = 1_797_476_400  # 2026-12-17 00:00 in Sao Paulo (UTC-3)
DAY = 86400


@pytest.fixture
def filled(ing):
    ing.handle(TOPIC + "info", json.dumps(INFO).encode(), True, MIDNIGHT)
    for t, temp in ((-DAY - 1, 1.0), (-DAY, 10.0), (-DAY + 43200, 20.0), (-1, 30.0), (0, 5.0), (3600, 7.0)):
        ing.handle(TOPIC + "data", data_msg(t=MIDNIGHT + t, temperature_c=temp), False, MIDNIGHT + t)


def chart(conn, period, now, cache=None):
    cache = cache or LongCharts("America/Sao_Paulo", 600)
    return cache.get(conn, db.get_station(conn, DEV), period, now)


def test_year_by_local_days(conn, filled):
    p = chart(conn, "1y", MIDNIGHT + 7200)
    assert p["hours"] == 8760 and p["bucket_s"] == DAY and p["points"] == 365
    records = p["sensors"][0]["records"]
    assert [(r[1], r[4], r[5]) for r in records] == [(1.0, 1.0, 1.0), (20.0, 10.0, 30.0), (6.0, 5.0, 7.0)]
    assert records[0][8:] == [1012.95, 1012.95] and len(records[0]) == 10


def test_year_length(conn, ing, filled):
    first = MIDNIGHT - 364 * DAY
    for t in (first - 1, first):
        ing.handle(TOPIC + "data", data_msg(t=t, temperature_c=3.0), False, t)
    records = chart(conn, "1y", MIDNIGHT + 7200)["sensors"][0]["records"]
    assert len(records) == 4 and records[0][0] == first  # today and the 364 days before


def test_month_by_quarter_days(conn, filled):
    p = chart(conn, "30d", MIDNIGHT + 7200)
    assert p["bucket_s"] == 6 * 3600
    assert [r[1] for r in p["sensors"][0]["records"]] == [1.0, 10.0, 20.0, 30.0, 6.0]


def test_short_periods_have_no_extremes(conn, filled):
    p = db.chart_period(conn, db.get_station(conn, DEV), 168, 84, MIDNIGHT + 7200)
    assert all(len(r) == 4 for r in p["sensors"][0]["records"])


def test_cache(conn, ing, filled, monkeypatch):
    calls = []
    real = db.chart_period
    monkeypatch.setattr(db, "chart_period", lambda *a, **k: (calls.append(1), time.sleep(0.05), real(*a, **k))[2])
    cache = LongCharts("America/Sao_Paulo", 600)
    station = db.get_station(conn, DEV)
    threads = [threading.Thread(target=cache.get, args=(conn, station, "1y", MIDNIGHT + 7200)) for _ in range(5)]
    [t.start() for t in threads]
    [t.join() for t in threads]
    assert len(calls) == 1  # computed once for all of them
    chart(conn, "30d", MIDNIGHT + 7200, cache)
    assert len(calls) == 2
    replaced = json.loads(json.dumps(INFO))
    replaced["sensors"][0]["id"] = "bme280-91aa0e33"
    ing.handle(TOPIC + "info", json.dumps(replaced).encode(), False, MIDNIGHT + 7200)
    p = chart(conn, "1y", MIDNIGHT + 7200, cache)
    assert len(calls) == 3 and p["sensors"][0]["sensor_id"] == "bme280-91aa0e33"
    cache.keep_s = 0
    chart(conn, "1y", MIDNIGHT + 7200, cache)
    assert len(calls) == 4


def test_endpoint(client):  # noqa: F811
    url = f"/api/stations/{DEV}/charts/"
    assert client.get(url + "1y").status_code == 401
    login(client)
    p = client.get(url + "30d").json()["period"]
    assert p["hours"] == 720 and p["sensors"][0]["sensor_id"] == SENSOR
    assert client.get(url + "1y").json()["period"]["hours"] == 8760
    assert client.get(url + "2y").status_code == 404
    assert client.get("/api/stations/ws-000000000000/charts/1y").status_code == 404


def test_time_zone_checked(tmp_path):
    path = tmp_path / "c.toml"
    path.write_text('time_zone = "Brasilia"')
    with pytest.raises(ValueError, match="time_zone"):
        load(str(path))
    path.write_text('time_zone = "UTC"')
    assert load(str(path)).time_zone == "UTC"


def test_extremes_of_long_periods(conn, ing, filled):
    # FR-5.10: from the bucket extremes, with the time of the reading; the latest on a tie.
    ing.handle(TOPIC + "data", data_msg(t=MIDNIGHT - DAY + 600, temperature_c=30.0), False, MIDNIGHT - DAY + 600)
    for period in ("1y", "30d"):
        ext = chart(conn, period, MIDNIGHT + 7200)["sensors"][0]["extremes"]
        assert ext["temperature_c"] == {"min": 1.0, "min_time": MIDNIGHT - DAY - 1,
                                        "max": 30.0, "max_time": MIDNIGHT - 1}
        assert ext["pressure_msl_hpa"]["min"] == 1012.95


def test_extremes_of_short_periods(conn, ing, filled):
    # FR-5.10: from the readings, not the averaged points; only the last `hours`.
    now = MIDNIGHT + 7200
    for t, temp in ((now - 3700, -9.0), (now - 600, 40.0), (now - 300, 12.0)):
        ing.handle(TOPIC + "data", data_msg(t=t, temperature_c=temp, pressure_msl_hpa=None), False, t)
    st = db.get_station(conn, DEV)
    ext = db.chart_period(conn, st, 1, 60, now)["sensors"][0]["extremes"]
    # 7.0 at exactly one hour ago is inside, -9.0 before it is not.
    assert ext["temperature_c"] == {"min": 7.0, "min_time": now - 3600, "max": 40.0, "max_time": now - 600}
    # Readings without pressure_msl_hpa are reduced with the altitude, as in the chart (FR-5.2).
    assert 1000 < ext["pressure_msl_hpa"]["min"] < 1030
    ext = db.chart_period(conn, st, 168, 84, now)["sensors"][0]["extremes"]
    assert ext["temperature_c"]["min"] == -9.0 and ext["temperature_c"]["max"] == 40.0


def test_no_extremes_without_readings(conn, filled):
    ext = db.chart_period(conn, db.get_station(conn, DEV), 1, 60, MIDNIGHT + 30 * DAY)["sensors"][0]["extremes"]
    assert ext == {}
