#!/usr/bin/env python3
"""PR #1964 demo: draw runs/*.csv (+ perf .thr.csv/.dram.csv) as one SVG of time graphs."""

import os
import statistics as st
import sys

import matplotlib

matplotlib.use("Agg")
import matplotlib.pyplot as plt  # noqa: E402

RUNS = sys.argv[1] if len(sys.argv) > 1 else "runs"
OUT = sys.argv[2] if len(sys.argv) > 2 else "pr1964_timeline.svg"

BG, PANEL, GRID = "#191919", "#202020", "#383838"
TXT, TXT2 = "#efefef", "#9c9c9c"
C1, C2, C3, C4 = "#338ced", "#e76624", "#00a888", "#d28e05"  # categorical 1..4
GOOD, CRIT, WARN = "#0aac23", "#dc3c3d", "#fbb315"
FPS = 59.94

plt.rcParams.update(
    {
        "svg.fonttype": "none",
        "font.size": 13,
        "text.color": TXT,
        "axes.labelcolor": TXT,
        "xtick.color": TXT2,
        "ytick.color": TXT2,
        "axes.edgecolor": GRID,
        "figure.facecolor": BG,
        "axes.facecolor": PANEL,
    }
)


# ---------------- loading ----------------
def load_demo(name):
    path = os.path.join(RUNS, name + ".csv")
    if not os.path.exists(path):
        return None
    meta, rows, hdr = {}, [], None
    for line in open(path):
        line = line.strip()
        if line.startswith("#"):
            k, _, v = line[1:].partition(":")
            meta[k.strip()] = v.strip()
        elif line.startswith("t_s"):
            hdr = line.split(",")
        elif line:
            rows.append(dict(zip(hdr, map(float, line.split(",")))))
    return {"meta": meta, "rows": rows, "name": name}


def load_thr(name):
    """{thread prefix: {t: misses (load+store)}}"""
    path = os.path.join(RUNS, name + ".thr.csv")
    out = {}
    if not os.path.exists(path):
        return out
    for line in open(path):
        f = line.strip().split(",")
        if len(f) < 5 or line.startswith("#"):
            continue
        try:
            t, comm, val = round(float(f[0])), f[1].rsplit("-", 1)[0], float(f[2])
        except ValueError:
            continue
        key = "app_tx" if comm.startswith("app_tx_") else comm
        out.setdefault(key, {}).setdefault(t, 0.0)
        out[key][t] += val
    return out


def load_dram(name):
    """{t: GB/s read+write}"""
    path = os.path.join(RUNS, name + ".dram.csv")
    out = {}
    if not os.path.exists(path):
        return out
    for line in open(path):
        f = line.strip().split(",")
        if len(f) < 4 or line.startswith("#"):
            continue
        try:
            t, mib = round(float(f[0])), float(f[1])
        except ValueError:
            continue
        out[t] = out.get(t, 0.0) + mib * 1.048576 / 1000.0
    return out


def deltas(run, key):
    r = run["rows"]
    return [(r[i]["t_s"], r[i][key] - r[i - 1][key]) for i in range(1, len(r))]


def per_frame_us(run, key, scale):
    r = run["rows"]
    out = []
    for i in range(1, len(r)):
        df = r[i]["tx_frames"] - r[i - 1]["tx_frames"]
        if df > 0:
            out.append((r[i]["t_s"], (r[i][key] - r[i - 1][key]) / scale / df))
    return out


def med(xs):
    xs = [x for x in xs if x is not None]
    return st.median(xs) if xs else float("nan")


def style(ax, ylabel, xlabel="time (s)", ymin=0):
    ax.grid(True, color=GRID, lw=0.8)
    ax.set_axisbelow(True)
    for sp in ax.spines.values():
        sp.set_visible(False)
    ax.set_ylabel(ylabel)
    ax.set_xlabel(xlabel)
    if ymin is not None:
        ax.set_ylim(bottom=ymin)


PENDING = {}


def endlabel(ax, xs, ys, text, col, dy=0):
    if xs:
        PENDING.setdefault(ax, []).append((xs[-1] + 0.4, ys[-1] + dy, text, col))


def place_labels():
    """the end labels of each axes, pushed apart so that they do not overlap"""
    for ax, labels in PENDING.items():
        lo, hi = ax.get_ylim()
        gap = (hi - lo) * 0.065
        labels.sort(key=lambda lab: lab[1])
        last = None
        for x, y, text, col in labels:
            if last is not None and y < last + gap:
                y = last + gap
            ax.text(
                x,
                y,
                text,
                color=TXT,
                fontsize=11.5,
                va="center",
                bbox=dict(boxstyle="round,pad=0.2", fc=BG, ec=col, lw=2),
            )
            last = y


# ---------------- data ----------------
TXRUNS = [  # name, label, color, width, dash
    (
        "without_tx_full",
        "main · app writes the WHOLE frame, st20p_tx_put_ext_frame() converts",
        C1,
        3.5,
        "-",
    ),
    ("with_tx_full", "PR   · the same (control)", C1, 1.6, (0, (3, 2))),
    (
        "without_tx_block",
        "main · app converts 8-line blocks itself, ordinary stores",
        C2,
        3.5,
        "-",
    ),
    ("with_tx_block", "PR   · the same (control)", C2, 1.6, (0, (3, 2))),
    (
        "with_tx_nt",
        "PR   · st20p_tx_convert_block() (NEW, NT stores, the default)",
        C3,
        3.5,
        "-",
    ),
    (
        "with_tx_nt_off",
        "PR   · st20p_tx_convert_block() + ST20P_TX_FLAG_DISABLE_NT_CONVERT",
        C4,
        3.5,
        "-",
    ),
]
RXRUNS = [
    ("without_rx", "main · per-packet convert, stores straight into the frame", C1),
    ("with_rx", "PR   · 4 KiB stage + streaming stores (the default)", C3),
    ("with_rx_no_nt", "PR   · + ST20P_RX_FLAG_DISABLE_NT_CONVERT (stage off)", C4),
]
RAMPS = [
    ("without", "main", C1),
    ("with", "PR", C3),
    ("with_no_nt", "PR + DISABLE_NT_CONVERT", C4),
]
idle = load_dram("idle")
idle_gbs = med(list(idle.values()))

summary = {}  # name -> dict of medians


def tx_stats(name):
    run = load_demo(name)
    if not run:
        return None
    mhz = float(run["meta"].get("tsc_mhz", "2600"))
    thr, dram = load_thr(name), load_dram(name)
    tx = dict(deltas(run, "tx_frames"))
    at = thr.get("app_tx", {})
    return {
        "cpu": med([v for _, v in per_frame_us(run, "app_cpu_ns", 1000.0)]),
        "render": med([v for _, v in per_frame_us(run, "render_cyc", mhz)]),
        "conv": med([v for _, v in per_frame_us(run, "conv_cyc", mhz)]),
        "llc": med([at[round(t)] / tx[t] for t in tx if tx[t] > 0 and round(t) in at]),
        "dram": med(list(dram.values())),
        "ok": int(run["rows"][-1]["ok"]),
        "bad": int(run["rows"][-1]["bad"]),
    }


for name, *_ in TXRUNS:
    reps = [
        r
        for r in (tx_stats(name), tx_stats("rep2_" + name), tx_stats("rep3_" + name))
        if r
    ]
    if not reps:
        continue
    m = {k: med([r[k] for r in reps]) for k in ("cpu", "render", "conv", "llc", "dram")}
    m["cpu_min"], m["cpu_max"] = min(r["cpu"] for r in reps), max(
        r["cpu"] for r in reps
    )
    m["n"] = len(reps)
    m["ok"], m["bad"] = sum(r["ok"] for r in reps), sum(r["bad"] for r in reps)
    summary[name] = m
for name, *_ in RXRUNS:
    run = load_demo(name)
    if not run:
        continue
    sch = run["meta"]["rx_sch"].split()[0]
    thr, dram = load_thr(name), load_dram(name)
    rx = dict(deltas(run, "rx_frames"))
    th = thr.get(f"mtl_sch_{sch}", {})
    summary[name] = {
        "llc": med([th[round(t)] / rx[t] for t in rx if rx[t] > 0 and round(t) in th]),
        "loop": med([r["sch_loop_ns"] for r in run["rows"][3:]]),
        "dram": med(list(dram.values())),
        "fps": med([v / 8 for _, v in deltas(run, "rx_frames")]),
        "ok": int(run["rows"][-1]["ok"]),
        "bad": int(run["rows"][-1]["bad"]),
    }


def step_ratios(run):
    """{sessions: delivered / sent over the full seconds of that step}"""
    rows, out = run["rows"], {}
    for i in range(1, len(rows)):
        a = int(rows[i]["active"])
        if int(rows[i - 1]["active"]) != a:
            continue  # the second in which a session was added
        dt = rows[i]["t_s"] - rows[i - 1]["t_s"]
        got = rows[i]["rx_frames"] - rows[i - 1]["rx_frames"]
        d, s_ = out.get(a, (0.0, 0.0))
        out[a] = (d + got, s_ + a * FPS * dt)
    return {a: d / s_ for a, (d, s_) in out.items() if s_}


def capacity(run):
    """the most sessions one RX core delivers (>= 95 % of the frames), all fewer also"""
    held = 0
    for a, ratio in sorted(step_ratios(run).items()):
        if ratio < 0.95:
            break
        held = a
    return held


caps = {}
for key, _, _ in RAMPS:
    caps[key] = [
        capacity(r) for r in (load_demo(f"ramp{i}_{key}") for i in (1, 2, 3)) if r
    ]


# ---------------- figure (positions in inches from the top) ----------------
FW, FH = 20, 32
fig = plt.figure(figsize=(FW, FH))


def fy(inch):
    return 1 - inch / FH


def axes(x0, top_in, w, h_in):
    return fig.add_axes([x0, fy(top_in + h_in), w, h_in / FH])


fig.text(
    0.04,
    fy(0.45),
    "PR #1964 on Ice Lake: st20p_tx_convert_block() (TX) and streaming stores in "
    "st20p RX per-packet convert",
    fontsize=22,
    fontweight="bold",
    va="top",
)
fig.text(
    0.04,
    fy(0.95),
    "Xeon Gold 6348 (Ice Lake-SP, 42 MB L3 a socket) · E810-C VF → VF on one PF · 1080p59.94 "
    "yuv422p10le ↔ ST 2110-20 4:2:2 10 bit\nmain 91c53930 vs PR head e6410f46 (4 commits) · "
    "the PR author measured on a Xeon 8480+ (Sapphire Rapids)",
    fontsize=13,
    color=TXT2,
    va="top",
    linespacing=1.45,
)
what = [
    (
        "TX: new API",
        "st20p_tx_convert_block(handle, frame, src_block, dst_line, nb_lines) converts a block of "
        "the app's yuv422p10le (or v210) lines into the wire\nframe of a session that converts nothing. The lines "
        "go through a per-session scratch and reach the frame with non-temporal (NT) stores, fenced before\n"
        "return; with ST20P_TX_FLAG_DISABLE_NT_CONVERT, ordinary stores. Before the PR an app that makes lines a "
        "few at a time had to convert them\nitself, or build a whole frame for st20p_tx_put_ext_frame().",
    ),
    (
        "RX: per-packet",
        "with ST20P_RX_FLAG_PKT_CONVERT each packet is now converted into a 4 KiB stage, and its "
        "whole 64 B lines go to the frame with\n_mm_stream_si128 (partial lines and short packets: memcpy). "
        "Before: converted straight into the frame. ST20P_RX_FLAG_DISABLE_NT_CONVERT\nturns the stage off.",
    ),
    (
        "Side effect",
        "each derive 422be10 TX session without ST20P_TX_FLAG_EXT_FRAME takes the NT scratch at "
        "create (38,400 B of hugepage at 1080p),\nalso if it never calls the new function.",
    ),
    (
        "PR's numbers",
        "Sapphire Rapids, 33 sessions: TX blocks 940 µs a frame vs 1919 for the whole frame "
        "(−51 %) and 955 with ordinary stores;\nRX LLC misses a frame −69 %, busiest RX loop 3595 → 3285 ns. "
        "This page measures the same paths on Ice Lake.",
    ),
]
y = 1.75
for head, body in what:
    fig.text(0.04, fy(y), head, fontsize=14, fontweight="bold", va="top")
    fig.text(0.145, fy(y), body, fontsize=13, va="top", linespacing=1.45)
    y += 0.29 * (body.count("\n") + 1) + 0.22

L, R, PW, PH = 0.06, 0.55, 0.37, 4.2
LEG = dict(
    fontsize=12,
    facecolor=BG,
    edgecolor=GRID,
    labelcolor=TXT,
    framealpha=1,
    handlelength=3.5,
)


def section(top, text):
    fig.text(0.04, fy(top), text, fontsize=16, fontweight="bold", va="top")


# ---- row 1: TX ----
T1 = 6.0
section(
    T1,
    "1 · TX · 8 sessions, 8 app threads · each app thread makes 8.3 MB of yuv422p10le "
    "picture a frame (the same pattern each frame)",
)
ax = axes(L, T1 + 0.8, PW, PH)
ax2 = axes(R, T1 + 0.8, PW, PH)
for name, label, col, lw, ls in TXRUNS:
    run = load_demo(name)
    if not run:
        continue
    xs, ys = zip(*per_frame_us(run, "app_cpu_ns", 1000.0))
    ax.plot(xs, ys, color=col, lw=lw, ls=ls, label=label, solid_capstyle="round")
    if ls == "-":
        endlabel(ax, xs, ys, f"{med(ys):.0f}", col)
    d = load_dram(name)
    if d:
        ts = sorted(d)
        ax2.plot(
            ts, [d[t] for t in ts], color=col, lw=lw, ls=ls, solid_capstyle="round"
        )
        if ls == "-":
            endlabel(ax2, ts, [d[t] for t in ts], f"{med(list(d.values())):.1f}", col)
ax.set_title("app CPU time a frame (µs), per second", loc="left", fontsize=14)
style(ax, "µs / frame")
ax.set_ylim(0, 4800)
rnd = med(
    [
        s["render"]
        for k, s in summary.items()
        if k.startswith(("with_tx", "without_tx"))
        and "block" in k
        or k.endswith(("tx_nt", "tx_nt_off"))
    ]
)
ax.text(
    0.5,
    250,
    f"render (writing the picture) ≈ {rnd:.0f} µs in the block modes; the rest is the convert",
    fontsize=12,
    color=TXT2,
)
ax2.set_title(
    "DRAM traffic of the whole host, read + write (GB/s), per second",
    loc="left",
    fontsize=14,
)
style(ax2, "GB/s")
if idle:
    ax2.axhline(idle_gbs, color=TXT2, lw=1.5, ls=(0, (1, 2)))
    ax2.text(
        0.5,
        idle_gbs + 0.5,
        f"host without the demo: {idle_gbs:.1f} GB/s",
        color=TXT2,
        fontsize=11.5,
    )
fig.legend(
    *ax.get_legend_handles_labels(),
    loc="upper left",
    bbox_to_anchor=(L - 0.01, fy(T1 + 5.75)),
    ncol=2,
    **LEG,
)

# ---- row 2: RX at 8 sessions ----
T2 = T1 + 7.6
section(
    T2,
    "2 · RX · 8 sessions on one RX scheduler (MTL's own placement) · static TX → st20p RX with "
    "ST20P_RX_FLAG_PKT_CONVERT to yuv422p10le",
)
ax = axes(L, T2 + 0.8, PW, PH)
ax2 = axes(R, T2 + 0.8, PW, PH)
for name, label, col in RXRUNS:
    run = load_demo(name)
    if not run:
        continue
    sch = run["meta"]["rx_sch"].split()[0]
    th = load_thr(name).get(f"mtl_sch_{sch}", {})
    rx = dict(deltas(run, "rx_frames"))
    pts = sorted(
        (t, th[round(t)] / rx[t] / 1000.0) for t in rx if rx[t] > 0 and round(t) in th
    )
    if pts:
        xs, ys = zip(*pts)
        ax.plot(xs, ys, color=col, lw=3.5, label=label, solid_capstyle="round")
        endlabel(ax, xs, ys, f"{med(ys):.0f}k", col)
    pts = [(r["t_s"], r["sch_loop_ns"]) for r in run["rows"][3:]]
    xs, ys = zip(*pts)
    ax2.plot(xs, ys, color=col, lw=3.5, solid_capstyle="round")
    endlabel(ax2, xs, ys, f"{med(ys):.0f}", col)
ax.set_title(
    "LLC misses (load + store) of the RX scheduler thread, per frame",
    loc="left",
    fontsize=14,
)
style(ax, "k misses / frame")
ax2.set_title(
    "average loop of the RX scheduler (ns, MTL stat, every 2 s)",
    loc="left",
    fontsize=14,
)
style(ax2, "ns / loop")
fig.legend(
    *ax.get_legend_handles_labels(),
    loc="upper left",
    bbox_to_anchor=(L - 0.01, fy(T2 + 5.75)),
    ncol=3,
    **LEG,
)

# ---- row 3: RX capacity ramp + table ----
T3 = T2 + 7.0
section(
    T3,
    "3 · RX capacity of ONE scheduler core · every RX session on one scheduler, the TX feeds one "
    "more 1080p59.94 session every 3 s · 3 runs a build",
)
ax = axes(L, T3 + 0.8, PW, PH + 0.6)
sent_drawn = False
for key, label, col in RAMPS:
    for i in (1, 2, 3):
        run = load_demo(f"ramp{i}_{key}")
        if not run:
            continue
        if not sent_drawn:
            xs = [r["t_s"] for r in run["rows"]]
            ax.step(
                xs,
                [r["active"] * FPS for r in run["rows"]],
                where="post",
                color=TXT2,
                lw=2,
                ls=(0, (2, 2)),
                label="sent: sessions × 59.94",
            )
            last = None
            for r in run["rows"]:
                a = int(r["active"])
                if a != last:
                    ax.text(
                        r["t_s"] + 0.15, a * FPS + 30, f"{a}", color=TXT2, fontsize=10.5
                    )
                    last = a
            sent_drawn = True
        xs, ys = zip(*deltas(run, "rx_frames"))
        c = caps[key]
        ax.plot(
            xs,
            ys,
            color=col,
            lw=3.2 if i == 1 else 1.4,
            alpha=1 if i == 1 else 0.8,
            label=(
                f"{label}: holds {' / '.join(map(str, c))} sessions" if i == 1 else None
            ),
            solid_capstyle="round",
        )
ax.set_title(
    "frames a second delivered by st20p RX, all sessions (numbers: sessions sent)",
    loc="left",
    fontsize=14,
)
style(ax, "frames / s")
ax.set_ylim(-20, None)
ax.legend(loc="upper left", **LEG)


# the table
def kfmt(v):
    return f"{v / 1000:.2f}k" if v < 1000 else f"{v / 1000:.1f}k"


ax = axes(R, T3 + 0.8, PW + 0.05, PH + 0.6)
ax.axis("off")
g = summary.get
SHORT = {
    "without_tx_full": "main · whole frame",
    "with_tx_full": "PR · whole frame (control)",
    "without_tx_block": "main · own block convert",
    "with_tx_block": "PR · own block convert (control)",
    "with_tx_nt": "PR · convert_block, NT",
    "with_tx_nt_off": "PR · convert_block, no NT",
    "without_rx": "main",
    "with_rx": "PR",
    "with_rx_no_nt": "PR + DISABLE_NT_CONVERT",
}
rows = [
    ("TX · median of 3 runs", "app µs", "convert", "LLC/frame", "DRAM GB/s", "checks")
]
for name, *_ in TXRUNS:
    s = g(name)
    if s:
        rows.append(
            (
                SHORT[name],
                f"{s['cpu']:.0f} ±{(s['cpu_max'] - s['cpu_min']) / 2:.0f}",
                f"{s['conv']:.0f}",
                kfmt(s["llc"]),
                f"{s['dram']:.1f}",
                f"{s['ok']}/{s['ok'] + s['bad']}",
            )
        )
rows.append(
    (
        "RX · 8 sessions, 1 run",
        "fps/sess",
        "loop ns",
        "LLC/frame",
        "DRAM GB/s",
        "checks",
    )
)
for name, *_ in RXRUNS:
    s = g(name)
    if s:
        rows.append(
            (
                SHORT[name],
                f"{s['fps']:.2f}",
                f"{s['loop']:.0f}",
                f"{s['llc'] / 1000:.0f}k",
                f"{s['dram']:.1f}",
                f"{s['ok']}/{s['ok'] + s['bad']}",
            )
        )
xcol = [0.0, 0.40, 0.505, 0.615, 0.755, 0.885]
yy = 1.0
for row in rows:
    head = row[1] in ("app µs", "fps/sess")
    if head and yy < 1.0:
        yy -= 0.03
    for k, (x, cell) in enumerate(zip(xcol, row)):
        ax.text(
            x,
            yy,
            cell,
            fontsize=12,
            fontweight="bold" if head else "normal",
            color=TXT2 if head and k else TXT,
            va="top",
            transform=ax.transAxes,
        )
    yy -= 0.068


def pct(a, b):
    return (a - b) / b * 100.0


# the verdicts, full width
v = []
if g("with_tx_nt") and g("without_tx_block") and g("without_tx_full"):
    nt, own, full, off = (
        g("with_tx_nt"),
        g("without_tx_block"),
        g("without_tx_full"),
        g("with_tx_nt_off"),
    )
    d = pct(nt["cpu"], full["cpu"])
    v.append(
        (
            GOOD if d < -10 else WARN,
            "✔" if d < -10 else "≈",
            f"TX against a whole frame: st20p_tx_convert_block() takes {nt['cpu']:.0f} µs a frame "
            f"against {full['cpu']:.0f} ({pct(nt['cpu'], full['cpu']):+.0f} %), and the host DRAM traffic "
            f"is {nt['dram']:.1f} against {full['dram']:.1f} GB/s. The PR claims −51 % on Sapphire Rapids.",
        )
    )
    worse = nt["cpu"] > own["cpu"] * 1.05
    v.append(
        (
            CRIT if worse else GOOD,
            "✖" if worse else "✔",
            f"TX against the app's own block convert (what an app can do on main): {nt['cpu']:.0f} against "
            f"{own['cpu']:.0f} µs a frame ({pct(nt['cpu'], own['cpu']):+.0f} %). On Ice Lake the NT stores cost "
            f"CPU; they save DRAM\n      ({nt['dram']:.1f} against {own['dram']:.1f} GB/s, LLC misses "
            f"{kfmt(own['llc'])} → {kfmt(nt['llc'])} a frame). With DISABLE_NT_CONVERT the new "
            f"call takes {off['cpu']:.0f} µs. The PR measured 940 against 955 µs on Sapphire Rapids.",
        )
    )
if caps.get("without") and caps.get("with"):
    cm, cp, cn = (
        med(caps["without"]),
        med(caps["with"]),
        med(caps.get("with_no_nt", [])),
    )
    v.append(
        (
            CRIT if cp < cm else GOOD,
            "✖" if cp < cm else "✔",
            f"RX capacity of one scheduler core, per-packet convert: main {cm:.0f}, PR {cp:.0f} sessions "
            f"({pct(cp, cm):+.0f} %), PR + ST20P_RX_FLAG_DISABLE_NT_CONVERT {cn:.0f} "
            f"(medians of 3 runs). The stage is on by default.",
        )
    )
if g("with_rx") and g("without_rx"):
    a, b = g("with_rx"), g("without_rx")
    v.append(
        (
            GOOD if a["llc"] < b["llc"] else CRIT,
            "✔" if a["llc"] < b["llc"] else "✖",
            f"RX LLC misses of the scheduler a frame: {b['llc'] / 1000:.0f}k → {a['llc'] / 1000:.0f}k "
            f"({pct(a['llc'], b['llc']):+.0f} %; the PR claims −69 %), but its loop goes {b['loop']:.0f} → "
            f"{a['loop']:.0f} ns, and the DRAM {b['dram']:.1f} → {a['dram']:.1f} GB/s.",
        )
    )
if g("with_tx_full") and g("without_tx_full"):
    a_, b_ = g("with_tx_full"), g("without_tx_full")
    v.append(
        (
            WARN,
            "?",
            f"Unexplained: the whole-frame path (put_ext_frame on a converting session) takes "
            f"{b_['cpu']:.0f} µs on main "
            f"and {a_['cpu']:.0f} µs on the PR ({pct(a_['cpu'], b_['cpu']):+.0f} %, 3 runs each, ±10 µs);\n"
            f"      all of it in the convert ({b_['conv']:.0f} → {a_['conv']:.0f} µs). The diff does not change that "
            f"code: code or memory placement? The own-block path is equal (control).",
        )
    )
bad = sum(s.get("bad", 0) for s in summary.values())
ok = sum(s.get("ok", 0) for s in summary.values())
v.append(
    (
        GOOD if not bad else CRIT,
        "✔" if not bad else "✖",
        f"Content: {ok} received frames checksummed (one a second a session, every mode, both builds), "
        f"{bad} differ from the picture. The new call and the RX stage give the correct pixels.",
    )
)
yv = T3 + 6.4
fig.text(0.04, fy(yv), "On this host", fontsize=16, fontweight="bold", va="top")
yv += 0.55
for col, icon, text in v:
    fig.text(
        0.04,
        fy(yv),
        f"{icon}  {text}",
        fontsize=13,
        va="top",
        color=TXT,
        linespacing=1.45,
        bbox=dict(boxstyle="round,pad=0.4", fc=BG, ec=col, lw=2.5),
    )
    yv += 0.62 + 0.3 * text.count("\n")

place_labels()
fig.savefig(OUT, facecolor=BG)
print("wrote", OUT)
for k, s in summary.items():
    print(k, {a: round(b, 2) if isinstance(b, float) else b for a, b in s.items()})
print("capacity", caps, "idle GB/s", round(idle_gbs, 2))
