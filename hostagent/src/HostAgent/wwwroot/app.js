// HostAgent dashboard. Plain JS, no build step. Polls only while the tab is visible.
"use strict";

const $ = (id) => document.getElementById(id);
const fmt = (v, digits = 0, unit = "") => (v === null || v === undefined || Number.isNaN(v)) ? "–" : `${Number(v).toFixed(digits)}${unit}`;
const time = (ms) => new Date(ms).toLocaleTimeString([], { hour: "2-digit", minute: "2-digit" });
const dateTime = (ms) => new Date(ms).toLocaleString([], { month: "short", day: "numeric", hour: "2-digit", minute: "2-digit" });
const STATES = ["Streaming", "LocalGaming", "LocalUse", "Idle"];
const STATE_LABEL = { Streaming: "Streaming", LocalGaming: "Local gaming", LocalUse: "Local use", Idle: "Idle" };
const cssVar = (name) => getComputedStyle(document.documentElement).getPropertyValue(name).trim();

let rangeMinutes = 60;

async function get(path) {
  const r = await fetch(path, { cache: "no-store" });
  if (!r.ok) throw new Error(`${path}: ${r.status}`);
  return r.json();
}

function duration(ms) {
  const m = Math.round(ms / 60000);
  return m < 60 ? `${m} min` : `${Math.floor(m / 60)} h ${m % 60} min`;
}

async function refreshStatus() {
  const s = await get("/api/status");
  const pill = $("state-pill");
  pill.textContent = STATE_LABEL[s.state] ?? s.state;
  pill.style.background = cssVar(`--${s.state}`);
  $("state-detail").textContent = `${s.reason} · since ${time(Date.parse(s.since))}`;

  const x = s.sample?.sensors ?? {};
  $("cpu-w").textContent = fmt(x.cpuWatts, 0, " W");
  $("cpu-sub").textContent = x.cpuWatts == null && !s.agent.elevated
    ? "needs admin (run via the logon task)"
    : `${fmt(x.cpuLoad, 0, "%")} load · ${fmt(x.cpuTempC, 0, "°C")}`;
  $("gpu-w").textContent = fmt(x.gpuWatts, 0, " W");
  $("gpu-sub").textContent = `${fmt(x.gpuLoad, 0, "%")} load · ${fmt(x.gpuTempC, 0, "°C")}`;
  const total = (x.cpuWatts ?? 0) + (x.gpuWatts ?? 0);
  $("total-w").textContent = (x.cpuWatts == null && x.gpuWatts == null) ? "–" : `${total.toFixed(0)} W`;

  if (s.stream.active && s.stream.session) {
    const se = s.stream.session;
    $("stream").textContent = se.clientName ?? "client connected";
    $("stream-sub").textContent = `${se.appName ?? ""} · ${se.width ?? "?"}×${se.height ?? "?"}@${se.fps ?? "?"}${se.hdr ? " HDR" : ""}`;
  } else {
    $("stream").textContent = s.stream.session ? "paused (client away)" : "none";
    $("stream-sub").textContent = s.streamHostRunning ? "GameServer running" : "GameServer not running";
  }

  const self = s.sample?.self;
  // Private MB is the agent's real cost; working set also counts .NET runtime pages shared with other processes.
  $("self").textContent = self ? `${fmt(self.cpuPercent, 2, "% CPU")} · ${fmt(self.privateMb, 0, " MB")}` : "–";
  $("self-sub").textContent = `private memory · pid ${s.agent.pid}${s.agent.elevated ? " · admin" : " · not admin"}`;

  $("updated").textContent = `updated ${new Date().toLocaleTimeString()}`;
  $("footer").textContent = `Config: ${s.config.path}${s.config.error ? ` (ERROR: ${s.config.error})` : ""} · agent started ${dateTime(Date.parse(s.agent.startedAt))}`;
}

function drawChart(points) {
  const svg = $("chart");
  const W = 1000, H = 260, top = 10, bottom = 34, left = 40, band = 8;
  const plotH = H - top - bottom;
  const now = Date.now(), from = now - rangeMinutes * 60000;
  const maxW = Math.max(50, ...points.map((p) => Math.max(p.cpuW ?? 0, p.gpuW ?? 0)));
  const yMax = Math.ceil(maxW / 50) * 50;
  const xs = (t) => left + ((t - from) / (now - from)) * (W - left - 4);
  const ys = (w) => top + plotH - (w / yMax) * plotH;

  let out = "";
  for (let i = 0; i <= 4; i++) {
    const w = (yMax / 4) * i, y = ys(w);
    out += `<line class="grid" x1="${left}" x2="${W}" y1="${y}" y2="${y}"/><text class="axis" x="4" y="${y + 4}">${w}</text>`;
  }
  for (let i = 0; i <= 4; i++) {
    const t = from + ((now - from) / 4) * i;
    const label = rangeMinutes > 1440 ? new Date(t).toLocaleDateString([], { month: "short", day: "numeric" }) : time(t);
    out += `<text class="axis" x="${Math.min(xs(t), W - 40)}" y="${H - 4}">${label}</text>`;
  }

  // Break lines where samples are missing (paused sampling, PC asleep).
  const gapMs = Math.max(120000, (rangeMinutes * 60000) / 300);
  const path = (key) => {
    let d = "", prev = null;
    for (const p of points) {
      if (p[key] == null) { prev = null; continue; }
      d += `${prev && p.ts - prev < gapMs ? "L" : "M"}${xs(p.ts).toFixed(1)},${ys(p[key]).toFixed(1)}`;
      prev = p.ts;
    }
    return d;
  };
  out += `<path class="cpu" d="${path("cpuW")}"/><path class="gpu" d="${path("gpuW")}"/>`;

  // State band.
  const bandY = top + plotH + 4;
  for (let i = 0; i < points.length; i++) {
    const p = points[i], next = points[i + 1];
    const x1 = xs(p.ts), x2 = next && next.ts - p.ts < gapMs ? xs(next.ts) : x1 + 2;
    out += `<rect x="${x1}" y="${bandY}" width="${Math.max(1, x2 - x1)}" height="${band}" fill="${cssVar(`--${p.state}`)}"/>`;
  }
  svg.innerHTML = out;
}

async function refreshChart() {
  drawChart(await get(`/api/series?minutes=${rangeMinutes}`));
}

async function refreshTables() {
  const [energy, sessions, changes] = await Promise.all([
    get("/api/energy?days=14"), get("/api/sessions?limit=15"), get("/api/state-changes?limit=25"),
  ]);

  const byDay = new Map();
  for (const r of energy) {
    if (!byDay.has(r.day)) byDay.set(r.day, {});
    byDay.get(r.day)[r.state] = r.energyWh / 1000;
  }
  $("energy").querySelector("tbody").innerHTML = [...byDay.entries()].reverse().map(([day, v]) => {
    const total = STATES.reduce((a, s) => a + (v[s] ?? 0), 0);
    return `<tr><td>${day}</td>${STATES.map((s) => `<td class="num">${fmt(v[s], 2)}</td>`).join("")}<td class="num"><b>${total.toFixed(2)}</b></td></tr>`;
  }).join("") || `<tr><td colspan="6" class="muted">No data yet.</td></tr>`;

  $("sessions").querySelector("tbody").innerHTML = sessions.map((s) => `<tr>
      <td>${dateTime(s.started)}</td><td>${s.client ?? "–"}</td><td>${s.app ?? "–"}</td>
      <td>${s.width ?? "?"}×${s.height ?? "?"}@${s.fps ?? "?"}${s.hdr ? " HDR" : ""}</td>
      <td>${s.ended ? duration(s.ended - s.started) : "<b>live</b>"}</td><td class="num">${s.energyWh.toFixed(0)}</td></tr>`).join("")
    || `<tr><td colspan="6" class="muted">No sessions yet. Wire up the GameServer hooks (hostctl gameserver).</td></tr>`;

  $("changes").querySelector("tbody").innerHTML = changes.map((c) => `<tr>
      <td>${dateTime(c.ts)}</td><td class="t-${c.state}">${STATE_LABEL[c.state] ?? c.state}</td><td class="muted">${c.reason ?? ""}</td></tr>`).join("");
}

async function tick(full) {
  try {
    await refreshStatus();
    if (full) await Promise.all([refreshChart(), refreshTables()]);
  } catch (e) {
    $("updated").textContent = `agent unreachable (${e.message})`;
  }
}

document.querySelectorAll(".range button").forEach((b) => b.addEventListener("click", () => {
  document.querySelectorAll(".range button").forEach((x) => x.classList.toggle("active", x === b));
  rangeMinutes = Number(b.dataset.min);
  refreshChart();
}));

let n = 0;
tick(true);
setInterval(() => { if (!document.hidden) tick(++n % 6 === 0); }, 5000);
document.addEventListener("visibilitychange", () => { if (!document.hidden) tick(true); });
