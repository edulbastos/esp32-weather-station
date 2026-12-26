# Weather Station Frontend

Read-only web frontend at `https://weather.elbastos.com.br/` for the ESP32 weather stations of this repository. It subscribes to the MQTT messages of every station on the local Mosquitto broker, stores the readings in SQLite and shows them behind a login: one card per station, one card per sensor, and per station the same values and charts as the page built into the station, updated live.

Specification: [`../weather-frontend.md`](../weather-frontend.md). Releases are tagged `frontend-vX.Y.Z`.

## Layout

| Path | Content |
|------|---------|
| `weather_frontend/config.py` | Configuration file and defaults |
| `weather_frontend/db.py` | SQLite schema, migrations, queries (stations, sensor cards, chart buckets, CSV) |
| `weather_frontend/longcharts.py` | The 30-day and 1-year charts: computed on request, kept for 10 minutes |
| `weather_frontend/ingest.py` | MQTT ingestion (`info`, `status`, `data`, `metar`, `health`; station MQTT interface versions 2 and 3) |
| `weather_frontend/auth.py` | Users, sessions, login rate limit |
| `weather_frontend/events.py` | Broadcaster from the ingestion to the live event streams |
| `weather_frontend/alerts.py` | Alerts as push notifications (ntfy) |
| `weather_frontend/web.py` | Pages, API, Server-Sent Events, security headers |
| `weather_frontend/maintenance.py` | Session clean-up, retention, daily backup |
| `weather_frontend/cli.py` | `weather-frontend` command (`serve`, `user`, `import`, `backup`, `alert`) |
| `weather_frontend/pages/`, `static/` | HTML pages, style sheet, scripts (no external resources) |
| `tools/backup-pull/` | Runs on a PC: daily copy of the newest backup over SSH |
| `tests/` | `pytest` tests |
| `config.example.toml` | Example configuration with every setting and its default |
| `weather-frontend.service` | systemd unit |

## Install on the server

This guide goes from an empty server to the login page at `https://weather.elbastos.com.br/`. Run every command as root on the server, in the order given; each step ends with a check, so a problem shows up where it happens.

**What must exist already:** nginx serving `weather.elbastos.com.br` with its TLS certificate, Mosquitto on the same server with password authentication (`/etc/mosquitto/pwfile`), and `git`.

**Three accounts, not to be mixed up:**

| Account | Created in | Used for |
|---------|------------|----------|
| Linux user `weather-frontend` | step 2 | runs the service; no password, no login |
| Mosquitto account `weather-frontend` | step 4 | the service reads the station messages; its password goes only into the configuration file |
| Web user, e.g. `admin` | step 7 | you log in to the page with it; its own password, never the MQTT one |

### Step 1: Get the code

```sh
git clone https://github.com/edulbastos/esp32-weather-station.git /opt/weather-frontend/src
cd /opt/weather-frontend/src
git checkout $(git tag -l 'frontend-v*' --sort=-v:refname | head -1)     # the latest frontend release
ls frontend
```

Check: `ls frontend` lists `README.md`, `config.example.toml`, `pyproject.toml`, `requirements.txt`, `weather-frontend.service` and `weather_frontend`.

If `git clone` asks for a login (private repository), send the code from your development machine instead, in the project folder there:

```sh
git archive frontend-vX.Y.Z frontend | ssh root@<server> 'mkdir -p /opt/weather-frontend/src && tar -x -C /opt/weather-frontend/src'
```

### Step 2: Create the service user

```sh
useradd --system --home /var/lib/weather-frontend --shell /usr/sbin/nologin weather-frontend
```

Check: `id weather-frontend` shows the user. Its folder `/var/lib/weather-frontend` (the database) does not exist yet; systemd creates it in step 6.

### Step 3: Python environment and program

The frontend needs Python 3.11 or later. See what the server has:

```sh
python3 --version
```

**3.11 or later** (Debian 12, Ubuntu 24.04):

```sh
python3 -m venv /opt/weather-frontend/venv
```

**Older** (e.g. Debian 10 with 3.7): install a Python 3.12 for the frontend only with `uv`, inside `/opt/weather-frontend` (the service cannot read `/root`), without touching the Python of the system:

```sh
curl -LsSf https://astral.sh/uv/install.sh | env UV_INSTALL_DIR=/usr/local/bin INSTALLER_NO_MODIFY_PATH=1 sh
export UV_PYTHON_INSTALL_DIR=/opt/weather-frontend/python
uv python install 3.12
uv venv --seed --python 3.12 /opt/weather-frontend/venv
```

Then, in both cases, install the program into that environment:

```sh
/opt/weather-frontend/venv/bin/pip install -r /opt/weather-frontend/src/frontend/requirements.txt /opt/weather-frontend/src/frontend
/opt/weather-frontend/venv/bin/weather-frontend --version
```

Check: the last command prints `weather-frontend X.Y.Z`.

### Step 4: Mosquitto account for the service

```sh
mosquitto_passwd /etc/mosquitto/pwfile weather-frontend     # asks the password twice
systemctl reload mosquitto                                  # older Mosquitto: systemctl restart mosquitto
```

Never use `mosquitto_passwd -c`: it recreates the file and deletes every other account. The broker has no access list (an `acl_file` would restrict every account of the shared broker), so this account could publish; the frontend never does (specification FR-1.3, section 6.5).

Check that the account receives the station messages (the password is read without echo, so it stays out of the shell history):

```sh
read -rsp 'MQTT password: ' P; echo
mosquitto_sub -h 127.0.0.1 -u weather-frontend -P "$P" -t 'weather-station/#' -v -C 3 -W 10; unset P
```

It prints three messages of the stations (`info`, `data`, `status`). If it is refused although the password is right, see where Mosquitto listens: `ss -ltnp | grep 1883`. When the local listener is on `[::1]` only, use `host = "::1"` in step 5.

### Step 5: Configuration file

```sh
install -d -m 750 -o root -g weather-frontend /etc/weather-frontend
install -m 640 -o root -g weather-frontend /opt/weather-frontend/src/frontend/config.example.toml /etc/weather-frontend/config.toml
nano /etc/weather-frontend/config.toml
```

Change one line, in `[mqtt]`: `password = "CHANGE-ME"` becomes the password of step 4. Every other value is already right for this server: address `https://weather.elbastos.com.br`, port 8081 on `127.0.0.1`, database in `/var/lib/weather-frontend`, broker `127.0.0.1:1883`, account `weather-frontend`.

Check: `sudo -u weather-frontend head -1 /etc/weather-frontend/config.toml` prints the first line (the service can read the file; other users cannot).

### Step 6: Start the service

```sh
cp /opt/weather-frontend/src/frontend/weather-frontend.service /etc/systemd/system/
systemctl daemon-reload
systemctl enable --now weather-frontend
journalctl -u weather-frontend -n 20 --no-pager
curl -s http://127.0.0.1:8081/healthz; echo
```

Check: the log shows `Connected to the broker 127.0.0.1:1883 as weather-frontend`, and `curl` prints `ok`. The service starts again by itself after a failure or a reboot.

### Step 7: Create your web user

There is no default user. Create the one you will log in with (name of your choice; the password is asked twice, at least 10 characters, and should differ from the MQTT one):

```sh
sudo -u weather-frontend /opt/weather-frontend/venv/bin/weather-frontend --config /etc/weather-frontend/config.toml user add admin
```

Check: `user list` instead of `user add admin` shows the user. Without `sudo`: `runuser -u weather-frontend -- /opt/weather-frontend/venv/bin/weather-frontend ...`.

### Step 8: nginx

Add these two blocks to the `server` block of `weather.elbastos.com.br` (the one with the TLS certificate):

```nginx
location / {
    proxy_pass http://127.0.0.1:8081;
    proxy_set_header Host $host;
    proxy_set_header X-Forwarded-For $remote_addr;
    proxy_set_header X-Forwarded-Proto https;
}
location = /api/events {
    proxy_pass http://127.0.0.1:8081;
    proxy_set_header Host $host;
    proxy_set_header X-Forwarded-For $remote_addr;
    proxy_buffering off;          # live updates; without it they arrive late or in bursts
    proxy_read_timeout 1h;
}
```

```sh
nginx -t && systemctl reload nginx
curl -s -o /dev/null -w '%{http_code}\n' https://weather.elbastos.com.br/login
```

Check: `curl` prints `200`.

### Step 9: Log in

Open `https://weather.elbastos.com.br/` and log in with the web user of step 7. The overview shows one card per station that has published, with a green dot while it is online; click a station for its values and charts. New readings appear by themselves, at the publish interval of the station.

The charts start empty and fill as readings arrive, so the 1-year chart covers only the time since the first stored reading. A point of the 30-day chart is 6 hours and one of the 1-year chart a day, in the time zone `time_zone` of `config.toml` (default `America/Sao_Paulo`); the band around the line goes from the lowest to the highest reading of the point. To show the history from before the frontend, download `/history.csv` from each station's own page (on the local network) and import it:

```sh
sudo -u weather-frontend /opt/weather-frontend/venv/bin/weather-frontend --config /etc/weather-frontend/config.toml import /path/to/history-ws-xxxxxxxxxxxx.csv
```

### Step 10 (optional): Alerts on your phone

The service can send a push notification when a station has not been online for 10 minutes, when the broker is not reachable, or when a value stays beyond a limit, and another one when it is over. It uses [ntfy](https://ntfy.sh), a free notification service with an app for Android and iPhone.

1. Make a topic name that nobody can guess: `openssl rand -hex 16`. On `ntfy.sh` the name is the only protection: whoever knows it can read your alerts and send false ones. Treat it like a password.
2. Install the ntfy app on the phone and subscribe to that topic (server `ntfy.sh`). Every phone subscribed to it gets the alerts.
3. Add this at the end of `/etc/weather-frontend/config.toml`:

    ```toml
    [alerts]
    url = "https://ntfy.sh/<your topic>"

    # optional, one block per value: temperature_c, humidity_rh, pressure_msl_hpa or dew_point_c
    [[alerts.limits]]
    station = "ws-xxxxxxxxxxxx"
    value = "temperature_c"
    min = 5.0
    max = 35.0
    ```

4. Send a test notification, then restart the service:

```sh
sudo -u weather-frontend /opt/weather-frontend/venv/bin/weather-frontend --config /etc/weather-frontend/config.toml alert test
systemctl restart weather-frontend
journalctl -u weather-frontend -n 20 --no-pager | grep Alerts
```

Check: the phone shows `Test: alerts of the weather frontend work`, and the log `Alerts on: 1 limit(s), 0 station(s) ignored`.

A station that is already offline is reported 10 minutes after the restart. To leave one out, e.g. a board no longer in use, add `ignore = ["ws-xxxxxxxxxxxx"]` under `[alerts]`, before the first `[[alerts.limits]]`. The other settings are in `config.example.toml`. The alerts come from this server, so they cannot report that the server itself is down.

### Updating to a new release

```sh
cd /opt/weather-frontend/src
git fetch --tags && git checkout frontend-vX.Y.Z
/opt/weather-frontend/venv/bin/pip install -r frontend/requirements.txt ./frontend
systemctl restart weather-frontend
```

Check: the foot of the overview and of the station page shows the new version, `Weather frontend vX.Y.Z` (since v1.7.0).

The database is kept and migrated at start when a release changes it. Compare `frontend/config.example.toml` and `frontend/weather-frontend.service` with the installed copies when the release notes mention them.

**Once after updating from v1.6.1 or earlier (optional):** v1.6.2 drops an index that took about a third of the database. New readings reuse the space, but the file and its backups shrink only when the database is rewritten. This needs free disk space of about twice the database (`df -h /var/lib/weather-frontend`). The service is stopped meanwhile; the broker keeps the messages. Start v1.6.2 once before, so the index is gone:

```sh
systemctl stop weather-frontend
sudo -u weather-frontend /opt/weather-frontend/venv/bin/python -c 'import sqlite3; sqlite3.connect("/var/lib/weather-frontend/weather.db").execute("VACUUM")'
systemctl start weather-frontend
ls -lh /var/lib/weather-frontend/weather.db
```

### Copy the backups to a PC (optional)

The 7 daily backups lie on the same server as the database. `tools/backup-pull/` copies the newest one to a Linux PC once a day, so the history survives the loss of the server. The PC fetches it over SSH with a key of its own, which can do nothing on the server but send that file; the server holds no access to the PC.

**1. On the PC**, in the checkout of this repository, create the key and install the files:

```sh
ssh-keygen -t ed25519 -N "" -C weather-backup -f ~/.ssh/id_weather_backup
install -D -m 755 frontend/tools/backup-pull/fetch_backup.py ~/.local/bin/weather-fetch-backup
install -D -m 644 -t ~/.config/systemd/user frontend/tools/backup-pull/weather-backup.service frontend/tools/backup-pull/weather-backup.timer
cat ~/.ssh/id_weather_backup.pub
```

Add to `~/.ssh/config`, where `<user>` and `<server>` are your SSH login on the server:

```
Host weather-backup
    HostName <server>
    User <user>
    IdentityFile ~/.ssh/id_weather_backup
    IdentitiesOnly yes
```

**2. On the server**, as root, let `<user>` read the backups:

```sh
usermod -aG weather-frontend <user>
```

The group also lets `<user>` read `config.toml` with the broker password, so use the account of an administrator. Then add **one line** to `.ssh/authorized_keys` in the home directory of `<user>`, ending with the public key printed in step 1:

```
restrict,command="cd /var/lib/weather-frontend/backup && tar -czf - \"$(ls weather-*.db | tail -n 1)\"" ssh-ed25519 AAAA... weather-backup
```

**3. On the PC**, copy once by hand, then switch the daily copy on:

```sh
~/.local/bin/weather-fetch-backup
systemctl --user daemon-reload
systemctl --user enable --now weather-backup.timer
```

Check: the first command prints the file, its number of readings and `intact`; `systemctl --user list-timers` shows the next run, and `journalctl --user -u weather-backup` the results.

*   **When:** daily at 09:00; a day missed because the PC was off is made up for at the next login, and without a connection it is tried again every 15 minutes, up to 8 times.
*   **Where:** `~/weather-backup`, the last 30 copies, readable only by you, since they hold the user names and password hashes. Each copy is checked with SQLite before it is kept. Other values: `weather-fetch-backup --help`, set in `ExecStart` of the service.
*   **Warning:** a desktop notification appears when the newest copy is older than 3 days, whether the PC or the backup on the server is the cause.

**Restoring a copy** on the server, as root, with the file copied to `/root`:

```sh
systemctl stop weather-frontend
cd /var/lib/weather-frontend
mkdir -p old && mv weather.db* old/
install -o weather-frontend -g weather-frontend -m 640 /root/weather-YYYYMMDD-HHMMSS.db weather.db
systemctl start weather-frontend
```

Delete `old/` once the page shows the history again. The readings since the backup can be imported from the `history.csv` of the stations.

### Troubleshooting

| Symptom | Cause and fix |
|---------|---------------|
| `pip`: `Invalid requirement ... File '/opt/weather-frontend/src/frontend' does not exist` | The code is not in `/opt/weather-frontend/src` (step 1 failed or cloned elsewhere): `ls /opt/weather-frontend/src`. |
| `python3 -m venv` or `pip` fails on an old system | Python older than 3.11: use the `uv` variant of step 3. |
| Log: `Broker 127.0.0.1:1883: ... not authorised` (or similar), retrying | The `[mqtt] password` differs from step 4, or the account is missing in `/etc/mosquitto/pwfile`. Fix, then `systemctl restart weather-frontend`. |
| Log: `Broker 127.0.0.1:1883: ... Connection refused`, retrying | Mosquitto does not listen on `127.0.0.1`: `ss -ltnp \| grep 1883`; with `[::1]` only, set `host = "::1"`. |
| `healthz` prints `messages not stored` | The database cannot be written, mostly a full disk: `df -h /var/lib/weather-frontend` and `journalctl -u weather-frontend -n 50`. Readings that arrive meanwhile are lost to the frontend; import them from the station's `history.csv` afterwards. |
| `healthz` prints `broker not connected` | See the two lines above; the page still shows the stored data. |
| nginx answers `502 Bad Gateway` | The service is not running: `systemctl status weather-frontend`, `journalctl -u weather-frontend -n 50`. |
| Login: `Invalid user name or password` | No web user yet, or the MQTT account was used: create one in step 7; `user list` shows the existing ones. |
| Login: `Too many attempts, try again later` | 5 failures within 15 minutes; wait, or `systemctl restart weather-frontend` (the counter is kept in memory). |
| The page loads but values only change on reload | The `location = /api/events` block of step 8 is missing or buffered. |
| The service does not start, log: `Configuration: alerts...` | The message names the wrong setting in `[alerts]`; fix it and `systemctl restart weather-frontend`. |
| The service does not start, log: `Configuration: time_zone: ... is not a known IANA time zone` | A typing error in `time_zone`, or the server has no time zone data: `apt install tzdata`. |
| `alert test`: `not sent, the server answered 403` | The topic has access control: set `token`, or use another topic name. |
| `alert test`: `not sent, not reached: ...` | The server has no outgoing HTTPS connection to the ntfy server, or does not accept its certificate (`apt install ca-certificates`). |
| `alert test` says sent, but the phone shows nothing | The app is subscribed to another topic or server than `url`, or the phone blocks its notifications. |
| A station is missing on the overview | It has not published since the service started and has no retained message on the broker; check with the `mosquitto_sub` of step 4. |

## Commands

`weather-frontend [--config FILE] <command>`; without `--config`, `$WEATHER_FRONTEND_CONFIG` or `/etc/weather-frontend/config.toml`.

| Command | Does |
|---------|------|
| `serve` | Runs the service (used by systemd) |
| `user add <name>` | Adds a user |
| `user passwd <name>` | Changes a password and ends the user's sessions |
| `user del <name>` | Deletes a user and ends the user's sessions |
| `user list` | Users with creation time, last login and open sessions |
| `import <file>` | Imports a `history.csv` downloaded from a station; rows already stored are skipped |
| `alert test` | Sends a test notification to the topic of `[alerts]` |
| `backup` | Writes a backup now (the service writes one every day at 03:30 and keeps 7) |

`/healthz` answers `ok` while the database is readable, received messages are stored and the broker is connected, `503` with the reason otherwise; it needs no login.

## Local test

On a development machine, without nginx (section 6.6 of the specification):

```sh
cd frontend
python3 -m venv .venv
.venv/bin/pip install -r requirements-dev.txt
.venv/bin/python -m pytest                 # tests

cat > config.toml <<'EOF'
public_origin = "http://localhost:8081"
db_path = "dev.db"
backup_dir = "dev-backup"
[mqtt]
username = "weather-frontend"
password = "..."
client_id = "weather-frontend-dev"        # not the one of the service on the server
EOF
# Tunnel to the broker of the server. <server> is your SSH login (user@host); the tunnel only
# forwards TCP, and the frontend logs in to Mosquitto with [mqtt] username/password above.
# If port 1883 is taken locally (a local broker), use e.g. -L 11883:127.0.0.1:1883 and port = 11883.
ssh -N -L 1883:127.0.0.1:1883 <server> &
.venv/bin/python -m weather_frontend --config config.toml user add admin
.venv/bin/python -m weather_frontend --config config.toml serve
```

Then open `http://localhost:8081/`. `config.toml` and `*.db` are ignored by git.

### Testing with simulated stations

`tools/simulate.py` plays up to 3 stations with up to 3 sensors each, so the pages can be tried with more stations and sensors than exist as hardware. It is a test tool, not part of the frontend: the service never imports it and is never installed with it. The stations speak the MQTT interface version 3 of the station (`info`, `status` with a last will, `data/<index>`, `health`), with values from a small weather model (daily temperature cycle, humidity from a drifting dew point, pressure with fronts and the 12 h tide, and the station's tendency and Zambretti forecast).

They are kept away from the real data in two ways: the device identifiers `ws-020000000001` to `ws-020000000003` have the locally administered MAC bit, which no ESP32 has, and the topic prefix is `weather-station-sim`, which the frontend on the server does not subscribe to. A test frontend reads them with its own prefix and database:

```sh
cd frontend
# 1. a test frontend for the simulated stations (as in "Local test", with its own prefix and database)
cat > config-sim.toml <<'EOF'
public_origin = "http://localhost:8081"
db_path = "sim.db"
backup_dir = "sim-backup"
[mqtt]
username = "weather-frontend"
password = "..."
client_id = "weather-frontend-sim"
topic_prefix = "weather-station-sim"
EOF
ssh -N -L 1883:127.0.0.1:1883 <server> &        # the tunnel of "Local test", if not open yet
.venv/bin/python -m weather_frontend --config config-sim.toml user add admin
.venv/bin/python -m weather_frontend --config config-sim.toml serve &

# 2. the simulator, through the same tunnel; it asks for the password without echo
#    (or reads it from WS_SIM_PASSWORD). 3 stations, 3 sensors each, the last 7 days first:
.venv/bin/python tools/simulate.py --username <account> --stations 3 --sensors 3 --backfill-hours 168
```

Open `http://localhost:8081/`: three stations named `Sim 1` to `Sim 3`, each with three sensor cards (position 1 as a sensor in the shade, position 2 as one indoors), full charts for 1 hour, 24 hours and 7 days, and the health line in the footer. The simulator then publishes in real time every 60 s (`--period`) and a health message every 10 minutes. Ctrl+C stops it and sets the stations `offline`; started again with the same `--seed`, it shows the same kind of weather.

*   **Start the test frontend first.** The backfill sends one reading per minute for the last hour and one per 15 minutes before (enough for the charts): about 6,600 messages for 3 × 3 sensors and 7 days, at 50 per second (`--rate`), so about 2 minutes. A frontend that is not connected misses them, and a higher rate makes the broker drop what exceeds its queue for the frontend (Mosquitto keeps 100 messages per client by default).
*   **Broker account:** any account that may publish to `weather-station-sim/#`. With the access list of the broker, an account with `topic readwrite #` (e.g. the one of the frontend) works; a station account (`topic write weather-station/<device_id>/#`) does not.
*   **Without the tunnel:** `--host iot.elbastos.com.br --tls` connects to the TLS listener on port 8883 directly.
*   **Cleaning up:** `--clear` removes the retained messages of the simulated stations from the broker; `rm sim.db*` starts the test frontend afresh.
*   **Without a broker:** `--dry-run` prints the messages instead of publishing them (one line per message, the backfill and one round in real time).
*   **Never on the real prefix by accident:** with `--prefix weather-station` the simulator asks for confirmation, since the frontend on the server would keep the simulated stations and cannot delete a station.
