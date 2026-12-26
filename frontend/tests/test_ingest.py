import json

from conftest import DEV, INFO, SENSOR, T0, data_msg
from weather_frontend import db

TOPIC = f"weather-station/{DEV}/"


def test_data_stored_once(ing, conn):
    ev = ing.handle(TOPIC + "data", data_msg(), False, T0 + 1)
    assert ev and ev[0]["type"] == "reading" and ev[0]["sensor_id"] == SENSOR
    # QoS 1 duplicate and the retained copy on reconnection: no new reading, no event (FR-3.4)
    assert ing.handle(TOPIC + "data", data_msg(), False, T0 + 2) == []
    assert ing.handle(TOPIC + "data", data_msg(), True, T0 + 100) == []
    rows = conn.execute("SELECT * FROM readings").fetchall()
    assert len(rows) == 1 and rows[0]["pressure_msl_hpa"] == 1012.95 and rows[0]["rssi_dbm"] == -67
    st = conn.execute("SELECT * FROM stations").fetchone()
    assert st["device_id"] == DEV  # discovered automatically (FR-3.3)


def test_tendency_only_in_latest(ing, conn):
    ing.handle(TOPIC + "data", data_msg(pressure_trend_hpa=-1.82, pressure_trend="falling", forecast_code="O",
                                        forecast="Showery, becoming less settled"), False, T0)
    latest = json.loads(conn.execute("SELECT payload_json FROM latest").fetchone()[0])
    assert latest["forecast_code"] == "O" and latest["pressure_trend"] == "falling"
    cols = [r[1] for r in conn.execute("PRAGMA table_info(readings)")]
    assert "forecast" not in cols  # FR-3.5


def test_old_firmware_fields_missing(ing, conn):
    msg = json.dumps({"device_id": DEV, "sensor_id": SENSOR, "time": T0, "temperature_c": 20.0,
                      "humidity_rh": 50.0, "pressure_hpa": 1000.0}).encode()
    assert ing.handle(TOPIC + "data", msg, False, T0)
    r = conn.execute("SELECT * FROM readings").fetchone()
    assert r["pressure_msl_hpa"] is None and r["dew_point_c"] is None and r["rssi_dbm"] is None  # FR-3.9


def test_without_time(ing, conn):
    assert ing.handle(TOPIC + "data", data_msg(t=None), False, T0 + 5)
    r = conn.execute("SELECT * FROM readings").fetchone()
    assert r["time"] == T0 + 5 and r["time_from_receipt"] == 1
    # the retained copy of a message without time is not stored again with a new receive time
    ing.handle(TOPIC + "data", data_msg(t=None), True, T0 + 500)
    assert conn.execute("SELECT COUNT(*) FROM readings").fetchone()[0] == 1


def test_malformed_dropped(ing, conn):
    assert ing.handle(TOPIC + "data", b"not json", False, T0) == []
    assert ing.handle(TOPIC + "data", data_msg(device_id="ws-000000000000"), False, T0) == []
    assert ing.handle(TOPIC + "data", data_msg(temperature_c=150.0), False, T0) == []  # station FR-1.6
    assert ing.handle(TOPIC + "data", data_msg(sensor_id=None), False, T0) == []
    assert ing.handle("weather-station/NotAnId/data", data_msg(), False, T0) == []
    assert ing.handle(TOPIC + "status", b"maybe", False, T0) == []
    assert conn.execute("SELECT COUNT(*) FROM readings").fetchone()[0] == 0
    assert conn.execute("SELECT COUNT(*) FROM stations").fetchone()[0] == 0
    # the ingestion goes on after malformed messages (FR-3.7)
    assert ing.handle(TOPIC + "data", data_msg(), False, T0)


def test_info_and_groups(ing, conn):
    ing.handle(TOPIC + "info", json.dumps(INFO).encode(), True, T0)
    ing.handle(TOPIC + "data", data_msg(), False, T0)
    st = db.get_station(conn, DEV)
    assert st["name"] == "Varanda" and st["altitude_m"] == 760 and st["publish_period_s"] == 60
    assert len(st["sensors"]) == 1
    g = st["sensors"][0]
    assert g["key"] == "p0" and g["sensor_id"] == SENSOR and g["latest"]["temperature_c"] == 23.41
    assert g["channels"][2]["offset"] == -1.0


def test_sensor_replacement(ing, conn):
    ing.handle(TOPIC + "info", json.dumps(INFO).encode(), True, T0)
    ing.handle(TOPIC + "data", data_msg(t=T0), False, T0)
    new = json.loads(json.dumps(INFO))
    new["sensors"][0]["id"] = "bme280-91aa0e33"
    ing.handle(TOPIC + "info", json.dumps(new).encode(), False, T0 + 60)
    ing.handle(TOPIC + "data", data_msg(t=T0 + 120, sensor="bme280-91aa0e33"), False, T0 + 120)
    st = db.get_station(conn, DEV)
    assert len(st["sensors"]) == 1  # one position, one card (FR-3.8)
    g = st["sensors"][0]
    assert g["sensor_id"] == "bme280-91aa0e33" and set(g["sensor_ids"]) == {SENSOR, "bme280-91aa0e33"}
    assert st["sensor_changes"][0]["old_id"] == SENSOR
    # the chart of the position continues across the replacement
    p = db.chart_period(conn, st, 1, 60, T0 + 130)
    assert len(p["sensors"][0]["records"]) == 2


def test_status(ing, conn):
    ev = ing.handle(TOPIC + "status", b"online", True, T0)
    assert ev[0]["status"] == "online" and ev[0]["time"] == T0
    # the retained status again on reconnection keeps its first time
    ev = ing.handle(TOPIC + "status", b"online", True, T0 + 500)
    assert ev[0]["time"] == T0
    ev = ing.handle(TOPIC + "status", b"offline", False, T0 + 600)
    assert ev[0]["status"] == "offline" and ev[0]["time"] == T0 + 600


def test_metar(ing, conn):
    m = {"station": "SBGR", "obs_time": T0, "qnh_ref_hpa": 1025.5, "qnh_hpa": 1026.3, "diff_hpa": 0.8,
         "median_diff_hpa": None, "samples": 3, "suggested_offset_hpa": None, "suggested_altitude_m": None}
    assert ing.handle(TOPIC + "metar", json.dumps(m).encode(), True, T0)
    assert ing.handle(TOPIC + "metar", json.dumps(m).encode(), True, T0 + 9) == []  # same retained message
    assert db.get_station(conn, DEV)["metar"]["station"] == "SBGR"
    ing.handle(TOPIC + "metar", b"", True, T0 + 10)  # cleared on the broker
    assert db.get_station(conn, DEV)["metar"] is None


def test_chart_buckets(ing, conn):
    ing.handle(TOPIC + "info", json.dumps(INFO).encode(), True, T0)
    now = T0 + 3600
    # two readings in one 15-minute bucket, one in the next
    for t, temp in ((now - 1800, 20.0), (now - 1790, 22.0), (now - 600, 25.0)):
        ing.handle(TOPIC + "data", data_msg(t=t, temperature_c=temp), False, t)
    st = db.get_station(conn, DEV)
    p = db.chart_period(conn, st, 24, 96, now)
    assert p["bucket_s"] == 900 and p["available"]
    recs = p["sensors"][0]["records"]
    temps = [r[1] for r in recs]
    assert 21.0 in temps and 25.0 in temps
    assert recs[0][3] == 1012.95  # sea-level pressure as received
    # a reading older than the period is left out
    p1 = db.chart_period(conn, st, 1, 60, now + 2900)
    assert [r[1] for r in p1["sensors"][0]["records"]] == [25.0]


# -- MQTT interface version 3 of the station (FR-3.10, FR-3.11) -----------------


def test_topics_include_v3(ing):
    topics = [t for t, _ in ing.topics()]
    assert "weather-station/+/data" in topics  # stations of v2.x
    assert "weather-station/+/data/+" in topics and "weather-station/+/health" in topics


def test_v3_data_per_position(ing, conn):
    ev = ing.handle(TOPIC + "data/0", data_msg(schema=3, index=0), False, T0)
    assert ev and ev[0]["type"] == "reading"
    # a second position without the station fields (rssi, tendency) stores them as empty
    msg = json.loads(data_msg(schema=3, index=1, sensor="bme280-00000001"))
    del msg["rssi_dbm"]
    assert ing.handle(TOPIC + "data/1", json.dumps(msg).encode(), False, T0)
    rows = {r["sensor_id"]: r for r in conn.execute("SELECT * FROM readings")}
    assert rows[SENSOR]["rssi_dbm"] == -67 and rows["bme280-00000001"]["rssi_dbm"] is None
    # v2 and v3 messages of the same reading are one reading (FR-3.4)
    assert ing.handle(TOPIC + "data", data_msg(), False, T0 + 1) == []
    assert conn.execute("SELECT COUNT(*) FROM readings").fetchone()[0] == 2


def test_v3_malformed(ing, conn):
    assert ing.handle(TOPIC + "data/1", data_msg(schema=3, index=0), False, T0) == []  # index differs
    assert ing.handle(TOPIC + "data/0", data_msg(schema=3), False, T0) == []  # index missing
    assert ing.handle(TOPIC + "data/x", data_msg(schema=3, index=0), False, T0) == []
    assert ing.handle(TOPIC + "data/254", data_msg(schema=3, index=254), False, T0) == []
    assert ing.handle(TOPIC + "data/0", data_msg(schema=4, index=0), False, T0) == []  # unknown version
    assert ing.handle(TOPIC + "data", data_msg(schema="3"), False, T0) == []
    assert ing.handle(TOPIC + "data/0/extra", data_msg(schema=3, index=0), False, T0) == []
    assert conn.execute("SELECT COUNT(*) FROM readings").fetchone()[0] == 0


def test_unknown_schema_logged(ing, caplog):
    ing.handle(TOPIC + "info", json.dumps({**INFO, "schema": 4}).encode(), False, T0)
    assert "schema 4 not supported" in caplog.text


def test_cleared_v2_topic_ignored(ing, conn, caplog):
    ing.handle(TOPIC + "data", data_msg(), True, T0)
    assert ing.handle(TOPIC + "data", b"", True, T0 + 1) == []
    assert "Dropped" not in caplog.text
    assert conn.execute("SELECT COUNT(*) FROM readings").fetchone()[0] == 1  # history kept


HEALTH = {"schema": 3, "device_id": DEV, "time": T0, "uptime_s": 86400, "reset_reason": "power-on",
          "heap_free_kb": 119, "heap_min_kb": 78, "heap_largest_kb": 108, "rssi_dbm": -59, "wifi_drops": 0,
          "wifi_drop_reasons": {}, "mqtt_tls": True, "rejected_samples": {"0": 0}}


def test_health_latest_only(ing, conn):
    ev = ing.handle(TOPIC + "health", json.dumps(HEALTH).encode(), True, T0)
    assert ev and ev[0]["type"] == "health" and ev[0]["health"]["heap_largest_kb"] == 108
    assert ing.handle(TOPIC + "health", json.dumps(HEALTH).encode(), True, T0 + 5) == []  # retained again
    newer = {**HEALTH, "uptime_s": 87000, "heap_min_kb": 70}
    assert ing.handle(TOPIC + "health", json.dumps(newer).encode(), False, T0 + 600)
    rows = conn.execute("SELECT * FROM health").fetchall()
    assert len(rows) == 1 and json.loads(rows[0]["payload_json"])["heap_min_kb"] == 70
    st = db.get_station(conn, DEV)
    assert st["health"]["received_at"] == T0 + 600 and st["health"]["mqtt_tls"] is True
    assert ing.handle(TOPIC + "health", json.dumps({"schema": 3}).encode(), False, T0) == []  # malformed
    ing.handle(TOPIC + "health", b"", True, T0 + 700)  # cleared on the broker
    assert db.get_station(conn, DEV)["health"] is None


def test_v2_station_has_no_health(ing, conn):
    ing.handle(TOPIC + "data", data_msg(), False, T0)
    assert db.get_station(conn, DEV)["health"] is None


def test_numbers_that_cannot_be_shown(ing, conn):
    # FR-3.7 since v1.6.1: one of these in a stored message broke the overview of every station.
    good = data_msg().decode()
    for bad in ("NaN", "Infinity", "-Infinity", "1e999", "1e300", "9" * 30):
        for key, old in (("dew_point_c", "14.21"), ("rssi_dbm", "-67"), ("time", str(T0))):
            text = good.replace(f'"{key}": {old}', f'"{key}": {bad}')
            assert text != good
            assert ing.handle(TOPIC + "data", text.encode(), False, T0) == [], (key, bad)
        assert ing.handle(TOPIC + "data", (good[:-1] + f', "other": [{bad}]}}').encode(), False, T0) == []
        for kind in ("info", "metar", "health"):
            assert ing.handle(TOPIC + kind, f'{{"sensors": [], "x": {bad}}}'.encode(), True, T0) == [], (kind, bad)
    assert ing.handle(TOPIC + "data", data_msg(forecast="\ud800"), False, T0) == []
    assert ing.handle(TOPIC + "metar", b"[" * 200_000, True, T0) == []
    assert conn.execute("SELECT COUNT(*) FROM stations").fetchone()[0] == 0
    assert ing.handle(TOPIC + "data", data_msg(), False, T0)


def test_time_ahead_of_the_server(ing, conn):
    # FR-3.4 since v1.6.1: such a reading stayed the latest one until its time came.
    assert ing.handle(TOPIC + "data", data_msg(t=T0 + 10 * 365 * 86400), False, T0) == []
    assert ing.handle(TOPIC + "data", data_msg(t=T0 + 301), False, T0) == []
    assert ing.handle(TOPIC + "data", data_msg(t=T0 + 301, replayed=True), False, T0) == []
    assert conn.execute("SELECT COUNT(*) FROM readings").fetchone()[0] == 0
    assert ing.handle(TOPIC + "data", data_msg(t=T0 + 300), False, T0)  # clocks a little apart
    assert ing.handle(TOPIC + "data", data_msg(t=T0 + 360), False, T0 + 360)
    assert conn.execute("SELECT time FROM latest").fetchone()[0] == T0 + 360
