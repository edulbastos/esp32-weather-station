// Shared code of the overview and the station page. MQTT values are only ever
// inserted as text (NFR-3.2); SVG markup is built from numbers only.
"use strict";

const WS = (() => {
  const $ = (id) => document.getElementById(id);

  function el(tag, cls, text) {
    const e = document.createElement(tag);
    if (cls) e.className = cls;
    if (text != null) e.textContent = text;
    return e;
  }

  // Server clock: ages and states are computed against it, not the browser clock.
  let offset = 0;
  const now = () => Date.now() / 1000 + offset;
  function setServerTime(t) { if (t) offset = t - Date.now() / 1000; }

  const num = (x) => typeof x === "number" && isFinite(x);
  const fmt = (x, digits = 1) => (num(x) ? x.toFixed(digits) : "–");
  const signed = (x, digits = 1) => (num(x) ? (x >= 0 ? "+" : "") + x.toFixed(digits) : "–");

  function fmtAge(s) {
    if (s == null) return "never";
    s = Math.max(0, Math.round(s));
    if (s < 60) return s + " s ago";
    if (s < 3600) return Math.round(s / 60) + " min ago";
    if (s < 172800) return +(s / 3600).toFixed(s < 36000 ? 1 : 0) + " h ago";
    return Math.round(s / 86400) + " d ago";
  }

  function fmtTime(unix) {
    return new Date(unix * 1000).toLocaleString([], { dateStyle: "short", timeStyle: "medium", hour12: false });
  }

  function fmtDuration(s) {
    return s >= 86400 && s % 86400 === 0 ? s / 86400 + " d" : s >= 3600 ? +(s / 3600).toFixed(1) + " h" : s >= 60 ? Math.round(s / 60) + " min" : s + " s";
  }

  // Station FR-11.2: ICAO standard atmosphere.
  const mslFactor = (alt) => Math.pow(1 - 2.25577e-5 * alt, -5.25588);

  // Station FR-5.7: bars from the RSSI (-60 / -70 dBm, main/config.h).
  function signal(rssi) {
    if (!num(rssi)) return "";
    const level = rssi >= -60 ? 3 : rssi >= -70 ? 2 : 1;
    return "▂▄▆".slice(0, level) + " " + rssi + " dBm";
  }

  // Station FR-13.1: "↓ -1.8 hPa in 3 h, falling".
  const ARROWS = { rising: "↑", falling: "↓", steady: "→" };
  function trendText(r) {
    if (!r || r.pressure_trend == null || !num(r.pressure_trend_hpa)) return "";
    const dir = r.pressure_trend.split("_")[0];
    return (ARROWS[dir] || "") + " " + signed(r.pressure_trend_hpa) + " hPa in 3 h, " +
      r.pressure_trend.replace(/_/g, " ");
  }
  function trendArrow(r) {
    return r && r.pressure_trend ? ARROWS[r.pressure_trend.split("_")[0]] || "" : "";
  }

  // FR-4.10: weather icon from the Zambretti letter (station FR-13.2), never from
  // the text. Every letter A to Z has a group; V never occurs but is covered.
  const FORECAST_GROUPS = {
    sunny: "ABC", "partly-cloudy": "DFJ", showers: "EGHIKN",
    cloudy: "LMQT", rain: "OPRSUVWX", storm: "YZ",
  };
  const FORECAST_ICON = {};
  for (const [group, letters] of Object.entries(FORECAST_GROUPS)) {
    for (const c of letters) FORECAST_ICON[c] = group;
  }
  // Drawings on a 48 x 48 grid, built from constants only (NFR-3.2). Colors come
  // from the classes in style.css: no inline style under the CSP (FR-4.8).
  const CLOUD = "M12 34H36A6 6 0 0 0 36 22A9 9 0 0 0 18.5 20.5A7 7 0 0 0 12 34Z";
  function sun(cx, cy, r) {
    let rays = "";
    for (let i = 0; i < 8; i++) {
      const a = i * Math.PI / 4, c = Math.cos(a), s = Math.sin(a);
      const p = (k) => (cx + c * k).toFixed(1) + " " + (cy + s * k).toFixed(1);
      rays += "M" + p(r + 3) + "L" + p(r + 6.5);
    }
    return `<circle class="wx-sun" cx="${cx}" cy="${cy}" r="${r}"/><path class="wx-ray" d="${rays}"/>`;
  }
  function cloud(dx, dy, cls = "wx-cloud") {
    return `<path class="${cls}" transform="translate(${dx} ${dy})" d="${CLOUD}"/>`;
  }
  function drops(list) {
    return `<path class="wx-drop" d="${list.map(([x, y]) => `M${x} ${y}l-2 5`).join("")}"/>`;
  }
  const FORECAST_SVG = {
    sunny: sun(24, 24, 8),
    "partly-cloudy": sun(17, 16, 6) + cloud(3, 6),
    showers: sun(15, 13, 5) + cloud(3, 0) + drops([[22, 38], [30, 38]]),
    cloudy: cloud(6, -9) + cloud(-3, 3),
    rain: cloud(0, -6) + drops([[16, 33], [24, 33], [32, 33], [20, 40], [28, 40]]),
    storm: cloud(0, -8, "wx-cloud wx-dark") + '<path class="wx-bolt" d="M25 25L19 35H24L21 44L30 32H25L28 25Z"/>' +
      drops([[15, 31], [35, 31]]),
  };
  function forecastIcon(code, text, cls) {
    const group = typeof code === "string" && code.length === 1 ? FORECAST_ICON[code.toUpperCase()] : null;
    if (!group) return null;
    const svg = document.createElementNS("http://www.w3.org/2000/svg", "svg");
    svg.setAttribute("viewBox", "0 0 48 48");
    svg.setAttribute("class", "wx-icon wx-" + group + (cls ? " " + cls : ""));
    svg.setAttribute("aria-hidden", "true");
    svg.dataset.icon = group;
    svg.innerHTML = FORECAST_SVG[group];
    if (text) {
      const title = document.createElementNS("http://www.w3.org/2000/svg", "title");
      title.textContent = text;  // MQTT text: only ever as text (NFR-3.2)
      svg.prepend(title);
    }
    return svg;
  }
  // Puts the icon of the reading's forecast into a container, or empties it.
  function setForecastIcon(node, r) {
    if (!node) return;
    const icon = r && r.forecast ? forecastIcon(r.forecast_code, r.forecast) : null;
    node.replaceChildren(...(icon ? [icon] : []));
  }

  // FR-4.4: online, no data, offline.
  const STATE_LABEL = { online: "online", no_data: "no data", offline: "offline" };
  function stationState(st) {
    if (st.status === "offline") return "offline";
    const limit = 3 * (st.publish_period_s || 60) + 10;
    const recent = st.last_reading != null && now() - st.last_reading <= limit;
    if (recent) return "online";
    return st.status === "online" ? "no_data" : "offline";
  }
  function stateBadge(state) {
    const s = el("span", "state state-" + state);
    s.append(el("span", "dot"), el("span", null, STATE_LABEL[state]));
    return s;
  }

  // Sensor title: "bme280-3fa91c07 · position 0 · i2c@0x76".
  function sensorTitle(g) {
    return [g.sensor_id, g.index != null ? "position " + g.index : null, g.address].filter(Boolean).join(" · ");
  }

  // Channels of a sensor from the info message; the BME280 ones when it has not arrived yet.
  const DEFAULT_CHANNELS = [
    { id: "temperature", unit: "°C" }, { id: "humidity", unit: "%RH" }, { id: "pressure", unit: "hPa" },
  ];
  const KNOWN = { temperature: "temperature_c", humidity: "humidity_rh", pressure: "pressure_hpa" };
  const channelsOf = (g) => (g.channels && g.channels.length ? g.channels : DEFAULT_CHANNELS);
  // Value of a channel the frontend does not know: the payload field "<id>_<unit>".
  function unknownValue(reading, ch) {
    if (!reading) return null;
    const key = Object.keys(reading).find((k) => k.startsWith(ch.id + "_") && num(reading[k]));
    return key ? reading[key] : null;
  }

  // Calibration offsets of a sensor (station FR-11.1), as a tooltip; null when none.
  function calibration(g) {
    const parts = (g.channels || []).filter((c) => num(c.offset) && c.offset !== 0)
      .map((c) => c.id + " " + signed(c.offset, c.id === "pressure" ? 1 : 2) + " " + c.unit);
    return parts.length ? "Offsets: " + parts.join(", ") : null;
  }

  async function api(path) {
    const r = await fetch(path, { cache: "no-store", credentials: "same-origin" });
    if (r.status === 401) {
      location.href = "/login?next=" + encodeURIComponent(location.pathname + location.search);
      throw new Error("not logged in");
    }
    if (!r.ok) {
      const e = new Error(r.status);
      e.status = r.status;
      throw e;
    }
    return r.json();
  }

  // FR-4.3: one SSE connection; on a drop reconnect after 5 s, doubling up to
  // 60 s, and reload everything, since events may have been missed.
  function live(handlers) {
    let es = null, delay = 5000, reconnecting = false, timer = null;
    function open() {
      es = new EventSource("/api/events");
      es.addEventListener("hello", (e) => {
        delay = 5000;
        const d = JSON.parse(e.data);
        setServerTime(d.server_time);
        handlers.mqtt(d.mqtt_connected);
        if (reconnecting) {
          reconnecting = false;
          handlers.reload();
        }
      });
      for (const type of ["reading", "status", "info", "metar", "health", "history"]) {
        es.addEventListener(type, (e) => handlers.event(type, JSON.parse(e.data)));
      }
      es.addEventListener("mqtt", (e) => handlers.mqtt(JSON.parse(e.data).connected));
      es.onerror = () => {
        es.close();
        reconnecting = true;
        handlers.down();
        clearTimeout(timer);
        timer = setTimeout(async () => {
          try { await api("/api/me"); } catch (err) { /* a 401 goes to the login page */ }
          open();
        }, delay);
        delay = Math.min(delay * 2, 60000);
      };
    }
    open();
  }

  // FR-4.3: reload when the page becomes visible again and every 30 minutes.
  function keepFresh(reload) {
    document.addEventListener("visibilitychange", () => {
      if (document.visibilityState === "visible") reload();
    });
    setInterval(reload, 30 * 60 * 1000);
  }

  function showBanner(connected) {
    $("banner").classList.toggle("hidden", connected !== false);
  }

  // FR-4.2 (since v1.0.3): the value axis of a chart. Grid lines at round values, a step of
  // 1, 2 or 5 times a power of ten and at least 10^-digits, with the data
  // range widened to whole steps, so each line lies exactly at the value of
  // its label: the smallest such step that needs at most 6 intervals, and at
  // least 2 intervals.
  function niceAxis(min, max, digits) {
    const minStep = Math.pow(10, -digits);
    if (max - min < minStep) { min -= minStep / 2; max += minStep / 2; }
    let step, k0, k1;
    for (let i = 0; ; i++) {
      step = [1, 2, 5][i % 3] * Math.pow(10, Math.floor(i / 3)) * minStep;
      k0 = Math.floor(min / step + 1e-9);
      k1 = Math.ceil(max / step - 1e-9);
      if (k1 - k0 <= 6) break;
    }
    if (k1 - k0 < 2) { k0 -= 1; k1 = Math.max(k1 + 1, k0 + 2); }
    const ticks = [];
    for (let k = k0; k <= k1; k++) ticks.push(k * step);
    const decimals = Math.max(0, Math.ceil(-Math.log10(step) - 1e-9));
    return { lo: k0 * step, hi: k1 * step, ticks, decimals };
  }

  // Chart of the station page (FR-8.4 of the station): grid, axes, a line that
  // breaks after `gap` seconds. Returns the scale for the cursor.
  // FR-5.8: month starts as the labels of a long time axis, as many as fit.
  function monthTicks(t0, t1, room) {
    const first = new Date(t0 * 1000), last = new Date(t1 * 1000);
    const months = (last.getFullYear() - first.getFullYear()) * 12 + last.getMonth() - first.getMonth();
    const step = [1, 2, 3, 4, 6].find((n) => months / n <= room) || 12;
    const ticks = [];
    for (let d = new Date(first.getFullYear(), first.getMonth() + 1, 1); d / 1000 <= t1;
         d = new Date(d.getFullYear(), d.getMonth() + 1, 1)) {
      if (d.getMonth() % step === 0) ticks.push(d / 1000);
    }
    return ticks;
  }

  // pts: [time, value] or, with a band (FR-5.6), [time, value, lowest, highest].
  function drawChart(svg, pts, series, digits, gap) {
    const W = svg.clientWidth || 600, H = 170;
    const L = 46, R = 10, T = 8, B = 22;
    svg.setAttribute("viewBox", `0 0 ${W} ${H}`);
    if (pts.length < 2) {
      svg.innerHTML = `<text x="${W / 2}" y="${H / 2}" text-anchor="middle">No data yet</text>`;
      return null;
    }
    const t0 = pts[0][0], t1 = pts[pts.length - 1][0];
    const band = pts[0].length > 2;
    const ax = niceAxis(Math.min(...pts.map((p) => p[band ? 2 : 1])), Math.max(...pts.map((p) => p[band ? 3 : 1])),
                        digits);
    const vmin = ax.lo, vmax = ax.hi;
    const x = (t) => L + (t - t0) / Math.max(1, t1 - t0) * (W - L - R);
    const y = (v) => T + (vmax - v) / (vmax - vmin) * (H - T - B);

    let out = "";
    for (const v of ax.ticks) {
      const yy = y(v).toFixed(1);
      out += `<line class="grid" x1="${L}" x2="${W - R}" y1="${yy}" y2="${yy}"/>`;
      out += `<text x="${L - 6}" y="${yy}" dy="4" text-anchor="end">${v.toFixed(ax.decimals)}</text>`;
    }
    const ticks = W < 420 ? 2 : 4;
    const days = t1 - t0 > 2 * 86400, months = t1 - t0 > 100 * 86400;
    if (months) {
      for (const t of monthTicks(t0, t1, (W - L - R) / 62)) {
        if (x(t) < L + 22 || x(t) > W - R - 22) continue;  // would stick out of the chart
        const label = new Date(t * 1000).toLocaleDateString([], { month: "2-digit", year: "numeric" });
        out += `<text x="${x(t).toFixed(1)}" y="${H - 6}" text-anchor="middle">${label}</text>`;
      }
    }
    for (let i = 0; i <= ticks && !months; i++) {
      const t = t0 + (t1 - t0) * i / ticks, date = new Date(t * 1000);
      const label = days ? date.toLocaleDateString([], { day: "2-digit", month: "2-digit" })
                         : date.toLocaleTimeString([], { hour: "2-digit", minute: "2-digit", hour12: false });
      const anchor = i === 0 ? "start" : i === ticks ? "end" : "middle";
      out += `<text x="${x(t).toFixed(1)}" y="${H - 6}" text-anchor="${anchor}">${label}</text>`;
    }
    if (band) {
      // One closed area per stretch without a gap: along the highest values, back along the lowest.
      let part = [], areas = "";
      const close = () => {
        if (part.length > 1) {
          const line = (list, i) => list.map((p) => x(p[0]).toFixed(1) + "," + y(p[i]).toFixed(1)).join("L");
          areas += "M" + line(part, 3) + "L" + line(part.slice().reverse(), 2) + "Z";
        }
        part = [];
      };
      for (const p of pts) {
        if (part.length && p[0] - part[part.length - 1][0] > gap) close();
        part.push(p);
      }
      close();
      out += `<path class="band ${series}" d="${areas}"/>`;
    }
    let d = "", prev = null;
    for (const [t, v] of pts) {
      d += (prev === null || t - prev > gap ? "M" : "L") + x(t).toFixed(1) + "," + y(v).toFixed(1);
      prev = t;
    }
    out += `<path class="series ${series}" d="${d}"/>`;
    out += `<g class="cursor"></g>`;
    svg.innerHTML = out;
    return { x, y, t0, t1, W, H, L, R, T, B };
  }

  return {
    $, el, now, setServerTime, num, fmt, signed, fmtAge, fmtTime, fmtDuration, mslFactor, signal,
    trendText, trendArrow, FORECAST_ICON, forecastIcon, setForecastIcon, stationState, stateBadge, STATE_LABEL,
    sensorTitle, channelsOf, KNOWN,
    unknownValue, calibration, api, live, keepFresh, showBanner, drawChart,
  };
})();
