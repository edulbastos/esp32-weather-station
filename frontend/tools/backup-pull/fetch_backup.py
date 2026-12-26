#!/usr/bin/env python3
"""Copies the newest database backup of the web frontend from the server to this PC.

Runs on a PC, not on the server, and needs only Python and ssh. The server
sends the newest file of its backup directory as a tar.gz stream; the SSH key
used for this can do nothing else there. The copy is kept only when SQLite
finds it intact, so a damaged one never replaces anything.
Setup: frontend/README.md, "Copy the backups to a PC".
"""

from __future__ import annotations

import argparse
import datetime as dt
import os
import re
import shutil
import sqlite3
import subprocess
import sys
import tarfile
import tempfile
from pathlib import Path

NAME = re.compile(r"weather-(\d{8}-\d{6})\.db")  # as written by weather_frontend/maintenance.py


class BackupError(Exception):
    pass


def fetch(host: str, directory: Path, timeout_s: int) -> str:
    """Receives the newest backup into `directory`; returns its name."""
    path = directory / "stream.tar.gz"
    try:
        with open(path, "wb") as out:
            done = subprocess.run(["ssh", "-T", "-o", "BatchMode=yes", "-o", "ConnectTimeout=20", host],
                                  stdin=subprocess.DEVNULL, stdout=out, stderr=subprocess.PIPE, timeout=timeout_s)
    except subprocess.TimeoutExpired:
        raise BackupError(f"no complete answer from {host} within {timeout_s} s") from None
    if done.returncode != 0:
        reason = done.stderr.decode("utf-8", "replace").strip() or "no reason given"
        raise BackupError(f"ssh {host} ended with {done.returncode}: {reason}")
    try:
        with tarfile.open(path, "r:gz") as tar:
            member = tar.next()
            # Only the name and the content are used, nothing is unpacked by path.
            if member is None or not member.isreg() or not NAME.fullmatch(member.name):
                raise BackupError("the server sent something other than a backup")
            with open(directory / member.name, "wb") as out:
                shutil.copyfileobj(tar.extractfile(member), out)
                out.flush()
                os.fsync(out.fileno())
            if tar.next() is not None:  # also reads to the end, which checks the CRC of the stream
                raise BackupError("the server sent more than one file")
    except (tarfile.TarError, EOFError, OSError) as e:
        raise BackupError(f"the backup did not arrive complete: {e}") from None
    return member.name


def check(path: Path) -> int:
    """Raises if the database is damaged; returns the number of readings."""
    try:
        conn = sqlite3.connect(f"{path.as_uri()}?mode=ro&immutable=1", uri=True)
        try:
            result = conn.execute("PRAGMA integrity_check").fetchone()[0]
            if result != "ok":
                raise BackupError(f"the backup is damaged: {result}")
            return conn.execute("SELECT COUNT(*) FROM readings").fetchone()[0]
        finally:
            conn.close()
    except sqlite3.Error as e:
        raise BackupError(f"the backup is damaged: {e}") from None


def copies(directory: Path) -> list[Path]:
    """The backups on this PC, oldest first."""
    return sorted(p for p in directory.iterdir() if NAME.fullmatch(p.name))


def age_days(path: Path) -> float:
    """Age by the time in the name, which is that of the server (a few hours off at most)."""
    made = dt.datetime.strptime(NAME.fullmatch(path.name).group(1), "%Y%m%d-%H%M%S")
    return (dt.datetime.now() - made).total_seconds() / 86400


def pull(host: str, directory: Path, keep: int, timeout_s: int) -> str:
    """Fetches, checks and keeps one backup; returns a line for the log."""
    with tempfile.TemporaryDirectory(prefix=".incoming-", dir=directory) as tmp:
        name = fetch(host, Path(tmp), timeout_s)
        readings = check(Path(tmp) / name)
        os.replace(Path(tmp) / name, directory / name)
    for old in copies(directory)[:-keep]:
        old.unlink()
    size = (directory / name).stat().st_size / 1e6
    return f"{directory / name}: {readings} readings, {size:.1f} MB, intact; {len(copies(directory))} copies kept"


def notify(text: str) -> None:
    """A desktop notification, where there is a desktop."""
    try:
        subprocess.run(["notify-send", "--urgency=critical", "Weather station backup", text],
                       check=False, timeout=10, stderr=subprocess.DEVNULL)
    except (OSError, subprocess.TimeoutExpired):
        pass


def main(argv: list[str] | None = None) -> int:
    p = argparse.ArgumentParser(description="Copies the newest backup of the weather frontend to this PC.")
    p.add_argument("--host", default="weather-backup", help="entry of ~/.ssh/config (default: %(default)s)")
    p.add_argument("--dir", type=Path, default=Path.home() / "weather-backup", help="default: %(default)s")
    p.add_argument("--keep", type=int, default=30, help="copies to keep (default: %(default)s)")
    p.add_argument("--warn-days", type=float, default=3,
                   help="desktop notification when the newest copy is older (default: %(default)s)")
    p.add_argument("--timeout", type=int, default=600, help="seconds for the transfer (default: %(default)s)")
    args = p.parse_args(argv)
    if args.keep < 1:
        p.error("--keep must be at least 1")
    os.umask(0o077)  # the database holds the user names and password hashes
    args.dir.mkdir(parents=True, exist_ok=True)
    status = 0
    try:
        print(pull(args.host, args.dir, args.keep, args.timeout))
    except (BackupError, OSError) as e:
        print(f"Error: {e}", file=sys.stderr)
        status = 1
    kept = copies(args.dir)
    if not kept:
        notify("No backup has been copied to this PC yet")
    elif age_days(kept[-1]) > args.warn_days:
        text = f"The newest copy on this PC is {age_days(kept[-1]):.0f} days old"
        print(f"Warning: {text}", file=sys.stderr)
        notify(text)
    return status


if __name__ == "__main__":
    sys.exit(main())
