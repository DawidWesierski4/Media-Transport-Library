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

  // ---------------------------------------------------------------- pipeline
  function buildPipeline() {
    const el = document.getElementById("pipe-svg");
    const mk = [TXC, RXC, CAPC, PTPC].map((c) => `<marker id="ah-${c.slice(1)}" markerWidth="10" markerHeight="8" refX="9" refY="4" orient="auto"><polygon points="0 0,10 4,0 8" fill="${c}"/></marker>`).join("");
    const y0 = 130, h = 170, cy = y0 + h / 2;
    let s = `<defs>${mk}<clipPath id="tclip"><rect x="1434" y="${y0 + 40}" width="132" height="74" rx="6"/></clipPath>
      <clipPath id="sclip"><rect x="34" y="${y0 + 40}" width="132" height="74" rx="6"/></clipPath></defs>`;
    s += zone(10, 10, 645, 400, "SENDER · VM 123 · Windows 11", "FFmpeg + MTL from the MTL installer · E810 VFs");
    s += zone(675, 10, 250, 400, "PROXMOX HOST pve", "Intel E810 100G · SR-IOV");
    s += zone(945, 10, 645, 400, "RECEIVER · VM 124 · Windows 11", "FFmpeg + MTL · Intel DSA passed through");
    s += zone(10, 430, 1580, 200, "LAB NETWORK · VLAN 151", "PTP grandmaster, IGMP snooping switch, wire capture, EBU LIST");
    // sender
    s += node(30, y0, 140, h, "NASA 4K clips", [], "n-clips");
    s += `<image href="/poster/aurora_iss.jpg" x="34" y="${y0 + 40}" width="132" height="74" preserveAspectRatio="xMidYMid slice" clip-path="url(#sclip)"/>`;
    s += node(196, y0, 140, h, "FFmpeg TX", ["loop + split", "wrapped_avframe", "15 × mtl_st20p"], "n-fftx");
    s += node(362, y0, 150, h, "MTL TX", ["RFC 4175 convert", "rate-limit pacing"], "n-mtltx", "core");
    s += node(540, y0 - 10, 100, 84, "VF 01:00.0", [], "n-txvf0", "vf");
    s += node(540, y0 + 96, 100, 84, "VF 02:00.0", [], "n-txvf1", "vf");
    // pve
    s += node(700, y0 - 10, 200, h + 20, "E810 PF c9:00.0", ["VEB switch in the NIC", "port VLAN 151", "multicast replication"], "n-e810", "nic");
    // receiver
    s += node(960, y0 - 10, 100, 84, "VF 01:00.0", [], "n-rxvf0", "vf");
    s += node(960, y0 + 96, 100, 84, "VF 02:00.0", [], "n-rxvf1", "vf");
    s += node(1088, y0, 150, h, "MTL RX", ["15 sessions", "IGMP join"], "n-mtlrx", "core");
    s += node(1088, y0 + h + 22, 150, 76, "Intel DSA", [], "n-dsa", "dsa");
    s += node(1264, y0, 140, h, "FFmpeg RX", ["15 × mtl_st20p", "zero copy", "epoch pts"], "n-ffrx");
    s += node(1430, y0, 140, h, "Dashboard", [], "n-dash");
    s += `<image id="pipe-tile" href="" x="1434" y="${y0 + 40}" width="132" height="74" preserveAspectRatio="xMidYMid slice" clip-path="url(#tclip)"/>`;
    // lab lane
    s += node(250, 478, 260, 130, "PTP grandmaster", ["dev host ens35f0np0.151", "domain 99 · UDPv4 · 8 Sync/s"], "n-gm", "ptp");
    s += node(680, 478, 240, 130, "Switch c6-arista", ["u28 / u29 · VLAN 151", "IGMP snooping + querier"], "n-sw");
    s += node(1000, 478, 250, 130, "Wire capture", ["dev host E810 · netsniff-ng", "HW timestamps · 1 stream / 5 min"], "n-cap", "cap");
    s += node(1300, 478, 260, 130, "EBU LIST", ["ST 2110-20 / -21 analysis", "VM 101"], "n-ebu", "cap");
    // edges, data path
    s += edge("e1", `M170,${cy} L196,${cy}`, TXC, false, 2, 0.8);
    s += edge("e2", `M336,${cy} L362,${cy}`, TXC, false, 2, 0.8);
    s += edge("e3a", `M512,${cy} C525,${cy} 525,${y0 + 32} 540,${y0 + 32}`, TXC, false, 2, 0.8);
    s += edge("e3b", `M512,${cy} C525,${cy} 525,${y0 + 138} 540,${y0 + 138}`, TXC, false, 2, 0.8);
    s += edge("e4a", `M640,${y0 + 32} C670,${y0 + 32} 670,${cy - 30} 700,${cy - 30}`, TXC, false, 3, 1.0);
    s += edge("e4b", `M640,${y0 + 138} C670,${y0 + 138} 670,${cy + 30} 700,${cy + 30}`, TXC, false, 3, 1.0);
    s += edge("e5a", `M900,${cy - 30} C930,${cy - 30} 930,${y0 + 32} 960,${y0 + 32}`, RXC, false, 3, 1.0);
    s += edge("e5b", `M900,${cy + 30} C930,${cy + 30} 930,${y0 + 138} 960,${y0 + 138}`, RXC, false, 3, 1.0);
    s += edge("e6a", `M1060,${y0 + 32} C1075,${y0 + 32} 1075,${cy} 1088,${cy}`, RXC, false, 2, 0.8);
    s += edge("e6b", `M1060,${y0 + 138} C1075,${y0 + 138} 1075,${cy} 1088,${cy}`, RXC, false, 2, 0.8);
    s += edge("e7", `M1238,${cy} L1264,${cy}`, RXC, false, 2, 0.8);
    s += edge("e8", `M1404,${cy} L1430,${cy}`, RXC, false, 2, 0.8);
    s += edge("e-dsa", `M1163,${y0 + h} L1163,${y0 + h + 22}`, RXC, false, 1, 0.6);
    // wire copy and capture
    s += edge("e-up", `M800,${y0 + h + 10} L800,478`, CAPC, false, 3, 1.4);
    s += edge("e-cap", `M920,543 L1000,543`, CAPC, false, 2, 1.0);
    s += edge("e-ebu", `M1250,543 L1300,543`, CAPC, false, 2, 1.0);
    // PTP
    s += edge("e-ptp-sw", `M510,543 L680,543`, PTPC, true);
    s += edge("e-ptp-tx", `M380,478 C380,420 437,360 437,${y0 + h}`, PTPC, true);
    s += edge("e-ptp-rx", `M510,505 L560,455 L1076,455 L1076,${y0 + h - 12} L1088,${y0 + h - 12}`, PTPC, true);
    // edge labels
    s += label("l-tx", 590, y0 - 42, TXC, "pl big") + label("l-tx2", 590, y0 - 22, TXC);
    s += label("l-rx", 1010, y0 - 42, RXC, "pl big") + label("l-rx2", 1010, y0 - 22, RXC);
    s += label("l-up", 812, 352, CAPC, "pl left") + label("l-up2", 812, 368, CAPC, "pl left") + label("l-ptp-tx", 448, 410, PTPC, "pl left") + label("l-ptp-rx", 590, 447, PTPC, "pl left");
    el.innerHTML = s;
  }

  function updatePipeline(st) {
    const rx = st.self, tx = st.peer_json ? st.peer_json.self : null;
    const running = !!(rx.running || (tx && tx.running));
    document.getElementById("pipe-svg").classList.toggle("idle", !running);
    const sch = (x) => (x && x.sch ? [...x.sch].sort((a, b) => b.loop - a.loop)[0] : null);
    const port = (x, k, dir) => (x && x.ports && x.ports[k] ? x.ports[k][dir] / 1000 : null);
    const nStreams = (rx.streams || []).length;
    const count = (side, bdf) => ((side && side.streams) || []).filter((s) => s.port === bdf).length;
    const fpsAvg = (x) => { const v = Object.values((x && x.sessions) || {}).map((s) => s.fps || 0); return v.length ? v.reduce((a, b) => a + b, 0) / v.length : null; };
    set("n-clips-m", "8 clips · 120 frames"); set("n-clips-m2", "in RAM · looped");
    set("n-fftx-m", tx ? `${f1(fpsAvg(tx), 2)} fps avg` : "offline"); set("n-fftx-m2", "");
    const ts = sch(tx), rs = sch(rx);
    set("n-mtltx-m", ts ? `1 core · lcore ${ts.lcore}` : "–"); set("n-mtltx-m2", ts ? `round ${f1(ts.loop / 1000, 2)} µs` : "");
    set("n-txvf0-m", `${f1(port(tx, "0", "tx"), 1)} Gb/s`); set("n-txvf0-m2", `${count(tx, "0000:01:00.0")} streams · .21`);
    set("n-txvf1-m", `${f1(port(tx, "1", "tx"), 1)} Gb/s`); set("n-txvf1-m2", `${count(tx, "0000:02:00.0")} streams · .22`);
    const gbps = tx ? tx.rate_gbps : rx.rate_gbps;
    set("n-e810-m", `${f1((gbps * 1e9) / (PKT_BYTES * 8) / 1e6, 2)} M packets/s`); set("n-e810-m2", "VF → VF on the NIC");
    set("n-rxvf0-m", `${f1(port(rx, "0", "rx"), 1)} Gb/s`); set("n-rxvf0-m2", `${count(rx, "0000:01:00.0")} streams · .31`);
    set("n-rxvf1-m", `${f1(port(rx, "1", "rx"), 1)} Gb/s`); set("n-rxvf1-m2", `${count(rx, "0000:02:00.0")} streams · .32`);
    set("n-mtlrx-m", rs ? `1 core · lcore ${rs.lcore}` : "–"); set("n-mtlrx-m2", rs ? `round ${f1(rs.loop / 1000, 2)} µs` : "");
    const dmaC = Object.values(rx.dma || {}).reduce((a, d) => a + d.completed, 0);
    set("n-dsa-m", rx.dma_dev ? `${f1(dmaC / 2 / 1e6, 1)} M copies/s` : "off"); set("n-dsa-m2", "DMA payload copy");
    const lat = Object.values(rx.latency || {}).filter((l) => l.frames > 0 && Math.abs(l.first_avg) < 1e6);
    const la = (k) => (lat.length ? lat.reduce((a, l) => a + l[k], 0) / lat.length : null);
    set("n-ffrx-m", `${f1(fpsAvg(rx), 2)} fps avg`); set("n-ffrx-m2", la("app_avg") != null ? `in app ${f1(la("app_avg") / 1000, 1)} ms` : "");
    set("n-dash-m", `${nStreams} live tiles`); set("n-dash-m2", "480 × 270, JPEG");
    set("l-tx", tx ? `${f1(tx.rate_gbps, 1)} Gb/s` : "sender offline"); set("l-tx2", `${nStreams} × ST 2110-20 UHD · multicast`);
    set("l-rx", `${f1(rx.rate_gbps, 1)} Gb/s`); set("l-rx2", la("first_avg") != null ? `epoch → first packet ${fi(la("first_avg"))} µs` : "");
    set("l-up", "uplink 100G:"); set("l-up2", "a copy of each joined group");
    const p = (x) => (x && x.ptp && x.ptp.delta_avg != null ? `${x.ptp.delta_avg > 0 ? "+" : ""}${fi(x.ptp.delta_avg)} ns` : "–");
    set("l-ptp-tx", `PTP → TX ${p(tx)}`); set("l-ptp-rx", `PTP → RX ${p(rx)}`);
    set("n-gm-m", rx.ptp && rx.ptp.gm ? rx.ptp.gm : "–"); set("n-gm-m2", rx.ptp && rx.ptp.locked ? "both clients locked" : "");
    set("n-sw-m", "Po99 u28 ↔ u29"); set("n-sw-m2", "");
    const comp = st.compliance || [];
    const cap = comp.find((c) => !String(c.detail || "").startsWith("EBU")), ebu = comp.find((c) => String(c.detail || "").startsWith("EBU"));
    set("n-cap-m", cap ? `${cap.stream} · ${cap.verdict}` : "waiting"); set("n-cap-m2", cap ? `${fi(cap.packets)} pkts · loss ${fi(cap.lost)}` : "");
    set("n-ebu-m", ebu ? `${ebu.stream} · ${ebu.verdict}` : "waiting");
    set("n-ebu-m2", ebu ? (String(ebu.detail).match(/VRX [^ ]+/) || [""])[0] + " · " + ((String(ebu.detail).match(/Cinst max \d+/) || [""])[0]) : "");
    for (const [id, v] of [["n-cap", cap && cap.verdict], ["n-ebu", ebu && ebu.verdict]]) {
      const g = document.getElementById(id); if (g) { g.classList.toggle("good", v === "pass"); g.classList.toggle("bad", v === "fail"); }
    }
    const t = document.getElementById("pipe-tile"); if (t && running) t.setAttribute("href", `/tile/0.jpg?${Date.now()}`);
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
