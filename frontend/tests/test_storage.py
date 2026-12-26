import asyncio
import sqlite3
from types import SimpleNamespace

import pytest

from conftest import DEV, SENSOR, T0, data_msg
from weather_frontend import db, ingest, maintenance
from weather_frontend.events import Broadcaster

TOPIC = f"weather-station/{DEV}/data"


def fill(conn):
    """Lets the database grow no further, which SQLite reports like a full disk."""
    conn.execute(f"PRAGMA max_page_count = {conn.execute('PRAGMA page_count').fetchone()[0]}")


def store_until_full(ing):
    for i in range(1, 2000):
        ing.handle(TOPIC, data_msg(t=T0 + 60 * i), False, T0 + 60 * i)


def test_full_disk_is_noticed_and_its_end(ing, conn):
    fill(conn)
    with pytest.raises(sqlite3.OperationalError, match="full"):
        store_until_full(ing)
    assert not ing.storage_ok  # NFR-2.4 since v1.6.2
    now = T0 + 200_000
    ing.handle(TOPIC, b"not json", False, now)  # nothing to store: says nothing about the disk
    ing.handle(TOPIC, b"", True, now)
    assert not ing.storage_ok
    conn.execute("PRAGMA max_page_count = 100000")
    assert ing.handle(TOPIC, data_msg(t=now), False, now)
    assert ing.storage_ok


def test_storage_state_reaches_healthz(cfg, conn, monkeypatch):
    broadcaster, seen = Broadcaster(), []

    class Client:
        def __init__(self, **kwargs):
            self.messages = self.receive()

        async def __aenter__(self):
            return self

        async def __aexit__(self, *exc):
            return False

        async def subscribe(self, topics):
            pass

        async def receive(self):
            now = int(ingest.time.time())
            for i in range(3):
                if i == 1:
                    conn.execute("PRAGMA query_only = 1")  # every write fails
                if i == 2:
                    conn.execute("PRAGMA query_only = 0")
                yield SimpleNamespace(topic=SimpleNamespace(value=TOPIC), payload=data_msg(t=now + i), retain=False)
                seen.append(broadcaster.storage_ok)
            raise asyncio.CancelledError

    monkeypatch.setattr(ingest.aiomqtt, "Client", Client)
    with pytest.raises(asyncio.CancelledError):
        asyncio.run(ingest.run(cfg, conn, broadcaster))
    assert seen == [True, False, True]


def test_time_index_dropped_from_an_existing_database(cfg, ing, conn):
    ing.handle(TOPIC, data_msg(), False, T0)
    conn.execute("CREATE INDEX readings_time ON readings (time)")  # as up to v1.6.1
    db.connect(cfg.db_path).close()
    assert not conn.execute("SELECT 1 FROM sqlite_master WHERE name = 'readings_time'").fetchall()
    assert conn.execute("SELECT value FROM meta WHERE key = 'schema_version'").fetchone()[0] == "3"
    assert conn.execute("SELECT COUNT(*) FROM readings").fetchone()[0] == 1


def test_retention(cfg, ing, conn):
    now = T0 + 10 * 86400
    for sensor in (SENSOR, "bme280-91aa0e33"):
        for day in range(10):
            ing.handle(TOPIC, data_msg(t=T0 + day * 86400, sensor=sensor), False, now)
    assert maintenance.apply_retention(cfg, now) == 0  # FR-5.1: 0 keeps everything
    cfg.retention_days = 3
    assert maintenance.apply_retention(cfg, now) == 14
    rows = conn.execute("SELECT sensor_id, MIN(time), COUNT(*) FROM readings GROUP BY sensor_id").fetchall()
    assert [tuple(r)[1:] for r in rows] == [(T0 + 7 * 86400, 3)] * 2
