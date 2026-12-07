#!/usr/bin/env python3
"""Draw runs/{without,with}_{update,free,stats}.csv as one SVG time graph."""

import os
import re
import sys

import matplotlib

matplotlib.use("Agg")
import matplotlib.pyplot as plt  # noqa: E402

RUNS = sys.argv[1] if len(sys.argv) > 1 else "runs"
OUT = sys.argv[2] if len(sys.argv) > 2 else "pr1946_timeline.svg"
WIN = 0.5  # s, trailing window for the frame rate

# dark palette (dataviz reference instance, dark steps)
BG, PANEL, GRID = "#191919", "#202020", "#383838"
TXT, TXT2 = "#efefef", "#9c9c9c"
C_A, C_B, C_TX = "#338ced", "#e76624", "#00a888"  # categorical slots 1..3
GOOD, CRIT = "#0aac23", "#dc3c3d"

CALLS = [
    ("update", "st20_rx_update_source(RX A)"),
    ("free", "st20_rx_free(RX A)"),
    ("stats", "st20_rx_get_session_stats(RX A)"),
]
BUILDS = [
    ("without", "WITHOUT PR #1946   (main @ 1c5bb95a, the parent)"),
    ("with", "WITH PR #1946   (main @ 50d34b9f, the squash)"),
]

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


def load(path):
    meta, rows = {}, []
    with open(path) as f:
        for line in f:
            line = line.strip()
            if line.startswith("#"):
                k, _, v = line[1:].partition(":")
                meta[k.strip()] = v.strip()
            elif line and not line.startswith("t_s"):
                t, a, b, tx, cs = line.split(",")
                rows.append((float(t), int(a), int(b), int(tx), int(cs)))
    return meta, rows


def rate(rows, col, div=1.0):
    ts, out = [], []
    j = 0
    for i, r in enumerate(rows):
        while rows[j][0] < r[0] - WIN - 1e-6:
            j += 1
        dt = r[0] - rows[j][0]
        if dt < WIN * 0.8:
            continue
        ts.append(r[0])
        out.append((r[col] - rows[j][col]) / dt / div)
    return ts, out


fig = plt.figure(figsize=(19, 17))

# ---------------- the description ----------------
fig.text(
    0.04,
    0.978,
    "PR #1946: an RX video callback that frees, re-sources or reads the stats of its own session",
    fontsize=22,
    fontweight="bold",
    va="top",
)
fig.text(
    0.04,
    0.952,
    "E810-C, VF 0000:4b:01.0 → VF 0000:4b:01.1 on one PF  ·  2 × ST 2110-20 1080p59.94 "
    "YUV 4:2:2 10 bit  ·  RX A and RX B on ONE RX scheduler (sch 0), TX on sch 1  ·  "
    "frame rate = frames in the last 0.5 s",
    fontsize=13,
    color=TXT2,
    va="top",
)
what = [
    (
        "RX scheduler",
        "rvs_pkt_rx_tasklet_handler() takes the spinlock of each session, polls it, and calls the "
        "frame callback of the app inside that poll, with the lock held.",
    ),
    (
        "Before the PR",
        "a callback that calls st20_rx_update_source(), st20_rx_free() or "
        "st20_rx_get_session_stats() on its own session spins on that same lock for ever.\n"
        "The scheduler never comes back: EVERY RX session on it stops (RX B too, which did nothing wrong). "
        "mtl_stop() also hangs; only a kill ends the process.",
    ),
    (
        "After the PR",
        "on the scheduler thread of the session (mt_sch_on_own_thread()), free and "
        "update_source return -EBUSY at once; the stats calls only try the lock and\n"
        "return -EBUSY when it is held. Nothing stops. From another thread the same calls work as before "
        "(the demo makes them from main at the end: all 0).",
    ),
    (
        "API",
        "-EBUSY is a new return value. Same for st22_rx_*, st20p_rx_*, st22p_rx_* and "
        "st20rc_rx_free(). A callback that must free or re-source its own session hands the call\n"
        "to another thread.",
    ),
]
y = 0.922
for head, body in what:
    fig.text(0.04, y, head, fontsize=14, fontweight="bold", va="top")
    fig.text(0.135, y, body, fontsize=13, va="top", linespacing=1.4)
    y -= 0.038 if "\n" in body else 0.022

# ---------------- the time graphs ----------------
COL_X = [0.05, 0.525]
PW, PH, TOP, ROW = 0.385, 0.165, 0.69, 0.225
handles = None
for c, (build, build_txt) in enumerate(BUILDS):
    fig.text(
        COL_X[c] + PW / 2,
        TOP + 0.035,
        build_txt,
        fontsize=16,
        fontweight="bold",
        ha="center",
    )

for r, (call, call_txt) in enumerate(CALLS):
    y0 = TOP - r * ROW - PH
    fig.text(
        0.04,
        y0 + PH + 0.012,
        f"Call {r + 1} of 3:  {call_txt}  from the frame callback of RX A",
        fontsize=14,
        fontweight="bold",
        va="bottom",
    )
    for c, (build, build_txt) in enumerate(BUILDS):
        ax = fig.add_axes([COL_X[c], y0, PW, PH])
        path = os.path.join(RUNS, f"{build}_{call}.csv")
        if not os.path.exists(path):
            ax.text(0.5, 0.5, f"no data: {path}", ha="center", transform=ax.transAxes)
            continue
        meta, rows = load(path)
        if not rows:
            continue
        t_call = float(meta.get("call_t_s", meta.get("trigger_s", "5")))
        dead = meta.get("result") == "DEADLOCK"

        if dead:
            ax.axvspan(t_call, 15.2, color=CRIT, alpha=0.13, lw=0)
        ax.axvline(t_call, color=TXT, lw=2, ls=(0, (4, 3)))

        tt, tx = rate(rows, 3, 2.0)
        ta, a = rate(rows, 1)
        tb, b = rate(rows, 2)
        (h1,) = ax.plot(
            tt, tx, color=C_TX, lw=7, solid_capstyle="round", label="TX (each session)"
        )
        (h2,) = ax.plot(
            tb,
            b,
            color=C_B,
            lw=4.5,
            solid_capstyle="round",
            label="RX B: a peer on the same RX scheduler, does nothing wrong",
        )
        (h3,) = ax.plot(
            ta,
            a,
            color=C_A,
            lw=2.2,
            solid_capstyle="round",
            label="RX A: its own frame callback makes the call",
        )
        handles = [h1, h2, h3]

        # direct labels at the right end: a group of near values is spread around its mean
        ends = [(tx[-1], "TX", C_TX), (b[-1], "RX B", C_B), (a[-1], "RX A", C_A)]
        groups = []
        for e in sorted(ends, key=lambda e: -e[0]):
            if groups and groups[-1][-1][0] - e[0] < 13:
                groups[-1].append(e)
            else:
                groups.append([e])
        for g in groups:
            mid = sum(e[0] for e in g) / len(g)
            for k, (v, name, col) in enumerate(g):
                yy = mid + (len(g) - 1) * 6.5 - k * 13
                ax.text(
                    15.45,
                    yy,
                    f"{name} {v:.0f}",
                    color=TXT,
                    fontsize=12,
                    va="center",
                    bbox=dict(boxstyle="round,pad=0.2", fc=BG, ec=col, lw=2),
                )

        ax.set_xlim(0, 15.2)
        ax.set_ylim(-4, 80)
        ax.set_yticks([0, 20, 40, 60])
        ax.grid(True, color=GRID, lw=0.8)
        ax.set_axisbelow(True)
        for sp in ax.spines.values():
            sp.set_visible(False)
        ax.set_ylabel("frames / s" if c == 0 else "")
        if r == len(CALLS) - 1:
            ax.set_xlabel("time since mtl_start (s)")

        ax.text(
            t_call + 0.15,
            74,
            f"t = {t_call:.2f} s: the call",
            ha="left",
            va="center",
            fontsize=12,
            color=TXT,
        )
        logp = path[:-4] + ".log"
        drops = (
            re.findall(
                r"DEV\(1\): Status: rx_hw_dropped_packets (\d+)", open(logp).read()
            )
            if os.path.exists(logp)
            else []
        )
        if dead:
            res = (
                f"✖  never returns: blocked {float(meta['blocked_s']):.1f} s\n"
                "    RX scheduler stuck: RX A and RX B 0 fps"
            )
            col = CRIT
            sub = "MTL stat dump: rx_hw_dropped_packets " + (
                f"{int(drops[-1]):,}" if drops else "-"
            )
        else:
            res = (
                f"✔  returns {meta.get('result')} after {float(meta['call_us']):.0f} µs\n"
                "    RX A and RX B keep 60 fps"
            )
            col = GOOD
            sub = (
                f"later, from the main thread: stats {meta.get('main_stats')}, "
                f"update_source {meta.get('main_update')}, free 0"
            )
        ax.text(
            t_call + 0.7,
            38,
            res,
            ha="left",
            va="center",
            fontsize=12.5,
            color=TXT,
            linespacing=1.5,
            bbox=dict(boxstyle="round,pad=0.4", fc=BG, ec=col, lw=2.5),
        )
        ax.text(
            t_call + 0.7, 15, sub, ha="left", va="center", fontsize=11.5, color=TXT2
        )

leg = fig.legend(
    handles=handles,
    loc="center",
    bbox_to_anchor=(0.5, 0.765),
    ncol=3,
    fontsize=12.5,
    facecolor=BG,
    edgecolor=GRID,
    labelcolor=TXT,
    framealpha=1,
    handlelength=3,
)
leg.get_frame().set_linewidth(1.5)

fig.savefig(OUT, facecolor=BG)
print("wrote", OUT)
