// MTL on Windows live demo dashboard. No external dependency.
"use strict";
const $ = (id) => document.getElementById(id);
const css = (v) => getComputedStyle(document.documentElement).getPropertyValue(v).trim();
const C1 = css("--series-1"), C2 = css("--series-2");
let state = null, tilesBuilt = 0, ptpClock = null;

function fmt(v, d = 1) { return v == null || isNaN(v) ? "–" : Number(v).toLocaleString("en-US", { maximumFractionDigits: d, minimumFractionDigits: d }); }
function fmtShort(v) { if (v == null || isNaN(v)) return "–"; const a = Math.abs(v); if (a >= 1e9) return (v / 1e9).toFixed(1) + "G"; if (a >= 1e6) return (v / 1e6).toFixed(1) + "M"; if (a >= 1e4) return (v / 1e3).toFixed(0) + "k"; return Math.round(v).toString(); }
function fmtInt(v) { return v == null || isNaN(v) ? "–" : Math.round(v).toLocaleString("en-US"); }

// ------------------------------------------------------------ line chart (SVG)
function lineChart(el, series, opt = {}) {
  const w = el.clientWidth || 400, h = el.clientHeight || 92, padL = 44, padR = 44, padT = 6, padB = 16;
  let all = series.flatMap((s) => s.y.filter((v) => v != null && !isNaN(v)));
  if (opt.robust && all.length > 10) { const q = [...all].sort((a, b) => a - b); all = q.slice(Math.floor(q.length * 0.02), Math.ceil(q.length * 0.98)); }
  if (!all.length) { el.innerHTML = `<svg viewBox="0 0 ${w} ${h}"><text class="axis" x="${w / 2}" y="${h / 2}" text-anchor="middle">waiting for data…</text></svg>`; return; }
  let lo = opt.min != null ? Math.min(opt.min, ...all) : Math.min(...all), hi = Math.max(...all, opt.minMax ?? -Infinity);
  if (opt.symmetric) { const m = Math.max(Math.abs(lo), Math.abs(hi), 1); lo = -m; hi = m; }
  if (hi === lo) { hi += 1; lo -= opt.min === 0 ? 0 : 1; }
  const pad = (hi - lo) * 0.1; if (!opt.symmetric) { hi += pad; if (opt.min == null) lo -= pad; }
  const tMin = Math.min(...series.map((s) => s.t[0] ?? Infinity)), tMax = Math.max(...series.map((s) => s.t[s.t.length - 1] ?? -Infinity));
  const span = Math.max(tMax - tMin, 1);
  const X = (t) => padL + ((t - tMin) / span) * (w - padL - padR), Y = (v) => padT + (1 - (v - lo) / (hi - lo)) * (h - padT - padB);
  const ticks = [lo, (lo + hi) / 2, hi];
  let g = ticks.map((v) => `<line class="gridline" x1="${padL}" x2="${w - padR}" y1="${Y(v)}" y2="${Y(v)}"/><text class="axis" x="${padL - 6}" y="${Y(v) + 3}" text-anchor="end">${opt.tick ? opt.tick(v) : fmt(v, 0)}</text>`).join("");
  if (opt.zero && lo < 0 && hi > 0) g += `<line x1="${padL}" x2="${w - padR}" y1="${Y(0)}" y2="${Y(0)}" stroke="#555" stroke-dasharray="3 3"/>`;
  g += `<text class="axis" x="${padL}" y="${h - 3}">-${Math.round(span / 60000)} min</text><text class="axis" x="${w - padR}" y="${h - 3}" text-anchor="end">now</text>`;
  let paths = "", ends = "";
  for (const s of series) {
    let d = "", pen = false;
    const Yc = (v) => Y(Math.min(hi, Math.max(lo, v)));
    s.y.forEach((v, i) => { if (v == null || isNaN(v)) { pen = false; return; } d += `${pen ? "L" : "M"}${X(s.t[i]).toFixed(1)},${Yc(v).toFixed(1)}`; pen = true; });
    paths += `<path d="${d}" fill="none" stroke="${s.color}" stroke-width="2" stroke-linejoin="round" stroke-linecap="round"/>`;
    const li = s.y.map((v, i) => (v == null || isNaN(v) ? -1 : i)).filter((i) => i >= 0).pop();
    if (li != null) ends += `<circle cx="${X(s.t[li])}" cy="${Yc(s.y[li])}" r="4" fill="${s.color}" stroke="${css("--surface-1")}" stroke-width="2"/><text class="endlabel" x="${X(s.t[li]) + 7}" y="${Yc(s.y[li]) + 4}">${opt.tick ? opt.tick(s.y[li]) : fmt(s.y[li], 0)}</text>`;
  }
  el.innerHTML = `<svg viewBox="0 0 ${w} ${h}">${g}${paths}${ends}<line class="xh" x1="0" x2="0" y1="${padT}" y2="${h - padB}" stroke="#888" visibility="hidden"/></svg>`;
  const svg = el.firstChild, xh = svg.querySelector(".xh"), tip = $("tip");
  svg.onmousemove = (e) => {
    const r = svg.getBoundingClientRect(), x = ((e.clientX - r.left) / r.width) * w, t = tMin + ((x - padL) / (w - padL - padR)) * span;
    xh.setAttribute("x1", x); xh.setAttribute("x2", x); xh.setAttribute("visibility", "visible");
    const rows = series.map((s) => { let bi = 0, bd = Infinity; s.t.forEach((tt, i) => { const dd = Math.abs(tt - t); if (dd < bd) { bd = dd; bi = i; } }); return `<span style="color:${s.color}">■</span> ${s.name}: ${opt.tick ? opt.tick(s.y[bi]) : fmt(s.y[bi], 1)} ${opt.unit || ""}`; });
    tip.innerHTML = new Date(t).toLocaleTimeString() + "<br>" + rows.join("<br>"); tip.style.display = "block"; tip.style.left = e.clientX + 12 + "px"; tip.style.top = e.clientY + 12 + "px";
  };
  svg.onmouseleave = () => { xh.setAttribute("visibility", "hidden"); tip.style.display = "none"; };
}

// ------------------------------------------------------------ stall bars (one bar per stat dump)
function barChart(el, t, y, opt = {}) {
  const w = el.clientWidth || 400, h = el.clientHeight || 92, padL = 44, padR = 10, padT = 6, padB = 16;
  const v = y.map((x) => (x == null || isNaN(x) ? 0 : x));
  if (!v.length) { el.innerHTML = `<svg viewBox="0 0 ${w} ${h}"><text class="axis" x="${w / 2}" y="${h / 2}" text-anchor="middle">waiting for data…</text></svg>`; return; }
  const hi = Math.max(opt.min || 1, ...v), bw = Math.max(1, (w - padL - padR) / v.length - 1);
  const X = (i) => padL + i * ((w - padL - padR) / v.length), Y = (x) => padT + (1 - x / hi) * (h - padT - padB);
  let g = [0, hi / 2, hi].map((x) => `<line class="gridline" x1="${padL}" x2="${w - padR}" y1="${Y(x)}" y2="${Y(x)}"/><text class="axis" x="${padL - 6}" y="${Y(x) + 3}" text-anchor="end">${fmtShort(x)}</text>`).join("");
  g += `<text class="axis" x="${padL}" y="${h - 3}">-${Math.round(((t[t.length - 1] || 0) - (t[0] || 0)) / 60000)} min</text><text class="axis" x="${w - padR}" y="${h - 3}" text-anchor="end">now</text>`;
  const bars = v.map((x, i) => (x > 0 ? `<rect x="${X(i).toFixed(1)}" y="${Y(x).toFixed(1)}" width="${bw.toFixed(1)}" height="${(Y(0) - Y(x)).toFixed(1)}" rx="1" fill="${x >= (opt.bad || 1e9) ? "var(--critical)" : opt.color}"><title>${new Date(t[i]).toLocaleTimeString()}: ${fmtInt(x)}</title></rect>` : "")).join("");
  el.innerHTML = `<svg viewBox="0 0 ${w} ${h}">${g}${bars}</svg>`;
}
function stallStats(st, winMs = 600000) {
  if (!st || !st.hist || !st.hist.drops) return null;
  const t = st.hist.t, d = st.hist.drops, now = t[t.length - 1] || 0;
  let n = 0, worst = 0, last = null;
  d.forEach((x, i) => { if (t[i] >= now - winMs && x > 10000) { n++; worst = Math.max(worst, x); last = t[i]; } });
  return { n, worst, last, now };
}

// ------------------------------------------------------------ video wall
function buildWall(streams) {
  const wall = $("wall"); wall.innerHTML = "";
  for (const s of streams) {
    const d = document.createElement("div"); d.className = "tile"; d.id = "tile" + s.idx;
    d.innerHTML = `<img class="wait" src="/poster/${s.clip}.jpg" onerror="this.style.visibility='hidden'"><span class="badge">${s.group}:${s.udp}</span><span class="live off">waiting</span>
      <div class="ov"><span class="t">${s.title}</span><span class="m" id="m${s.idx}">–</span></div>`;
    wall.appendChild(d);
  }
  tilesBuilt = streams.length;
  fitWall();
}
function fitWall() {
  const wall = $("wall"), n = tilesBuilt; if (!n) return;
  const W = wall.clientWidth, H = wall.clientHeight, gap = 8;
  let best = 1, bestW = 0;
  for (let c = 1; c <= n; c++) {
    const r = Math.ceil(n / c), w = Math.min((W - gap * (c - 1)) / c, ((H - gap * (r - 1)) / r) * 16 / 9);
    if (w > bestW) { bestW = w; best = c; }
  }
  wall.style.gridTemplateColumns = `repeat(${best}, ${Math.floor(bestW)}px)`;
  wall.style.justifyContent = "center";
}
let tileTick = 0;
function refreshTiles() {
  if (!state || !state.self.running) return;
  tileTick++;
  for (let i = 0; i < tilesBuilt; i++) {
    const img = new Image();
    img.onload = () => { const t = $("tile" + i); if (!t) return; const cur = t.querySelector("img"); cur.src = img.src; cur.classList.remove("wait"); cur.style.visibility = "visible"; const l = t.querySelector(".live"); l.className = "live"; l.textContent = "live"; };
    img.src = `/tile/${i}.jpg?${tileTick}`;
  }
}

// ------------------------------------------------------------ state
function coreText(st) {
  const b = (st.sch || []).filter((s) => s.tasklets > 1 || s.loop > 500).sort((a, b) => b.loop - a.loop);
  if (!b.length) return "1 CPU core";
  if (b.length > 1) return `${b.length} CPU cores · lcore ${b.map((s) => s.lcore).join("+")} · round ${b.map((s) => fmt(s.loop / 1000, 2)).join(" / ")} µs`;
  return `1 CPU core · lcore ${b[0].lcore} · round ${fmt(b[0].loop / 1000, 2)} µs`;
}
function series(st, key) { return { t: st ? st.hist.t : [], y: st ? st.hist[key] : [] }; }

function render() {
  if (!state) return;
  const rx = state.self, tx = state.peer_json ? state.peer_json.self : null;
  const cfgc = state.config;
  if (tilesBuilt !== (rx.streams || []).length && rx.streams && rx.streams.length) buildWall(rx.streams);
  $("tx-host").textContent = tx ? tx.host : "offline";
  $("rx-host").textContent = rx.host;
  $("tx-rate").textContent = tx ? fmt(tx.rate_gbps, 1) : "–";
  $("rx-rate").textContent = fmt(rx.rate_gbps, 1);
  $("tx-core").textContent = tx ? coreText(tx) : "sender not reachable";
  const dmaC = Object.values(rx.dma || {}).reduce((a, d) => a + d.completed, 0);
  $("rx-core").textContent = coreText(rx) + (rx.dma_dev ? ` · DSA ${rx.dma_dev}: ${fmt(dmaC / 2 / 1e6, 1)} M copies/s` : "");
  $("streams").textContent = (rx.streams || []).length || cfgc.streams;
  const fr = cfgc.fps.includes("/") ? cfgc.fps.split("/").reduce((a, b) => a / b) : Number(cfgc.fps);
  $("streams-fmt").textContent = `× ${cfgc.height}p${fmt(fr, 2)}`;
  $("sub").textContent = `SMPTE ST 2110-20 · ${(rx.streams || []).length} × ${cfgc.width}×${cfgc.height} ${fmt(fr, 2)} fps · YCbCr 4:2:2 10-bit · PTP (SMPTE ST 2059)`;
  const sess = Object.values(rx.sessions || {});
  const frames = sess.reduce((a, s) => a + (s.frames || 0), 0);
  $("frames").textContent = `${fmtInt(frames)} frames / dump · ${fmtInt(rx.incomplete)} incomplete`;

  // PTP: the receiver is the headline; the sender is in the chart.
  const p = rx.ptp && rx.ptp.delta_avg != null ? rx.ptp : (tx && tx.ptp && tx.ptp.delta_avg != null ? tx.ptp : (rx.ptp || {}));
  const both = [tx && tx.ptp && tx.ptp.delta_avg != null ? `TX ${fmtInt(tx.ptp.delta_avg)} ns` : null, rx.ptp && rx.ptp.delta_avg != null ? `RX ${fmtInt(rx.ptp.delta_avg)} ns` : null].filter(Boolean).join(" · ");
  $("ptp-off").textContent = p.delta_avg == null ? "–" : (p.delta_avg > 0 ? "+" : "") + fmtInt(p.delta_avg);
  const pst = $("ptp-status");
  pst.className = "status " + (p.delta_avg == null ? "" : p.locked ? "good" : "warning");
  pst.textContent = p.delta_avg == null ? "no sync yet" : p.locked ? `locked · ±${fmtInt(Math.max(Math.abs(p.delta_min), Math.abs(p.delta_max)))} ns` : "acquiring";
  $("ptp-gm").textContent = (p.gm ? `GM ${p.gm}` + (p.domain ? ` · domain ${p.domain}` : "") : "") + (both ? ` · ${both}` : "");
  if (p.time_ns) ptpClock = { ns: p.time_ns, at: p.time_at, local: Date.now() };

  // Latency (receiver, mean of the sessions)
  const lat = Object.values(rx.latency || {}).filter((l) => l.frames > 0);
  const sane = lat.length && lat.every((l) => Math.abs(l.first_avg) < 1e6);
  if (!sane) { $("lat-first").textContent = "–"; $("lat-app").textContent = lat.length ? "needs PTP on the receiver" : "epoch → frame in app –"; }
  if (sane) {
    const avg = (k) => lat.reduce((a, l) => a + l[k], 0) / lat.length;
    $("lat-first").textContent = fmtInt(avg("first_avg"));
    $("lat-app").textContent = `epoch → frame in FFmpeg ${fmt(avg("app_avg") / 1000, 1)} ms (min ${fmt(Math.min(...lat.map((l) => l.app_min)) / 1000, 1)}, max ${fmt(Math.max(...lat.map((l) => l.app_max)) / 1000, 1)})`;
  }
  for (const s of rx.streams || []) {
    const se = (rx.sessions || {})[String(s.idx)], l = (rx.latency || {})[String(s.idx)], m = $("m" + s.idx);
    if (m) m.textContent = se ? `${fmt(se.fps, 2)} fps · ${fmt((se.mbps || 0) / 1000, 2)} Gb/s` + (l && Math.abs(l.first_avg) < 1e6 ? ` · ${fmtInt(l.first_avg)} µs` : "") : "–";
  }

  const rT = series(tx, "rate"), rR = series(rx, "rate");
  lineChart($("ch-rate"), [{ name: "TX", color: C1, ...rT }, { name: "RX", color: C2, ...rR }], { min: 0, unit: "Gb/s", tick: (v) => fmt(v, 0) });
  const pT = series(tx, "ptp"), pR = series(rx, "ptp");
  lineChart($("ch-ptp"), [{ name: "TX", color: C1, ...pT }, { name: "RX", color: C2, ...pR }], { symmetric: true, zero: true, robust: true, unit: "ns", tick: (v) => fmtShort(v) });
  lineChart($("ch-lat"), [{ name: "RX", color: C2, t: series(rx, "lat").t, y: series(rx, "lat").y.map((v) => (v != null && Math.abs(v) < 1e6 ? v : null)) }], { min: 0, robust: true, unit: "µs", tick: (v) => fmtShort(v) });
  barChart($("ch-stall"), rx.hist.t, rx.hist.drops || [], { color: C2, bad: 100000, min: 1000 });
  const ss = stallStats(rx);
  if (ss) $("stall-sum").textContent = `${ss.n} jumps / 10 min · worst ${fmtShort(ss.worst)} pkts`;
  lineChart($("ch-loop"), [{ name: "TX", color: C1, ...series(tx, "loop") }, { name: "RX", color: C2, ...series(rx, "loop") }], { min: 0, unit: "µs", tick: (v) => fmt(v / 1000, 1) });

  // Compliance
  const comp = state.compliance || [];
  if (comp.length) {
    $("compliance").innerHTML = comp.slice(0, 5).map((c) => {
      const cls = c.verdict === "pass" ? "good" : c.verdict === "fail" ? "critical" : "warning";
      return `<div class="row"><span class="muted">${new Date(c.time).toLocaleTimeString([], { hour: "2-digit", minute: "2-digit" })}</span>
        <span>${c.stream || ""} · ${fmtInt(c.packets)} pkts · ${fmt(c.gbps, 2)} Gb/s · loss ${fmtInt(c.lost)}${c.detail ? " · " + c.detail : ""}</span>
        <span class="status ${cls}">${c.verdict || "?"}</span></div>`;
    }).join("");
  }
  const run = rx.running ? `running since ${new Date(rx.started).toLocaleTimeString()}` : rx.phase;
  $("foot-r").textContent = `receiver: ${run}${rx.message ? " · " + rx.message : ""} · sender: ${tx ? (tx.running ? "running" : tx.phase) : "offline"}`;
  const tools = [...(rx.stall_tools || []).map((t) => `${t} on RX`), ...((tx && tx.stall_tools) || []).map((t) => `${t} on TX`)];
  const errs = [...(rx.errors || []), ...((tx && tx.errors) || [])];
  if (tools.length || rx.recoveries) {
    $("foot-l").textContent = (tools.length ? `⚠ ${tools.join(", ")}: this tool polls every CPU and stalls the MTL cores. Close it. ` : "") +
      (rx.recoveries ? `↻ watchdog restarts: ${rx.recoveries}${rx.message ? " (" + rx.message + ")" : ""}` : "");
    $("foot-l").style.color = tools.length ? "var(--warning)" : "";
    return;
  }
  $("foot-l").style.color = "";
  $("foot-l").textContent = errs.length ? "last log error: " + errs[errs.length - 1].slice(0, 160) : "FFmpeg + MTL st20p · RL pacing · multicast · one MTL scheduler core per side";
}

function tickClock() {
  if (ptpClock) {
    const ms = ptpClock.ns / 1e6 + (Date.now() - ptpClock.local);
    const d = new Date(ms);
    $("ptpclock").textContent = d.toISOString().slice(11, 23);
  }
  requestAnimationFrame(tickClock);
}

async function poll() {
  try { const r = await fetch("/api/state", { cache: "no-store" }); state = await r.json(); render(); } catch (e) { $("foot-r").textContent = "dashboard server not reachable"; }
}
$("btn-start").onclick = () => fetch("/api/start", { method: "POST" }).then(poll);
$("btn-stop").onclick = () => fetch("/api/stop", { method: "POST" }).then(poll);
// ?lite (the desktop app on the VM): no animation, slower updates. A VM has no GPU, so
// each animated frame is drawn and RDP-encoded by the CPUs that also run MTL.
const LITE = new URLSearchParams(location.search).has("lite");
if (LITE) document.documentElement.classList.add("lite");
poll(); setInterval(poll, LITE ? 2000 : 1000); setInterval(refreshTiles, LITE ? 1000 : 500);
if (LITE) setInterval(() => { if (ptpClock) $("ptpclock").textContent = new Date(ptpClock.ns / 1e6 + (Date.now() - ptpClock.local)).toISOString().slice(11, 19); }, 1000);
else requestAnimationFrame(tickClock);
window.onresize = () => { fitWall(); render(); };
