// Pipeline and packet-flow views of the MTL Windows demo. Reads the global `state` of app.js.
"use strict";
(() => {
  const NS = "http://www.w3.org/2000/svg";
  const TXC = "#338ced", RXC = "#e76624", CAPC = "#00a888", PTPC = "#9887ef";
  const f1 = (v, d = 1) => (v == null || isNaN(v) ? "–" : Number(v).toFixed(d));
  const fi = (v) => (v == null || isNaN(v) ? "–" : Math.round(v).toLocaleString("en-US"));
  const esc = (s) => String(s ?? "").replace(/[&<>"]/g, (c) => ({ "&": "&amp;", "<": "&lt;", ">": "&gt;", '"': "&quot;" }[c]));
  const PKT_BYTES = 1322, PKTS_PER_FRAME = 16458;

  // ---------------------------------------------------------------- helpers
  function node(x, y, w, h, title, sub, id, cls = "") {
    return `<g class="pn ${cls}" id="${id}"><rect x="${x}" y="${y}" width="${w}" height="${h}" rx="12"/>
      <text class="pn-t" x="${x + w / 2}" y="${y + 26}">${title}</text>
      ${(sub || []).map((s, i) => `<text class="pn-s" x="${x + w / 2}" y="${y + 48 + i * 17}">${s}</text>`).join("")}
      <text class="pn-m" id="${id}-m" x="${x + w / 2}" y="${y + h - 30}"></text>
      <text class="pn-m2" id="${id}-m2" x="${x + w / 2}" y="${y + h - 12}"></text></g>`;
  }
  function edge(id, d, color, dashed = false, n = 3, dur = 1.6) {
    let s = `<path class="pe${dashed ? " dashed" : ""}" id="${id}" d="${d}" stroke="${color}" marker-end="url(#ah-${color.slice(1)})"/>`;
    if (!dashed) for (let i = 0; i < n; i++)
      s += `<circle class="pk" r="${i ? 3.5 : 5}" fill="${color}"><animateMotion dur="${dur}s" begin="-${(i * dur) / n}s" repeatCount="indefinite" path="${d}"/></circle>`;
    return s;
  }
  function label(id, x, y, color, cls = "pl") { return `<text class="${cls}" id="${id}" x="${x}" y="${y}" fill="${color}"></text>`; }
  function zone(x, y, w, h, t, sub) {
    return `<rect class="pz" x="${x}" y="${y}" width="${w}" height="${h}" rx="16"/><text class="pz-t" x="${x + 18}" y="${y + 28}">${t}</text>
      <text class="pz-s" x="${x + 18}" y="${y + 46}">${sub}</text>`;
  }
  function set(id, t) { const e = document.getElementById(id); if (e && e.textContent !== t) e.textContent = t; }

  // ---------------------------------------------------------------- pipeline (MTL-MXL demo style)
  const PC = "#58a6ff", RC = "#bc8cff", GC = "#3fb950", CC = "#79c0ff";
  function pnode(x, y, w, h, cls, lines) {
    let s = `<rect class="q-node ${cls}" x="${x}" y="${y}" width="${w}" height="${h}" rx="8"/>`;
    lines.forEach(([t, c, id], i) => { s += `<text class="${c}" ${id ? `id="${id}"` : ""} x="${x + w / 2}" y="${y + 20 + i * 14}">${t}</text>`; });
    return s;
  }
  function flow(d, color, n, dur, id = "") {
    let s = `<path class="q-flow" ${id ? `id="${id}"` : ""} d="${d}" stroke="${color}" marker-end="url(#qa-${color.slice(1)})"/>`;
    for (let i = 0; i < n; i++) s += `<circle class="pk" r="${i ? 2.2 : 3}" fill="${color}"><animateMotion dur="${dur}s" begin="-${(i * dur) / n}s" repeatCount="indefinite" path="${d}"/></circle>`;
    return s;
  }
  const mono = (id, x, y, color, t = "") => `<text class="q-mono" id="${id}" x="${x}" y="${y}" fill="${color}">${t}</text>`;
  function buildPipeline() {
    const el = document.getElementById("pipe-svg");
    let s = `<defs>${[PC, RC, GC, CC].map((c) => `<marker id="qa-${c.slice(1)}" markerWidth="8" markerHeight="7" refX="7" refY="3.5" orient="auto"><polygon points="0 0,8 3.5,0 7" fill="${c}"/></marker>`).join("")}
      <clipPath id="qc1"><rect x="244" y="128" width="64" height="36" rx="3"/></clipPath><clipPath id="qc2"><rect x="318" y="128" width="64" height="36" rx="3"/></clipPath>
      <clipPath id="qc3"><rect x="556" y="226" width="68" height="26" rx="3"/></clipPath><clipPath id="qc4"><rect x="766" y="200" width="68" height="26" rx="3"/></clipPath></defs>`;
    s += `<rect class="q-zone" x="6" y="6" width="420" height="288" rx="10"/><text class="q-zt" x="216" y="26">Sender · VM 123</text>`;
    s += `<rect class="q-zone" x="474" y="6" width="420" height="288" rx="10"/><text class="q-zt" x="684" y="26">Receiver · VM 124</text>`;
    // sender: two FFmpeg TX groups (one per VF) into the one MTL TX core
    s += pnode(22, 52, 120, 76, "p", [["FFmpeg TX", "q-t"], ["VF 01:00.0 · 8 streams", "q-s pcol"], ["loop · wrapped_avframe", "q-s"], ["● ACTIVE", "q-ok", "q-ptx0"]]);
    s += pnode(22, 172, 120, 76, "r", [["FFmpeg TX", "q-t"], ["VF 02:00.0 · 7 streams", "q-s rcol"], ["loop · wrapped_avframe", "q-s"], ["● ACTIVE", "q-ok", "q-ptx1"]]);
    s += `<rect class="q-node big" id="q-mtltx" x="232" y="40" width="162" height="232" rx="10"/>`;
    s += `<text class="q-t big" x="313" y="62">MTL TX</text><text class="q-s" x="313" y="77">DPDK · ST 2110-20 · Windows</text>`;
    s += `<text class="q-g" x="313" y="92">Rate-limit pacing</text>` + mono("q-txcore", 313, 108, "#d0d8e0").replace('class="q-mono"', 'class="q-mono c"');
    s += `<image id="q-th1" href="/poster/aurora_iss.jpg" x="244" y="128" width="64" height="36" preserveAspectRatio="xMidYMid slice" clip-path="url(#qc1)"/>`;
    s += `<image id="q-th2" href="/poster/earth_iss.jpg" x="318" y="128" width="64" height="36" preserveAspectRatio="xMidYMid slice" clip-path="url(#qc2)"/>`;
    s += `<text class="q-xs" x="276" y="174">VF 01</text><text class="q-xs" x="350" y="174">VF 02</text>`;
    s += `<line x1="244" y1="186" x2="382" y2="186" class="q-div"/>`;
    s += `<text class="q-t" x="313" y="206">RFC 4175 build</text><text class="q-s" x="313" y="221">YCbCr 4:2:2 10-bit · BPM</text>`;
    s += mono("q-txfps", 313, 240, CC).replace('class="q-mono"', 'class="q-mono c big"') + mono("q-txround", 313, 258, CC).replace('class="q-mono"', 'class="q-mono c"');
    s += flow("M142,90 C185,90 190,120 232,120", PC, 2, 1.1) + flow("M142,210 C185,210 190,190 232,190", RC, 2, 1.1);
    s += mono("q-l-p", 187, 72, CC).replace('class="q-mono"', 'class="q-mono c"') + mono("q-l-r", 187, 236, CC).replace('class="q-mono"', 'class="q-mono c"');
    // the wire: E810 VF to VF
    s += flow("M394,156 L500,156", GC, 4, 1.0, "q-wire");
    s += `<circle cx="447" cy="156" r="3.2" fill="${GC}"/>`;
    s += mono("q-l-w1", 447, 116, GC, "E810 VF → VF").replace('class="q-mono"', 'class="q-mono c"');
    s += mono("q-l-w2", 447, 130, GC).replace('class="q-mono"', 'class="q-mono c"') + mono("q-l-w3", 447, 144, GC).replace('class="q-mono"', 'class="q-mono c"');
    s += mono("q-l-w4", 447, 176, CC, "VLAN 151 multicast").replace('class="q-mono"', 'class="q-mono c"') + mono("q-l-w5", 447, 190, CC, "239.151.2.1 – 15").replace('class="q-mono"', 'class="q-mono c"');
    // receiver: the one MTL RX core with DSA, then FFmpeg RX
    s += `<rect class="q-node big" id="q-mtlrx" x="500" y="40" width="180" height="232" rx="10"/>`;
    s += `<text class="q-t big" x="590" y="62">MTL RX</text><text class="q-s" x="590" y="77">15 sessions · IGMP join</text>`;
    s += `<text class="q-g" x="590" y="92">One scheduler core</text>` + mono("q-rxcore", 590, 108, "#d0d8e0").replace('class="q-mono"', 'class="q-mono c"');
    s += mono("q-rxround", 590, 124, CC).replace('class="q-mono"', 'class="q-mono c"');
    s += `<line x1="590" y1="132" x2="590" y2="160" stroke="${CC}" stroke-width="1.6" marker-end="url(#qa-${CC.slice(1)})" opacity=".8"/>`;
    s += `<circle class="pk" r="2.4" fill="${CC}"><animateMotion dur="0.9s" repeatCount="indefinite" path="M590,132 L590,160"/></circle>`;
    s += `<line x1="512" y1="170" x2="668" y2="170" class="q-div"/>`;
    s += `<text class="q-t" x="590" y="190">Intel DSA</text><text class="q-s" x="590" y="205">DMA payload copy · 0000:03:00.0</text>`;
    s += mono("q-dsa", 590, 220, CC).replace('class="q-mono"', 'class="q-mono c big"');
    s += `<image id="q-th3" href="" x="556" y="226" width="68" height="26" preserveAspectRatio="xMidYMid slice" clip-path="url(#qc3)"/>`;
    s += flow("M680,156 L750,156", GC, 2, 0.9);
    s += mono("q-l-c", 715, 146, CC, "zero copy").replace('class="q-mono"', 'class="q-mono c"');
    s += `<rect class="q-node big" id="q-ffrx" x="750" y="70" width="130" height="172" rx="10"/>`;
    s += `<text class="q-t big" x="815" y="92">FFmpeg RX</text><text class="q-s" x="815" y="107">15 × mtl_st20p inputs</text>`;
    s += `<line x1="815" y1="114" x2="815" y2="134" stroke="${CC}" stroke-width="1.6" marker-end="url(#qa-${CC.slice(1)})" opacity=".8"/>`;
    s += `<text class="q-t" x="815" y="152">Consumer</text><text class="q-s" x="815" y="166">epoch pts · 480×270 tiles</text>`;
    s += mono("q-rxfps", 815, 182, CC).replace('class="q-mono"', 'class="q-mono c"') + mono("q-e2e", 815, 196, CC).replace('class="q-mono"', 'class="q-mono c"');
    s += `<image id="q-th4" href="" x="766" y="200" width="68" height="26" preserveAspectRatio="xMidYMid slice" clip-path="url(#qc4)"/>`;
    el.innerHTML = s;
  }

  function updatePipeline(st) {
    const rx = st.self, tx = st.peer_json ? st.peer_json.self : null;
    const running = !!(rx.running || (tx && tx.running));
    document.getElementById("view-pipe").classList.toggle("idle", !running);
    const top = (x) => (x && x.sch ? [...x.sch].sort((a, b) => b.loop - a.loop)[0] : null);
    const port = (x, k, dir) => (x && x.ports && x.ports[k] ? x.ports[k][dir] / 1000 : null);
    const fps = (x) => { const v = Object.values((x && x.sessions) || {}).map((s) => s.fps || 0); return v.length ? { avg: v.reduce((a, b) => a + b, 0) / v.length, min: Math.min(...v), max: Math.max(...v) } : null; };
    const lat = Object.values(rx.latency || {}).filter((l) => l.frames > 0 && Math.abs(l.first_avg) < 1e6);
    const agg = (k, f) => (lat.length ? f(...lat.map((l) => l[k])) : null);
    const mean = (...a) => a.reduce((x, y) => x + y, 0) / a.length;
    const ts = top(tx), rs = top(rx), tf = fps(tx), rf = fps(rx);
    const gbps = tx ? tx.rate_gbps : rx.rate_gbps, mpps = (gbps * 1e9) / (PKT_BYTES * 8) / 1e6;
    const dmaC = Object.values(rx.dma || {}).reduce((a, d) => a + d.completed, 0) / 2;
    const ptpOk = (x) => x && x.ptp && x.ptp.locked;
    // svg texts
    set("q-l-p", `${f1(port(tx, "0", "tx"))} Gb/s`); set("q-l-r", `${f1(port(tx, "1", "tx"))} Gb/s`);
    set("q-txcore", ts ? `1 core · lcore ${ts.lcore}` : "–"); set("q-txfps", tf ? `${f1(tf.avg, 2)} fps` : "–"); set("q-txround", ts ? `round ${f1(ts.loop / 1000, 2)} µs` : "");
    set("q-l-w2", `${f1(gbps)} Gbps`); set("q-l-w3", `${f1(mpps, 2)} M pkt/s`);
    set("q-rxcore", rs ? `1 core · lcore ${rs.lcore}` : "–"); set("q-rxround", rs ? `round ${f1(rs.loop / 1000, 2)} µs` : "");
    set("q-dsa", rx.dma_dev ? `${f1(dmaC / 1e6, 1)} M copies/s` : "off");
    set("q-rxfps", rf ? `${f1(rf.avg, 2)} fps | ${f1(agg("app_avg", mean) / 1000, 1)} ms` : "–");
    set("q-e2e", lat.length ? `E2E epoch→pkt ${fi(agg("first_avg", mean))} µs` : "");
    for (const [id, ok] of [["q-ptx0", tx && tx.running], ["q-ptx1", tx && tx.running]]) { set(id, ok ? "● ACTIVE" : "● IDLE"); document.getElementById(id).classList.toggle("off", !ok); }
    // previews: TX = the source clip of the first stream of each VF; RX = its live tile
    const streams = rx.streams || [];
    const first = (bdf) => streams.find((x) => x.port === bdf);
    const now = Date.now();
    [["0000:01:00.0", 0], ["0000:02:00.0", 1]].forEach(([bdf, i]) => {
      const x = first(bdf); if (!x) return;
      const tx_img = document.getElementById(`p2-tx${i}`), rx_img = document.getElementById(`p2-rx${i}`);
      if (tx_img.dataset.clip !== x.clip) { tx_img.src = `/poster/${x.clip}.jpg`; tx_img.dataset.clip = x.clip; }
      set(`p2-tx${i}-t`, `#${x.idx + 1} ${x.title} · ${x.group}`);
      if (running) { const im = new Image(); im.onload = () => { rx_img.src = im.src; }; im.src = `/tile/${x.idx}.jpg?${now}`; }
      const se = (rx.sessions || {})[String(x.idx)];
      set(`p2-rx${i}-t`, `#${x.idx + 1} ${x.title}${se ? ` · ${f1(se.fps, 2)} fps` : ""}`);
    });
    if (running) { const t0 = first("0000:01:00.0"), t1 = first("0000:02:00.0");
      if (t0) document.getElementById("q-th3").setAttribute("href", `/tile/${t0.idx}.jpg?${now}`);
      if (t1) document.getElementById("q-th4").setAttribute("href", `/tile/${t1.idx}.jpg?${now}`); }
    // status dots, pill, chips
    const dot = (id, ok) => { const d = document.getElementById(id); d.className = "d " + (ok === null ? "" : ok ? "ok" : "bad"); };
    dot("p2d-tx", tx ? !!tx.running : false); dot("p2d-rx", !!rx.running); dot("p2d-ptp", ptpOk(rx) && ptpOk(tx));
    dot("p2d-dsa", rx.dma_dev ? dmaC > 0 : null);
    const comp = st.compliance || [], cap = comp.find((c) => !String(c.detail || "").startsWith("EBU")), ebu = comp.find((c) => String(c.detail || "").startsWith("EBU"));
    dot("p2d-cap", cap ? cap.verdict === "pass" : null);
    set("p2-upd", `Updated: ${new Date().toLocaleTimeString()}`);
    const pill = document.getElementById("p2-pill"), good = running && rf && rf.min > 28.5;
    pill.className = "p2-pill " + (running ? (good ? "ok" : "warn") : "off");
    const tools = [...(rx.stall_tools || []).map((t) => `${t} on RX`), ...((tx && tx.stall_tools) || []).map((t) => `${t} on TX`)];
    if (tools.length) pill.className = "p2-pill warn";
    const nb = (x) => ((x && x.sch) || []).filter((c) => c.loop > 500 || c.tasklets > 1).length;
    const tc = Math.max(1, nb(tx)), rc = Math.max(1, nb(rx));
    set("p2-std-t", `${streams.length || 15} × UHD SMPTE ST 2110-20 · ${tc} TX CORE${tc > 1 ? "S" : ""} · ${rc} RX CORE${rc > 1 ? "S" : ""}`);
    set("q-rxcore", rx.sch ? (() => { const b = (rx.sch || []).filter((c) => c.loop > 500 || c.tasklets > 1); return b.length > 1 ? `${b.length} cores · lcore ${b.map((c) => c.lcore).join("+")}` : rs ? `1 core · lcore ${rs.lcore}` : "–"; })() : "–");
    set("p2-pill-t", tools.length ? `⚠ ${tools.join(", ")} stalls the MTL cores — close it` : running ? `${streams.length} UHD streams live — ${f1(gbps)} Gb/s · ${tc} TX core / ${rc} RX cores${rx.recoveries ? ` · ↻ ${rx.recoveries}` : ""}` : "Streams stopped — press Start");
    const p = (x) => (x && x.ptp && x.ptp.delta_avg != null ? `${x.ptp.delta_avg > 0 ? "+" : ""}${fi(x.ptp.delta_avg)} ns` : "–");
    set("p2c-ptp", `GM ${rx.ptp && rx.ptp.gm ? rx.ptp.gm : "–"} · domain 99 · TX ${p(tx)} · RX ${p(rx)}`);
    set("p2c-cap", cap ? `netsniff-ng · ${cap.stream} · ${cap.verdict} · ${fi(cap.packets)} pkts · loss ${fi(cap.lost)}` : "netsniff-ng · waiting");
    set("p2c-ebu", ebu ? `${ebu.stream} · ${String(ebu.detail).replace(/^EBU LIST [^:]*: ?/, "")}` : "EBU LIST · waiting");
    set("p2c-dsa", rx.dma_dev ? `${rx.dma_dev} · ${f1(dmaC / 1e6, 1)} M copies/s · ${fi(Object.values(rx.dma || {}).reduce((a, d) => a + d.errors, 0))} errors` : "off");
    const jt = rx.hist && rx.hist.drops ? rx.hist.t : [], jd = rx.hist && rx.hist.drops ? rx.hist.drops : [];
    let jn = 0, jw = 0, jl = null; const jnow = jt[jt.length - 1] || 0;
    jd.forEach((x, i) => { if (jt[i] >= jnow - 600000 && x > 10000) { jn++; jw = Math.max(jw, x); jl = jt[i]; } });
    set("p2c-jmp", `${jn} stalls in 10 min (RX NIC drops > 10k per dump)${jn ? ` · worst ${fi(jw)} pkts · last ${Math.round((jnow - jl) / 1000)} s ago` : ""}${rx.recoveries ? ` · ↻ ${rx.recoveries} restarts` : ""}`);
    // KPI tiles
    set("p2k-tx", tx ? f1(tx.rate_gbps) : "–"); set("p2k-tx2", `VF01 ${f1(port(tx, "0", "tx"))} · VF02 ${f1(port(tx, "1", "tx"))}`);
    set("p2k-rx", f1(rx.rate_gbps)); set("p2k-rx2", `VF01 ${f1(port(rx, "0", "rx"))} · VF02 ${f1(port(rx, "1", "rx"))}`);
    set("p2k-fps", rf ? f1(rf.avg, 2) : "–"); set("p2k-fps2", rf ? `min ${f1(rf.min, 2)} / max ${f1(rf.max, 2)}` : "");
    set("p2k-lat", lat.length ? fi(agg("first_avg", mean)) : "–"); set("p2k-lat2", lat.length ? `min ${fi(agg("first_min", Math.min))} / max ${fi(agg("first_max", Math.max))} µs` : "");
    set("p2k-app", lat.length ? f1(agg("app_avg", mean) / 1000, 1) : "–"); set("p2k-app2", lat.length ? `min ${f1(agg("app_min", Math.min) / 1000, 1)} / max ${f1(agg("app_max", Math.max) / 1000, 1)} ms` : "");
    set("p2k-ptp", rx.ptp && rx.ptp.delta_avg != null ? fi(rx.ptp.delta_avg) : "–"); set("p2k-ptp2", rx.ptp && rx.ptp.delta_min != null ? `min ${fi(rx.ptp.delta_min)} / max ${fi(rx.ptp.delta_max)} ns` : "");
    set("p2k-txr", ts ? f1(ts.loop / 1000, 2) : "–"); set("p2k-txr2", ts ? `lcore ${ts.lcore} · ${ts.tasklets} tasklets` : "");
    set("p2k-rxr", rs ? f1(rs.loop / 1000, 2) : "–"); set("p2k-rxr2", rs ? `lcore ${rs.lcore} · ${streams.length} sessions` : "");
  }

  // ---------------------------------------------------------------- flows
  function updateFlows(st) {
    const rx = st.self, tx = st.peer_json ? st.peer_json.self : null;
    const streams = rx.streams || [];
    if (!streams.length) return;
    const el = document.getElementById("flow-svg");
    const W = 900, rowH = 34, top = 60, H = top + streams.length * rowH + 20;
    if (el.dataset.n !== String(streams.length)) {
      el.setAttribute("viewBox", `0 0 ${W} ${H}`); el.dataset.n = streams.length;
      const vfY = (i) => top + (i === 0 ? 0.25 : 0.75) * streams.length * rowH;
      let s = `<text class="fh" x="80" y="30">SENDER VFs</text><text class="fh" x="450" y="30">15 MULTICAST FLOWS</text><text class="fh" x="820" y="30">RECEIVER VFs</text>`;
      ["0000:01:00.0", "0000:02:00.0"].forEach((b, i) => {
        s += `<g class="fvf"><rect x="10" y="${vfY(i) - 40}" width="140" height="80" rx="10"/><text x="80" y="${vfY(i) - 12}">TX VF ${b.slice(5, 7)}:00.0</text><text class="fs" id="fv-tx${i}" x="80" y="${vfY(i) + 10}"></text><text class="fs" x="80" y="${vfY(i) + 28}">192.168.151.2${i + 1}</text></g>`;
        s += `<g class="fvf"><rect x="750" y="${vfY(i) - 40}" width="140" height="80" rx="10"/><text x="820" y="${vfY(i) - 12}">RX VF ${b.slice(5, 7)}:00.0</text><text class="fs" id="fv-rx${i}" x="820" y="${vfY(i) + 10}"></text><text class="fs" x="820" y="${vfY(i) + 28}">192.168.151.3${i + 1}</text></g>`;
      });
      streams.forEach((x, k) => {
        const y = top + k * rowH + rowH / 2, vi = x.port === "0000:02:00.0" ? 1 : 0, c = vi ? RXC : TXC;
        const a = `M150,${vfY(vi)} C230,${vfY(vi)} 240,${y} 300,${y}`, b = `M600,${y} C660,${y} 670,${vfY(vi)} 750,${vfY(vi)}`;
        s += `<path class="fl" d="${a}" stroke="${c}"/><path class="fl" d="${b}" stroke="${c}"/>`;
        s += `<rect class="flane" x="300" y="${y - 12}" width="300" height="24" rx="12" stroke="${c}"/>`;
        s += `<text class="fn" x="312" y="${y + 5}">#${k + 1}</text><text class="fg" x="345" y="${y + 5}">${x.group}:${x.udp}</text>`;
        s += `<text class="fr" id="fr-${k}" x="590" y="${y + 5}"></text>`;
        s += `<circle class="pk" r="4" fill="${c}"><animateMotion dur="2.4s" begin="-${(k % 5) * 0.45}s" repeatCount="indefinite" path="${a} L600,${y} ${b.replace(/^M600,[0-9.]+ /, "")}"/></circle>`;
      });
      el.innerHTML = s;
    }
    const port = (x, k, dir) => (x && x.ports && x.ports[k] ? x.ports[k][dir] / 1000 : null);
    set("fv-tx0", `${f1(port(tx, "0", "tx"))} Gb/s`); set("fv-tx1", `${f1(port(tx, "1", "tx"))} Gb/s`);
    set("fv-rx0", `${f1(port(rx, "0", "rx"))} Gb/s`); set("fv-rx1", `${f1(port(rx, "1", "rx"))} Gb/s`);
    el.classList.toggle("idle", !rx.running);
    // table
    const rows = streams.map((x, k) => {
      const ts = tx && tx.sessions ? tx.sessions[String(k)] : null, rs = rx.sessions ? rx.sessions[String(k)] : null;
      const l = rx.latency ? rx.latency[String(k)] : null;
      set(`fr-${k}`, rs ? `${f1((rs.mbps || 0) / 1000, 2)} Gb/s` : "");
      const ok = rs && rs.fps > 28.5 && ts && ts.fps > 28.5;
      return `<tr><td>${k + 1}</td><td class="tl">${esc(x.title)}</td><td>${x.group}:${x.udp}</td><td>${x.port.slice(5, 7)} → ${x.port.slice(5, 7)}</td>
        <td>${ts ? f1(ts.fps, 2) : "–"}</td><td>${rs ? f1(rs.fps, 2) : "–"}</td><td>${rs ? f1((rs.mbps || 0) / 1000, 2) : "–"}</td>
        <td>${l && Math.abs(l.first_avg) < 1e6 ? fi(l.first_avg) : "–"}</td><td><span class="status ${ok ? "good" : "warning"}">${ok ? "ok" : "low"}</span></td></tr>`;
    }).join("");
    document.getElementById("flow-rows").innerHTML = rows;
    const gbps = tx ? tx.rate_gbps : rx.rate_gbps, pps = (gbps * 1e9) / (PKT_BYTES * 8);
    set("pa-total", `${fi(pps / 1e6 * 100) / 100} M packets/s in total · ${fi(pps / streams.length / 1000)} k per stream · ${fi(PKTS_PER_FRAME)} packets per frame`);
  }

  // ---------------------------------------------------------------- tabs
  const views = ["wall", "pipe", "flows"];
  let cur = "wall", auto = null;
  function show(v) {
    cur = v;
    for (const n of views) { document.getElementById(`view-${n}`).hidden = n !== v; document.querySelector(`.tabs [data-view="${n}"]`).classList.toggle("on", n === v); }
    document.body.classList.toggle("in-pipe", v === "pipe");
    if (v === "wall" && window.fitWall) window.fitWall();
    tick();
  }
  document.querySelectorAll(".tabs [data-view]").forEach((b) => (b.onclick = () => { stopAuto(); show(b.dataset.view); }));
  function stopAuto() { if (auto) { clearInterval(auto); auto = null; document.getElementById("tab-auto").classList.remove("on"); } }
  document.getElementById("tab-auto").onclick = () => {
    if (auto) return stopAuto();
    document.getElementById("tab-auto").classList.add("on");
    auto = setInterval(() => show(views[(views.indexOf(cur) + 1) % views.length]), 20000);
  };
  if (new URLSearchParams(location.search).has("auto")) document.getElementById("tab-auto").click();
  if (location.hash.slice(1) && views.includes(location.hash.slice(1))) show(location.hash.slice(1));

  function tick() {
    if (typeof state === "undefined" || !state) return;
    try { if (cur === "pipe") updatePipeline(state); else if (cur === "flows") updateFlows(state); } catch (e) { console.error(e); }
  }
  buildPipeline();
  setInterval(tick, 1000);
})();
