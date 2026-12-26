"""tools/backup-pull: the server side is played by a fake `ssh` that runs the command of the README."""
import os
import re
import sys
from pathlib import Path

import pytest

from conftest import DEV, T0, data_msg
from weather_frontend import maintenance

FRONTEND = Path(__file__).parent.parent
sys.path.insert(0, str(FRONTEND / "tools" / "backup-pull"))
import fetch_backup  # noqa: E402

SERVER_DIR = "/var/lib/weather-frontend/backup"


@pytest.fixture
def server(cfg, ing, tmp_path, monkeypatch):
    """Backups in cfg.backup_dir, sent by the forced command of the README."""
    for i in range(500):
        ing.handle(f"weather-station/{DEV}/data", data_msg(t=T0 + 60 * i), False, T0 + 60 * i)
    line = re.search(r'^restrict,command="(.*)" ssh-ed25519', (FRONTEND / "README.md").read_text(), re.M).group(1)
    command = line.replace('\\"', '"')  # as sshd reads it
    assert SERVER_DIR in command
    (tmp_path / "command.sh").write_text(command.replace(SERVER_DIR, cfg.backup_dir))
    bin_dir = tmp_path / "bin"
    bin_dir.mkdir()

    def ssh(script):
        (bin_dir / "ssh").write_text("#!/bin/sh\n" + script)
        (bin_dir / "ssh").chmod(0o755)

    ssh(f"exec sh {tmp_path / 'command.sh'}\n")
    (bin_dir / "notify-send").write_text(f'#!/bin/sh\necho "$3" >> {tmp_path / "notified"}\n')
    (bin_dir / "notify-send").chmod(0o755)
    monkeypatch.setenv("PATH", f"{bin_dir}:{os.environ['PATH']}")
    return ssh


def run(tmp_path, *args):
    return fetch_backup.main(["--dir", str(tmp_path / "pc"), *args])


def names(tmp_path):
    return sorted(p.name for p in (tmp_path / "pc").iterdir())


def test_newest_backup_is_copied(cfg, server, tmp_path, capsys):
    os.makedirs(cfg.backup_dir)
    Path(cfg.backup_dir, "weather-20200101-033000.db").write_bytes(b"an older one")
    made = Path(maintenance.backup(cfg))
    assert run(tmp_path) == 0
    assert names(tmp_path) == [made.name]
    copy = tmp_path / "pc" / made.name
    assert copy.read_bytes() == made.read_bytes()
    assert copy.stat().st_mode & 0o077 == 0  # it holds password hashes
    assert "500 readings" in capsys.readouterr().out
    assert run(tmp_path) == 0 and names(tmp_path) == [made.name]  # the same one again
    assert not (tmp_path / "notified").exists()


def test_old_copies_are_removed(cfg, server, tmp_path):
    maintenance.backup(cfg)
    (tmp_path / "pc").mkdir()
    for day in range(1, 6):
        (tmp_path / "pc" / f"weather-2020010{day}-033000.db").touch()
    (tmp_path / "pc" / "notes.txt").touch()
    assert run(tmp_path, "--keep", "3") == 0
    assert len(names(tmp_path)) == 4 and names(tmp_path)[:2] == ["notes.txt", "weather-20200104-033000.db"]


def test_failures_keep_the_copies(cfg, server, tmp_path, capsys):
    old = tmp_path / "pc" / "weather-20200101-033000.db"
    old.parent.mkdir()
    old.touch()
    command = tmp_path / "command.sh"

    def fails(reason):
        assert run(tmp_path, "--keep", "1") == 1
        assert reason in capsys.readouterr().err
        assert names(tmp_path) == [old.name]

    fails("ssh weather-backup ended with")  # no backup directory on the server
    made = Path(maintenance.backup(cfg))
    server(f"sh {command} | head -c 3000\n")
    fails("did not arrive complete")
    server("echo Permission denied >&2; exit 255\n")
    fails("Permission denied")
    server("echo hello\n")
    fails("did not arrive complete")
    server(f"exec sh {command}\n")
    whole = made.read_bytes()
    made.write_bytes(whole[: len(whole) // 2])
    fails("the backup is damaged")
    assert "days old" in (tmp_path / "notified").read_text()
