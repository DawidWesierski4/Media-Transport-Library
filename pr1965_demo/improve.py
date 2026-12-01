#!/usr/bin/env python3
"""PR #1965: what improves, time graphs + a before -> after summary (PNG and SVG)."""

from common import (
    BG,
    CRIT,
    FPS,
    GOOD,
    GRID,
    MAIN,
    PR,
    TXT,
    TXT2,
    WARN,
    load,
    med,
    per_packet,
    plt,
    rate,
    steady,
    style,
    style_rc,
    summary,
)
from matplotlib.patches import Patch

style_rc()
S = summary()
m, p = S["without"], S["with"]

fig = plt.figure(figsize=(20, 16.5))
fig.text(
    0.04,
    0.975,
    "PR #1965 on Ice Lake (Xeon Gold 6348): the CPU cost of st20 RL pacing",
    fontsize=24,
    fontweight="bold",
    va="top",
)
fig.text(
    0.04,
    0.945,
    "main 91c53930 vs PR ceca5800 · st20 1080p59.94, RL pacing, E810-C VFs · capacity: all "
    "TX sessions on one scheduler, MTL lcores at 2.0 GHz · pacing: 8 sessions, normal clock",
    fontsize=14,
    color=TXT2,
    va="top",
)
fig.text(
    0.04,
    0.89,
    "Per second, run 1 of each build (shaded: the seconds of the medians)",
    fontsize=17,
    fontweight="bold",
)


def tgraph(ax, title, a, b, ylabel, fmt, better_low, la="main", lb="PR", window=False):
    pick = steady if window else (lambda pts: [v for _, v in pts])
    if window:
        ax.axvspan(8, 17, color=TXT2, alpha=0.08, lw=0)
    for pts, col, lab in ((a, MAIN, la), (b, PR, lb)):
        xs, ys = zip(*pts)
        ax.plot(xs, ys, color=col, lw=4, label=lab, solid_capstyle="round")
        ax.text(
            xs[-1] + 0.4,
            med(pick(pts)),
            fmt(med(pick(pts))),
            color=TXT,
            fontsize=13,
            va="center",
            bbox=dict(boxstyle="round,pad=0.25", fc=BG, ec=col, lw=2),
        )
    ma, mb = med(pick(a)), med(pick(b))
    d = (mb - ma) / ma * 100
    good = (d < -0.5) if better_low else (d > 0.5)
    ax.set_title(
        f"{title}   {d:+.1f} %",
        loc="left",
        fontsize=15,
        fontweight="bold",
        color=GOOD if good else (TXT if abs(d) <= 0.5 else CRIT),
    )
    style(ax, ylabel)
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
a1 = fig.add_axes([xs0[0], y0, W, H])
tgraph(
    a1,
    "Saturated Mpps",
    rate(load("sat1_without"), "tx_video_pkts", 1e6),
    rate(load("sat1_with"), "tx_video_pkts", 1e6),
    "video Mpps, one TX core",
    lambda v: f"{v:.3f}",
    False,
    window=True,
)
lo = min(m["mpps"], p["mpps"])
a1.set_ylim(lo * 0.95, lo * 1.07)
a1.set_xlim(0, 24)
a2 = fig.add_axes([xs0[1], y0, W, H])
tgraph(
    a2,
    "Instructions / packet",
    per_packet("sat1_without", "instructions"),
    per_packet("sat1_with", "instructions"),
    "TX scheduler thread",
    lambda v: f"{v:.0f}",
    True,
    window=True,
)
lo = min(m["ipp"], p["ipp"])
a2.set_ylim(lo * 0.93, lo * 1.1)
a2.set_xlim(0, 22)
a3 = fig.add_axes([xs0[2], y0, W, H])
ra, rb = load("ramp1_without"), load("ramp1_with")
a3.step(
    [r["t_s"] for r in ra["rows"]],
    [r["active"] * FPS for r in ra["rows"]],
    where="post",
    color=TXT2,
    lw=2,
    ls=(0, (2, 2)),
    label="wanted",
)
for run, col, lab in ((ra, MAIN, "main"), (rb, PR, "PR")):
    xs, ys = zip(*rate(run, "tx_frames"))
    a3.plot(xs, ys, color=col, lw=3.5, label=lab, solid_capstyle="round")
a3.set_title(
    f"On time up to {med(m['held']):.0f} → {med(p['held']):.0f} sessions",
    loc="left",
    fontsize=15,
    fontweight="bold",
    color=GOOD if med(p["held"]) > med(m["held"]) else TXT,
)
style(a3, "frames / s sent (ramp)")
a3.legend(
    loc="upper left",
    fontsize=12,
    facecolor=BG,
    edgecolor=GRID,
    labelcolor=TXT,
    framealpha=1,
)
a4 = fig.add_axes([xs0[3], y0, W, H])


def narrow(run):
    out = []
    for r in run["rows"][1:]:
        t = r["tp_narrow"] + r["tp_wide"] + r["tp_failed"]
        if t:
            out.append((r["t_s"], 100 * r["tp_narrow"] / t))
    return out


tgraph(
    a4,
    "Pacing: narrow frames",
    narrow(load("pacing1_without")),
    narrow(load("pacing1_with")),
    "% of frames (RX timing parser)",
    lambda v: f"{v:.0f} %",
    False,
)
a4.set_ylim(0, 105)
a4.set_title(
    f"Pacing: narrow {m['narrow_pct']:.1f} → {p['narrow_pct']:.1f} %",
    loc="left",
    fontsize=15,
    fontweight="bold",
    color=TXT,
)

# before -> after
ax = fig.add_axes([0.05, 0.13, 0.9, 0.31])
fig.text(
    0.04,
    0.48,
    "Before → after for each measure (main = 100; the number is the real value)",
    fontsize=17,
    fontweight="bold",
)
SUM = [  # label, main, PR, fmt, kind: low / high = better, same = must not move
    (
        "saturated video\nMpps, one core\n(3 runs)",
        m["mpps"],
        p["mpps"],
        "{:.3f}",
        "high",
    ),
    (
        "saturated port Mpps\n(with RL pads)",
        m["port_mpps"],
        p["port_mpps"],
        "{:.3f}",
        "high",
    ),
    ("instructions\na video packet", m["ipp"], p["ipp"], "{:.0f}", "low"),
    ("cycles\na video packet", m["cpp"], p["cpp"], "{:.0f}", "low"),
    (
        "sessions on time,\none core (3 ramps)",
        med(m["held"]),
        med(p["held"]),
        "{:.0f}",
        "high",
    ),
    ("pacing: frames\nnarrow (%)", m["narrow_pct"], p["narrow_pct"], "{:.1f}", "same"),
    ("pacing: VRX max\n(packets)", m["vrx_max"], p["vrx_max"], "{:.0f}", "same"),
    ("pacing: C_inst max\n(packets)", m["cinst_max"], p["cinst_max"], "{:.0f}", "same"),
]
for i, (label, a, b, fmt, kind) in enumerate(SUM):
    rel = b / a * 100 if a else 0
    ax.bar(i - 0.19, 100, width=0.36, color=MAIN, edgecolor=BG, linewidth=2)
    ax.bar(i + 0.19, rel, width=0.36, color=PR, edgecolor=BG, linewidth=2)
    ax.text(
        i - 0.19, 102, fmt.format(a), ha="center", va="bottom", fontsize=12, color=TXT
    )
    ax.text(
        i + 0.19,
        max(rel, 0) + 2,
        fmt.format(b),
        ha="center",
        va="bottom",
        fontsize=12,
        color=TXT,
    )
    d = rel - 100
    if kind == "same":
        ok = abs(d) <= 5 or abs(b - a) <= 1
        txt, col = ("≈ same" if ok else "✖ moved"), (GOOD if ok else CRIT)
    else:
        better = d > 0.5 if kind == "high" else d < -0.5
        worse = d < -0.5 if kind == "high" else d > 0.5
        txt = "✔ better" if better else ("✖ worse" if worse else "≈ same")
        col = GOOD if better else (CRIT if worse else WARN)
    ax.text(
        i,
        -12,
        f"{txt}  {d:+.1f} %",
        ha="center",
        va="top",
        fontsize=13.5,
        fontweight="bold",
        color=TXT,
        bbox=dict(boxstyle="round,pad=0.3", fc=BG, ec=col, lw=2.5),
    )
ax.set_xticks(range(len(SUM)))
ax.set_xticklabels([s[0] for s in SUM], fontsize=12.5, linespacing=1.3)
ax.tick_params(axis="x", pad=64, length=0)
ax.set_ylim(0, 125)
ax.set_yticks([0, 25, 50, 75, 100])
ax.axhline(100, color=TXT2, lw=1.2, ls=(0, (3, 3)))
ax.grid(True, axis="y", color=GRID, lw=0.8)
ax.set_axisbelow(True)
for sp in ax.spines.values():
    sp.set_visible(False)
ax.set_ylabel("% of main")
ax.legend(
    handles=[
        Patch(color=MAIN, label="main 91c53930"),
        Patch(color=PR, label="PR ceca5800"),
    ],
    loc="upper right",
    fontsize=13,
    facecolor=BG,
    edgecolor=GRID,
    labelcolor=TXT,
    framealpha=1,
)

for ext in ("png", "svg"):
    fig.savefig(f"pr1965_improvement.{ext}", facecolor=BG, dpi=110)
print("wrote pr1965_improvement.png/.svg")
