import asyncio
import io
import json
import re
import urllib.error

import pytest

from conftest import DEV, INFO, SENSOR, T0, data_msg
from weather_frontend import alerts, cli, db
from weather_frontend.alerts import AlertEngine, Delivery, DeliveryError
from weather_frontend.config import LimitConfig, load
from weather_frontend.events import Broadcaster
from weather_frontend.ingest import ReplayNotice

TOPIC = f"weather-station/{DEV}/"
MIN = 60
URL = "https://ntfy.sh/0123456789abcdef"


@pytest.fixture
def acfg(cfg):
    cfg.alerts.url = URL
    return cfg


def texts(conn):
    return [r["text"] for r in conn.execute("SELECT text FROM alert_messages ORDER BY id")]


def feed(ing, engine, t, now=None, **extra):
    for ev in ing.handle(TOPIC + "data/0", data_msg(t=t, schema=3, index=0, **extra), False, now or t):
        if ev["type"] == "reading":
            engine.on_reading(ev["device_id"], ev["sensor_id"], ev["reading"], now or t)


@pytest.fixture
def online(ing):
    ing.handle(TOPIC + "info", json.dumps(INFO).encode(), True, T0)
    ing.handle(TOPIC + "status", b"online", True, T0)
    ing.handle(TOPIC + "data/0", data_msg(schema=3, index=0), False, T0)


# -- stations and broker (FR-6.2, FR-6.4) ---------------------------------------


def test_offline_once_and_back(acfg, conn, ing, online):
    e = AlertEngine(conn, acfg, T0)
    e.tick(T0, True)
    ing.handle(TOPIC + "status", b"offline", False, T0 + 30)
    e.tick(T0 + 30, True)
    e.tick(T0 + 30 + 10 * MIN - 1, True)
    assert texts(conn) == []
    e.tick(T0 + 30 + 10 * MIN, True)
    e.tick(T0 + 30 + 20 * MIN, True)
    assert len(texts(conn)) == 1  # no reminders
    assert re.fullmatch(r"Varanda: offline since \d\d:\d\d \(last reading 23\.41 °C, 56\.12 %RH, 1012\.95 hPa\)",
                        texts(conn)[0])
    assert conn.execute("SELECT click FROM alert_messages").fetchone()[0] == f"https://weather.example/station/{DEV}"
    # a restart of the service does not repeat the alert, and the end is still reported
    e = AlertEngine(conn, acfg, T0 + 40 * MIN)
    e.tick(T0 + 40 * MIN, True)
    e.tick(T0 + 60 * MIN, True)
    assert len(texts(conn)) == 1
    back = T0 + 30 + 85 * MIN
    ing.handle(TOPIC + "status", b"online", False, back)
    e.tick(back, True)
    assert len(texts(conn)) == 1  # online needs a reading (FR-4.4)
    feed(ing, e, back)
    e.tick(back, True)
    assert texts(conn)[1:] == ["Varanda: online again after 1 h 25 min"]


def test_short_drop_is_silent(acfg, conn, ing, online):
    e = AlertEngine(conn, acfg, T0)
    for start in (T0 + 60, T0 + 60 + 12 * MIN):  # two drops of 8 minutes do not add up
        ing.handle(TOPIC + "status", b"offline", False, start)
        e.tick(start, True)
        e.tick(start + 8 * MIN, True)
        ing.handle(TOPIC + "status", b"online", False, start + 8 * MIN)
        feed(ing, e, start + 8 * MIN)
        e.tick(start + 8 * MIN, True)
    assert texts(conn) == []


def test_no_data(acfg, conn, ing, online):
    e = AlertEngine(conn, acfg, T0)
    e.tick(T0 + 180, True)
    e.tick(T0 + 200, True)  # no reading within 3 publish intervals + 10 s
    e.tick(T0 + 200 + 10 * MIN, True)
    assert len(texts(conn)) == 1 and texts(conn)[0].startswith("Varanda: no data since ")


def test_ignored_and_imported_stations(acfg, conn, ing, online):
    acfg.alerts.ignore = [DEV]
    db.touch_station(conn, "ws-000000000001", T0)  # known only from an imported file
    e = AlertEngine(conn, acfg, T0)
    ing.handle(TOPIC + "status", b"offline", False, T0)
    e.tick(T0, True)
    e.tick(T0 + 60 * MIN, True)
    assert texts(conn) == []


def test_broker_lost(acfg, conn, ing, online):
    e = AlertEngine(conn, acfg, T0)
    e.tick(T0, True)
    e.tick(T0 + 60, False)
    e.tick(T0 + 60 + 10 * MIN, False)
    e.tick(T0 + 60 + 60 * MIN, False)
    assert len(texts(conn)) == 1 and texts(conn)[0].startswith("Broker not reachable since ")
    up = T0 + 60 + 90 * MIN
    e.tick(up, True)
    assert texts(conn)[1:] == ["Broker reachable again after 1 h 30 min"]
    e.tick(up + 9 * MIN, True)
    assert len(texts(conn)) == 2  # the stations are counted anew from the reconnection
    e.tick(up + 10 * MIN, True)
    assert len(texts(conn)) == 3 and "no data since" in texts(conn)[2]


# -- limits (FR-6.3) ---------------------------------------------------------------


@pytest.fixture
def limited(acfg, conn, ing, online):
    acfg.alerts.limits = [LimitConfig(DEV, "temperature_c", max=30.0, min=5.0)]
    return AlertEngine(conn, acfg, T0)


def test_limit_start_and_end(limited, conn, ing):
    t = T0 + MIN
    for i in range(5):
        feed(ing, limited, t + i * MIN, temperature_c=31.0)
    assert texts(conn) == []
    for i in range(5, 9):
        feed(ing, limited, t + i * MIN, temperature_c=31.2)
    assert len(texts(conn)) == 1
    assert re.fullmatch(r"Varanda: temperature 31\.20 °C, above the max of 30 °C since \d\d:\d\d", texts(conn)[0])
    feed(ing, limited, t + 9 * MIN, temperature_c=29.8)  # inside, but not by the margin
    assert len(texts(conn)) == 1
    feed(ing, limited, t + 10 * MIN, temperature_c=29.5)
    assert texts(conn)[1:] == ["Varanda: temperature back to 29.50 °C, max 30 °C, after 10 min"]


def test_limit_minimum(limited, conn, ing):
    for i in range(1, 7):
        feed(ing, limited, T0 + i * MIN, temperature_c=4.0)
    assert len(texts(conn)) == 1 and "below the min of 5 °C" in texts(conn)[0]
    feed(ing, limited, T0 + 7 * MIN, temperature_c=5.4)
    assert len(texts(conn)) == 1
    feed(ing, limited, T0 + 8 * MIN, temperature_c=5.5)
    assert len(texts(conn)) == 2


def test_limit_interrupted(limited, conn, ing):
    for i in range(1, 13):  # every fourth reading is inside
        feed(ing, limited, T0 + i * MIN, temperature_c=29.9 if i % 4 == 0 else 31.0)
    feed(ing, limited, T0 + 60 * MIN, temperature_c=31.0)
    feed(ing, limited, T0 + 120 * MIN, temperature_c=31.0)  # an hour without readings in between
    assert texts(conn) == []


def test_limit_judges_live_readings_only(limited, conn, ing):
    for i in range(1, 10):
        feed(ing, limited, T0 + i * MIN, now=T0 + 60 * MIN + i, temperature_c=31.0)  # old
        feed(ing, limited, T0 + i * MIN + 30, now=T0 + i * MIN + 40, temperature_c=31.0, replayed=True)
    assert texts(conn) == [] and conn.execute("SELECT COUNT(*) FROM readings").fetchone()[0] == 19


def test_limit_other_position_and_removed(limited, acfg, conn, ing):
    acfg.alerts.limits[0].position = 1
    for i in range(1, 8):
        feed(ing, limited, T0 + i * MIN, temperature_c=31.0)
    assert texts(conn) == []
    acfg.alerts.limits[0].position = 0
    for i in range(8, 16):
        feed(ing, limited, T0 + i * MIN, temperature_c=31.0)
    assert len(texts(conn)) == 1
    acfg.alerts.limits = []
    AlertEngine(conn, acfg, T0)  # the limit is gone: its alert ends without a message
    assert conn.execute("SELECT COUNT(*) FROM alerts").fetchone()[0] == 0 and len(texts(conn)) == 1


# -- sending (FR-6.1, FR-6.5, FR-6.6) -------------------------------------------------


def queue(conn, *items):
    for created, text in items:
        conn.execute("INSERT INTO alert_messages (created, text, click) VALUES (?, ?, 'https://x/')", (created, text))


def test_delivery_retries_in_order(acfg, conn, caplog):
    queue(conn, (T0, "one"), (T0 + 1, "two"))
    sent, fail = [], [True]

    def sender(cfg, text, click):
        if fail[0]:
            raise DeliveryError("the server answered 500")
        sent.append(text)

    d = Delivery(conn, acfg.alerts)
    asyncio.run(d.deliver(T0, sender))
    assert d.next_try == T0 + 60 and len(texts(conn)) == 2
    asyncio.run(d.deliver(T0 + 60, sender))
    assert d.next_try == T0 + 180  # doubled
    fail[0] = False
    asyncio.run(d.deliver(T0 + 100, sender))
    assert sent == []  # not before its time
    asyncio.run(d.deliver(T0 + 180, sender))
    assert sent == ["one", "two"] and texts(conn) == []
    queue(conn, (T0, "old"))
    asyncio.run(d.deliver(T0 + 86401, sender))
    assert sent == ["one", "two"] and texts(conn) == [] and "dropped" in caplog.text


class FakeOpener:
    def __init__(self, result):
        self.result, self.request = result, None

    def open(self, request, timeout):
        self.request = request
        if isinstance(self.result, Exception):
            raise self.result
        return io.BytesIO(self.result)


def test_send(acfg, monkeypatch):
    opener = FakeOpener(b"{}")
    monkeypatch.setattr(alerts.urllib.request, "build_opener", lambda *a: opener)
    acfg.alerts.token = "tk_secret"
    alerts.send(acfg.alerts, "Escritório: offline", "https://weather.example/station/x")
    r = opener.request
    assert r.get_method() == "POST" and r.full_url == URL and r.data == "Escritório: offline".encode()
    assert r.get_header("Authorization") == "Bearer tk_secret"
    assert r.get_header("Click") == "https://weather.example/station/x"
    for error in (urllib.error.HTTPError(URL, 403, "Forbidden", {}, None), urllib.error.URLError("refused"),
                  TimeoutError(URL)):
        opener.result = error
        with pytest.raises(DeliveryError) as e:
            alerts.send(acfg.alerts, "x", "https://x/")
        assert "0123456789abcdef" not in str(e.value) and "tk_secret" not in str(e.value)


def test_redirect_is_a_failure():
    assert alerts._NoRedirect().redirect_request(None, None, 302, "Found", {}, "https://elsewhere/") is None


def test_command(tmp_path, monkeypatch, capsys):
    path = tmp_path / "config.toml"
    path.write_text(f'[alerts]\nurl = "{URL}"\n')
    sent = []
    monkeypatch.setattr(alerts, "send", lambda cfg, text, click: sent.append(text))
    assert cli.main(["--config", str(path), "alert", "test"]) == 0 and len(sent) == 1

    def refuse(*a):
        raise DeliveryError("the server answered 403")

    monkeypatch.setattr(alerts, "send", refuse)
    assert cli.main(["--config", str(path), "alert", "test"]) == 1
    assert "the server answered 403" in capsys.readouterr().err
    path.write_text("")
    assert cli.main(["--config", str(path), "alert", "test"]) == 1


# -- configuration (FR-6.7) --------------------------------------------------------------


def config(tmp_path, text):
    path = tmp_path / "config.toml"
    path.write_text(text)
    return load(str(path))


def test_config(tmp_path):
    assert not config(tmp_path, "").alerts.enabled
    c = config(tmp_path, f'[alerts]\nurl = "{URL}"\nignore = ["{DEV}"]\n[[alerts.limits]]\n'
                         f'station = "{DEV}"\nvalue = "humidity_rh"\nmax = 80\n')
    assert c.alerts.enabled and c.alerts.limits == [LimitConfig(DEV, "humidity_rh", max=80)]


@pytest.mark.parametrize("text, named", [
    ("", "alerts.url"),
    ('url = "http://ntfy.sh/secrettopic"', "alerts.url"),
    ('url = "https://ntfy.sh/"', "alerts.url"),
    ('url = "https://ntfy.sh/a"\nignore = ["Varanda"]', "alerts.ignore"),
    ('url = "https://ntfy.sh/a"\nlimit_after = 3', "alerts.limit_after"),
    ('url = "https://ntfy.sh/a"\n[[alerts.limits]]\nstation = "%s"\nvalue = "wind"\nmin = 1' % DEV, "limits[0].value"),
    ('url = "https://ntfy.sh/a"\n[[alerts.limits]]\nstation = "%s"\nvalue = "humidity_rh"' % DEV, "limits[0] needs min"),
    ('url = "https://ntfy.sh/a"\n[[alerts.limits]]\nstation = "x"\nvalue = "humidity_rh"\nmin = 1', "limits[0].station"),
    ('url = "https://ntfy.sh/a"\n[[alerts.limits]]\nvalue = "humidity_rh"\nmin = 1', "limits[0].station is missing"),
    ('url = "https://ntfy.sh/a"\n[[alerts.limits]]\nstation = "%s"\nvalue = "humidity_rh"\nmin = "1"' % DEV, "limits[0].min"),
])
def test_config_mistakes(tmp_path, text, named):
    with pytest.raises(ValueError) as e:
        config(tmp_path, "[alerts]\n" + text)
    assert named in str(e.value) and "secrettopic" not in str(e.value)


def test_example_config(tmp_path):
    """The commented [alerts] section of the example is valid once uncommented."""
    import pathlib
    text = (pathlib.Path(__file__).parent.parent / "config.example.toml").read_text()
    assert not config(tmp_path, text).alerts.enabled
    head, section = text.split("#[alerts]")
    section = "\n".join(line[1:] if line.startswith("#") else line for line in section.split("\n"))
    c = config(tmp_path, head + "[alerts]" + section)
    assert c.alerts.limits[0].max == 35.0 and c.alerts.offline_after_min == 10


# -- replayed readings (FR-3.12) ------------------------------------------------------------


def test_replayed_is_stored_but_never_current(ing, conn, online):
    live = db.get_station(conn, DEV)
    ev = ing.handle(TOPIC + "data/0", data_msg(t=T0 - 600, schema=3, index=0, replayed=True), False, T0 + 5)
    assert ev == [{"type": "replayed", "device_id": DEV}]
    assert ing.handle(TOPIC + "data/0", data_msg(t=T0 - 600, schema=3, index=0, replayed=True), False, T0 + 6) == []
    # even when it is newer than the latest live one
    assert ing.handle(TOPIC + "data/0", data_msg(t=T0 + 60, schema=3, index=0, replayed=True), False, T0 + 400)
    st = db.get_station(conn, DEV)
    assert conn.execute("SELECT COUNT(*) FROM readings").fetchone()[0] == 3
    assert st["last_reading"] == live["last_reading"] and st["sensors"] == live["sensors"]


def test_replayed_without_time(ing, conn, caplog):
    assert ing.handle(TOPIC + "data/0", data_msg(t=None, schema=3, index=0, replayed=True), False, T0) == []
    assert "replayed reading without a valid time" in caplog.text
    assert conn.execute("SELECT COUNT(*) FROM readings").fetchone()[0] == 0


def test_replayed_of_a_replaced_sensor(ing, conn, online):
    """A sensor only seen in replayed readings joins the card of its position."""
    ing.handle(TOPIC + "data/0", data_msg(t=T0 - 600, sensor="bme280-00000001", schema=3, index=0, replayed=True),
               False, T0 + 5)
    sensors = db.get_station(conn, DEV)["sensors"]
    assert len(sensors) == 1 and set(sensors[0]["sensor_ids"]) == {SENSOR, "bme280-00000001"}


def test_replay_notice():
    async def play():
        b = Broadcaster()
        sub = b.subscribe()
        n = ReplayNotice(b, 0.05)
        for _ in range(20):
            n.reading(DEV)
        assert sub.queue.empty()
        await asyncio.sleep(0.1)
        assert sub.queue.qsize() == 1 and sub.queue.get_nowait() == {"type": "history", "device_id": DEV}
        n.reading(DEV)
        await asyncio.sleep(0.1)
        assert sub.queue.qsize() == 1

    asyncio.run(play())
