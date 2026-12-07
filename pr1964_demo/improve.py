#!/usr/bin/env python3
"""PR #1964: what improves, as time graphs + a before -> after summary (PNG and SVG)."""

import os
import statistics as st
import sys

import matplotlib

matplotlib.use("Agg")
import matplotlib.pyplot as plt  # noqa: E402
from matplotlib.patches import Patch  # noqa: E402

RUNS = sys.argv[1] if len(sys.argv) > 1 else "runs"
OUT = sys.argv[2] if len(sys.argv) > 2 else "pr1964_improvement"

BG, PANEL, GRID = "#191919", "#202020", "#383838"
TXT, TXT2 = "#efefef", "#9c9c9c"
MAIN, PR = "#338ced", "#00a888"  # categorical slots 1 and 3
GOOD, CRIT = "#0aac23", "#dc3c3d"
FPS = 59.94

plt.rcParams.update(
    {
        "svg.fonttype": "none",
        "font.size": 14,
        "text.color": TXT,
        "axes.labelcolor": TXT,
        "xtick.color": TXT2,
        "ytick.color": TXT2,
        "axes.edgecolor": GRID,
        "figure.facecolor": BG,
        "axes.facecolor": PANEL,
    }
)


def load(name):
    rows, hdr = [], None
    for line in open(os.path.join(RUNS, name + ".csv")):
        line = line.strip()
        if line.startswith("t_s"):
            hdr = line.split(",")
        elif line and not line.startswith("#"):
            rows.append(dict(zip(hdr, map(float, line.split(",")))))
    meta = {}
    for line in open(os.path.join(RUNS, name + ".csv")):
        if line.startswith("#"):
            k, _, v = line[1:].partition(":")
            meta[k.strip()] = v.strip()
    return meta, rows


def thr(name):
    out = {}
    for line in open(os.path.join(RUNS, name + ".thr.csv")):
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


def dram(name):
    out = {}
    for line in open(os.path.join(RUNS, name + ".dram.csv")):
        f = line.strip().split(",")
        if len(f) < 4 or line.startswith("#"):
            continue
        try:
            t, mib = round(float(f[0])), float(f[1])
        except ValueError:
            continue
        out[t] = out.get(t, 0.0) + mib * 1.048576 / 1000.0
    return sorted(out.items())


def per_frame(rows, misses, col):
    out = []
    for i in range(1, len(rows)):
        t = round(rows[i]["t_s"])
        df = rows[i][col] - rows[i - 1][col]
        if df > 0 and t in misses:
            out.append((rows[i]["t_s"], misses[t] / df))
    return out


def cpu_per_frame(rows):
    return [
        rows[i]["app_cpu_ns"] - rows[i - 1]["app_cpu_ns"]
        for i in range(1, len(rows))
        if rows[i]["tx_frames"] > rows[i - 1]["tx_frames"]
    ] and [
        (rows[i]["app_cpu_ns"] - rows[i - 1]["app_cpu_ns"])
        / 1000
        / (rows[i]["tx_frames"] - rows[i - 1]["tx_frames"])
        for i in range(1, len(rows))
        if rows[i]["tx_frames"] > rows[i - 1]["tx_frames"]
    ]


def capacity(rows):
    acc = {}
    for i in range(1, len(rows)):
        a = int(rows[i]["active"])
        if int(rows[i - 1]["active"]) != a:
            continue
        d, s = acc.get(a, (0.0, 0.0))
        acc[a] = (
            d + rows[i]["rx_frames"] - rows[i - 1]["rx_frames"],
            s + a * FPS * (rows[i]["t_s"] - rows[i - 1]["t_s"]),
        )
    held = 0
    for a, (d, s) in sorted(acc.items()):
        if d / s < 0.95:
            break
        held = a
    return held


med = st.median

# ---------------- the numbers ----------------
_, tx_own = load("without_tx_block")
_, tx_nt = load("with_tx_nt")
_, tx_full = load("without_tx_full")
m_rx, rx_main = load("without_rx")
p_rx, rx_pr = load("with_rx")
sch_main, sch_pr = m_rx["rx_sch"].split()[0], p_rx["rx_sch"].split()[0]

tx_llc_own = per_frame(tx_own, thr("without_tx_block")["app_tx"], "tx_frames")
tx_llc_nt = per_frame(tx_nt, thr("with_tx_nt")["app_tx"], "tx_frames")
rx_llc_main = per_frame(rx_main, thr("without_rx")[f"mtl_sch_{sch_main}"], "rx_frames")
rx_llc_pr = per_frame(rx_pr, thr("with_rx")[f"mtl_sch_{sch_pr}"], "rx_frames")
tx_dram_own, tx_dram_nt = dram("without_tx_block"), dram("with_tx_nt")
rx_dram_main, rx_dram_pr = dram("without_rx"), dram("with_rx")


def rep_med(name, fn):
    vals = []
    for pre in ("", "rep2_", "rep3_"):
        if os.path.exists(os.path.join(RUNS, pre + name + ".csv")):
            vals.append(fn(pre + name))
    return med(vals)


cpu = lambda n: med(cpu_per_frame(load(n)[1]))  # noqa: E731
caps = {
    k: med([capacity(load(f"ramp{i}_{k}")[1]) for i in (1, 2, 3)])
    for k in ("without", "with")
}

SUMMARY = [  # label, main value, PR value, unit, lower is better
    (
        "TX DRAM traffic\nown blocks →\nconvert_block",
        med(v for _, v in tx_dram_own),
        med(v for _, v in tx_dram_nt),
        "GB/s",
        True,
    ),
    (
        "TX LLC misses\na frame\n(app threads)",
        med(v for _, v in tx_llc_own) / 1000,
        med(v for _, v in tx_llc_nt) / 1000,
        "k",
        True,
    ),
    (
        "TX app CPU a frame\nwhole frame →\nconvert_block",
        rep_med("without_tx_full", cpu),
        rep_med("with_tx_nt", cpu),
        "µs",
        True,
    ),
    (
        "TX app CPU a frame\nown blocks →\nconvert_block",
        rep_med("without_tx_block", cpu),
        rep_med("with_tx_nt", cpu),
        "µs",
        True,
    ),
    (
        "RX LLC misses\na frame\n(RX scheduler)",
        med(v for _, v in rx_llc_main) / 1000,
        med(v for _, v in rx_llc_pr) / 1000,
        "k",
        True,
    ),
    (
        "RX DRAM traffic\n8 sessions",
        med(v for _, v in rx_dram_main),
        med(v for _, v in rx_dram_pr),
        "GB/s",
        True,
    ),
    (
        "RX scheduler loop\n8 sessions",
        med(r["sch_loop_ns"] for r in rx_main[3:]),
        med(r["sch_loop_ns"] for r in rx_pr[3:]),
        "ns",
        True,
    ),
    (
        "RX sessions one\ncore holds\n(3 ramps)",
        caps["without"],
        caps["with"],
        "",
        False,
    ),
]

# ---------------- figure ----------------
fig = plt.figure(figsize=(20, 16.5))
fig.text(
    0.04,
    0.975,
    "PR #1964 on Ice Lake (Xeon Gold 6348): what improves, and what it costs",
    fontsize=24,
    fontweight="bold",
    va="top",
)
fig.text(
    0.04,
    0.945,
    "main 91c53930 vs PR e6410f46 · 8 × 1080p59.94 on E810-C VFs · "
    "the improvement is memory traffic: fewer LLC misses and less DRAM, from the non-temporal stores",
    fontsize=14,
    color=TXT2,
    va="top",
)


def tgraph(ax, title, a, b, ylabel, la, lb, fmt):
    for pts, col, lab, lw in ((a, MAIN, la, 4), (b, PR, lb, 4)):
        xs, ys = zip(*pts)
        ax.plot(xs, ys, color=col, lw=lw, label=lab, solid_capstyle="round")
        ax.text(
            xs[-1] + 0.4,
            med(ys),
            fmt(med(ys)),
            color=TXT,
            fontsize=13,
            va="center",
            bbox=dict(boxstyle="round,pad=0.25", fc=BG, ec=col, lw=2),
        )
    ma, mb = med(v for _, v in a), med(v for _, v in b)
    d = (mb - ma) / ma * 100
    ax.set_title(
        f"{title}   {d:+.0f} %",
        loc="left",
        fontsize=15,
        fontweight="bold",
        color=GOOD if d < 0 else CRIT,
    )
    ax.set_ylim(0, max(max(v for _, v in a), max(v for _, v in b)) * 1.25)
    ax.set_xlim(0, 27.5)
    ax.grid(True, color=GRID, lw=0.8)
    ax.set_axisbelow(True)
    for sp in ax.spines.values():
        sp.set_visible(False)
    ax.set_ylabel(ylabel)
    ax.set_xlabel("time (s)")
    ax.legend(
        loc="lower left",
        fontsize=12,
        facecolor=BG,
        edgecolor=GRID,
        labelcolor=TXT,
        framealpha=1,
    )


W, H = 0.205, 0.28
xs0 = [0.05, 0.295, 0.54, 0.785]
y0 = 0.56
tgraph(
    fig.add_axes([xs0[0], y0, W, H]),
    "TX LLC misses a frame",
    [(t, v / 1000) for t, v in tx_llc_own],
    [(t, v / 1000) for t, v in tx_llc_nt],
    "k misses / frame (app threads)",
    "main: app converts its blocks",
    "PR: st20p_tx_convert_block()",
    lambda v: f"{v:.1f}k" if v >= 1 else f"{v * 1000:.0f}",
)
tgraph(
    fig.add_axes([xs0[1], y0, W, H]),
    "TX DRAM traffic",
    tx_dram_own,
    tx_dram_nt,
    "GB/s (whole host)",
    "main: app converts its blocks",
    "PR: st20p_tx_convert_block()",
    lambda v: f"{v:.1f}",
)
tgraph(
    fig.add_axes([xs0[2], y0, W, H]),
    "RX LLC misses a frame",
    [(t, v / 1000) for t, v in rx_llc_main],
    [(t, v / 1000) for t, v in rx_llc_pr],
    "k misses / frame (RX scheduler)",
    "main: per-packet convert",
    "PR: 4 KiB stage + NT",
    lambda v: f"{v:.1f}k",
)
tgraph(
    fig.add_axes([xs0[3], y0, W, H]),
    "RX DRAM traffic",
    rx_dram_main,
    rx_dram_pr,
    "GB/s (whole host)",
    "main: per-packet convert",
    "PR: 4 KiB stage + NT",
    lambda v: f"{v:.1f}",
)
fig.text(
    0.04,
    y0 + H + 0.045,
    "The gain, per second over each 25 s run",
    fontsize=17,
    fontweight="bold",
)

# before -> after bars, normalised to main = 100
ax = fig.add_axes([0.05, 0.13, 0.9, 0.31])
fig.text(
    0.04,
    0.48,
    "Before → after for each measure (main = 100; the number is the real value)",
    fontsize=17,
    fontweight="bold",
)
n = len(SUMMARY)
for i, (label, a, b, unit, lower_better) in enumerate(SUMMARY):
    rel = b / a * 100 if a else 0
    better = (b < a) if lower_better else (b > a)
    ax.bar(i - 0.19, 100, width=0.36, color=MAIN, edgecolor=BG, linewidth=2)
    ax.bar(i + 0.19, rel, width=0.36, color=PR, edgecolor=BG, linewidth=2)
    f = (
        (lambda v: f"{v:.2f}{unit}")
        if (unit == "k" and b < 1)
        else (
            lambda v: (
                f"{v:.1f}{unit}"
                if unit in ("k", "GB/s")
                else f"{v:.0f}{(' ' + unit) if unit else ''}"
            )
        )
    )
    ax.text(i - 0.19, 103, f(a), ha="center", va="bottom", fontsize=12, color=TXT)
    ax.text(
        i + 0.19,
        max(rel, 0) + 3,
        f(b),
        ha="center",
        va="bottom",
        fontsize=12,
        color=TXT,
    )
    d = rel - 100
    ax.text(
        i,
        -30,
        f"{'✔ better' if better else '✖ worse'}  {d:+.0f} %",
        ha="center",
        va="top",
        fontsize=13.5,
        fontweight="bold",
        color=TXT,
        bbox=dict(boxstyle="round,pad=0.3", fc=BG, ec=GOOD if better else CRIT, lw=2.5),
    )
ax.set_xticks(range(n))
ax.set_xticklabels([s[0] for s in SUMMARY], fontsize=12.5, linespacing=1.3)
ax.tick_params(axis="x", pad=48, length=0)
ax.set_ylim(0, max(420, max(s[2] / s[1] * 100 for s in SUMMARY) * 1.12))
ax.set_yticks([0, 100, 200, 300, 400])
ax.axhline(100, color=TXT2, lw=1.2, ls=(0, (3, 3)))
ax.grid(True, axis="y", color=GRID, lw=0.8)
ax.set_axisbelow(True)
for sp in ax.spines.values():
    sp.set_visible(False)
ax.set_ylabel("% of main")
ax.legend(
    handles=[
        Patch(color=MAIN, label="main 91c53930"),
        Patch(color=PR, label="PR e6410f46"),
    ],
    loc="upper left",
    fontsize=13,
    facecolor=BG,
    edgecolor=GRID,
    labelcolor=TXT,
    framealpha=1,
)

for ext in ("png", "svg"):
    fig.savefig(f"{OUT}.{ext}", facecolor=BG, dpi=110)
print("wrote", OUT + ".png", OUT + ".svg")
for s in SUMMARY:
    print(s[0].replace("\n", " "), round(s[1], 2), "->", round(s[2], 2))
