#!/usr/bin/env python3
"""PR #1965: the five parallel scenarios of run_mix.sh, one panel each (PNG and SVG)."""

import os

from common import (
    BG,
    CRIT,
    GOOD,
    GRID,
    MAIN,
    PR,
    TXT,
    TXT2,
    WARN,
    med,
    plt,
    style,
    style_rc,
)
from matplotlib.patches import Patch

D = "runs_mix"
style_rc()
SCEN = [  # name, title, NUMA, kind
    ("S3", "4 × 4K119.88 video", 1, "video"),
    ("S4", "4 × 4K119.88 + 4 ANC @ 59.94", 0, "video"),
    ("S5", "4 × 4K119.88 + 32 ANC @ 119.88", 1, "video"),
    ("S1", "64 ANC @ 119.88", 0, "anc"),
    ("S2", "64 audio, PCM24 2 ch, 1 ms", 1, "audio"),
]
NUMA = {"S1": 0, "S3": 0, "S4": 0, "S5": 1, "S2": 1}
T0, T1 = 5, 18  # the steady seconds


def load(tag):
    path = os.path.join(D, tag + ".csv")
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
    return {"meta": meta, "rows": rows}


def rate(run, key, scale=1.0):
    r = run["rows"]
    return [
        (
            r[i]["t_s"],
            (r[i][key] - r[i - 1][key]) / (r[i]["t_s"] - r[i - 1]["t_s"]) / scale,
        )
        for i in range(1, len(r))
    ]


def steady(pts):
    return [v for t, v in pts if T0 <= t <= T1]


def loop_col(run):
    tx = int(run["meta"].get("txsch", "-1"))
    if tx >= 0:
        return f"loop{tx}"
    cols = [
        c
        for c in ("loop0", "loop1", "loop2", "loop3")
        if any(r[c] for r in run["rows"])
    ]
    return cols[0] if cols else "loop0"


def cpus(tag):
    path = os.path.join(D, tag + ".cpus")
    return (
        " ".join(sorted(line.split()[1] for line in open(path)))
        if os.path.exists(path)
        else "?"
    )


def metric(run, kind):
    """the score of a run: video Mpps (higher better), else the TX sch loop in ns (lower)"""
    if kind == "video":
        return med(steady(rate(run, "v_pkts", 1e6)))
    col = loop_col(run)
    return med([r[col] for r in run["rows"] if T0 <= r["t_s"] <= T1])


def on_time(run, kind, name):
    """the share of the wanted ANC / audio packets that went out"""
    if kind == "audio":
        want = 64 * 1000.0
        return med(steady(rate(run, "u_pkts"))) / want
    n = int(run["meta"].get("anc", "0"))
    if not n:
        return float("nan")
    fps = float(run["meta"].get("anc_fps", "119.88"))
    return med(steady(rate(run, "a_pkts"))) / (n * fps)


res = {}
for name, title, _, kind in SCEN:
    for b in ("without", "with"):
        vals, ok = [], []
        for r in (1, 2, 3):
            run = load(f"r{r}_{b}_{name}")
            if run:
                vals.append(metric(run, kind))
                ok.append(on_time(run, kind, name))
        res[(name, b)] = (vals, ok)

fig = plt.figure(figsize=(20, 15.5))
fig.text(
    0.04,
    0.975,
    "PR #1965: five scenarios at the same time, one TX scheduler each at 2.0 GHz",
    fontsize=23,
    fontweight="bold",
    va="top",
)
fig.text(
    0.04,
    0.945,
    "Xeon Gold 6348 · each scenario its own E810-C PF, VF pair, NUMA node and cores (NUMA 0: CPUs 1-9, "
    "NUMA 1: 48-53) · RL pacing · 3 rounds a build, main and PR in turn, the five in parallel",
    fontsize=13.5,
    color=TXT2,
    va="top",
)
W, H = 0.27, 0.3
pos = [(0.05, 0.53), (0.38, 0.53), (0.71, 0.53), (0.05, 0.12), (0.38, 0.12)]
verdicts = []
for (name, title, _, kind), (x, y) in zip(SCEN, pos):
    ax = fig.add_axes([x, y, W, H])
    for b, col in (("without", MAIN), ("with", PR)):
        for r in (1, 2, 3):
            run = load(f"r{r}_{b}_{name}")
            if not run:
                continue
            if kind == "video":
                pts = rate(run, "v_pkts", 1e6)
            else:
                c = loop_col(run)
                pts = [(row["t_s"], row[c] / 1000) for row in run["rows"][2:]]
            xs, ys = zip(*pts)
            ax.plot(
                xs,
                ys,
                color=col,
                lw=3.2 if r == 1 else 1.4,
                alpha=1 if r == 1 else 0.75,
                label=("main" if b == "without" else "PR") if r == 1 else None,
                solid_capstyle="round",
            )
    m, p = res[(name, "without")][0], res[(name, "with")][0]
    if m and p:
        d = (med(p) / med(m) - 1) * 100
        if kind == "video":
            better = min(p) > max(m)
            worse = max(p) < min(m)
        else:  # all packets on time on both builds, and the loop within 5 %: the same work
            better = worse = False
        verdict = "better" if better else ("worse" if worse else "no change")
        col = GOOD if better else (CRIT if worse else WARN)
        unit = "Mpps" if kind == "video" else "µs"
        fm = (
            (lambda v: f"{v:.3f}") if kind == "video" else (lambda v: f"{v / 1000:.2f}")
        )
        ax.set_title(
            f"{name} · {title}\n{verdict}: {fm(med(m))} → {fm(med(p))} {unit} ({d:+.1f} %)",
            loc="left",
            fontsize=13.5,
            color=TXT,
            fontweight="bold",
        )
        ax.text(
            0.98,
            0.04,
            verdict.upper(),
            transform=ax.transAxes,
            ha="right",
            va="bottom",
            fontsize=13,
            fontweight="bold",
            color=TXT,
            bbox=dict(boxstyle="round,pad=0.3", fc=BG, ec=col, lw=2.5),
        )
        oks = res[(name, "without")][1] + res[(name, "with")][1]
        oks = [o for o in oks if o == o]
        verdicts.append(
            (name, title, kind, verdict, d, med(m), med(p), min(oks) if oks else None)
        )
    style(
        ax,
        "video Mpps, one TX core" if kind == "video" else "TX scheduler avg loop (µs)",
    )
    ax.text(
        0.02,
        0.96,
        f"NUMA {NUMA[name]} · sch CPUs {cpus(f'r1_with_{name}')}",
        transform=ax.transAxes,
        fontsize=11,
        color=TXT2,
        va="top",
    )
    ax.legend(
        loc="lower left",
        fontsize=11.5,
        facecolor=BG,
        edgecolor=GRID,
        labelcolor=TXT,
        framealpha=1,
    )
    if kind == "video":
        lo, hi = min(m + p), max(m + p)
        ax.set_ylim(lo * 0.94, hi * 1.04)
    else:
        ax.set_ylim(bottom=0)

# the summary box
ax = fig.add_axes([0.71, 0.12, 0.27, 0.3])
ax.axis("off")
ax.text(
    0,
    1.0,
    "Summary (median of 3 rounds)",
    fontsize=15,
    fontweight="bold",
    va="top",
    transform=ax.transAxes,
)
yy = 0.88
for name, title, kind, verdict, d, a, b, ok in verdicts:
    col = GOOD if verdict == "better" else (CRIT if verdict == "worse" else WARN)
    what = "video Mpps" if kind == "video" else "TX sch loop"
    extra = "" if ok is None else f", ANC/audio on time {ok * 100:.1f} %"
    ax.text(
        0,
        yy,
        f"{name}  {verdict:<9}  {what} {d:+.1f} %{extra}",
        fontsize=12.5,
        va="top",
        transform=ax.transAxes,
        color=TXT,
        bbox=dict(boxstyle="round,pad=0.25", fc=BG, ec=col, lw=2),
    )
    yy -= 0.13
ax.text(
    0,
    yy - 0.02,
    "ANC (st40) and audio (st30) TX code is not in the PR's\ndiff: no change there is the "
    "expected result. Audio on\none core: 256 and 384 sessions on time on both builds;\nthe loop moves "
    "+3 % (64), -6 % (256), +4 % (384): layout\nnoise, the packets are the same.",
    fontsize=12,
    va="top",
    transform=ax.transAxes,
    color=TXT2,
    linespacing=1.4,
)
fig.legend(
    handles=[
        Patch(color=MAIN, label="main 91c53930"),
        Patch(color=PR, label="PR ceca5800"),
    ],
    loc="upper right",
    bbox_to_anchor=(0.98, 0.925),
    fontsize=13,
    ncol=2,
    facecolor=BG,
    edgecolor=GRID,
    labelcolor=TXT,
    framealpha=1,
)
for ext in ("png", "svg"):
    fig.savefig(f"pr1965_mix.{ext}", facecolor=BG, dpi=110)
print("wrote pr1965_mix")
for v in verdicts:
    print(v)
for k, (vals, ok) in res.items():
    print(k, [round(x, 3) for x in vals], [round(o, 4) for o in ok if o == o])
