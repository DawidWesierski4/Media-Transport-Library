"""Shared loaders and numbers of the PR #1965 plots."""

import os
import re
import statistics as st

import matplotlib

matplotlib.use("Agg")
import matplotlib.pyplot as plt  # noqa: E402,F401

RUNS = "runs"
FPS = 59.94
BG, PANEL, GRID = "#191919", "#202020", "#383838"
TXT, TXT2 = "#efefef", "#9c9c9c"
MAIN, PR = "#338ced", "#00a888"
GOOD, CRIT, WARN = "#0aac23", "#dc3c3d", "#fbb315"
BUILDS = [("without", "main 91c53930", MAIN), ("with", "PR ceca5800", PR)]


def style_rc():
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


def style(ax, ylabel, xlabel="time (s)"):
    ax.grid(True, color=GRID, lw=0.8)
    ax.set_axisbelow(True)
    for sp in ax.spines.values():
        sp.set_visible(False)
    ax.set_ylabel(ylabel)
    if xlabel:
        ax.set_xlabel(xlabel)


def med(xs):
    xs = [x for x in xs if x is not None]
    return st.median(xs) if xs else float("nan")


def load(name):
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


def thr(name):
    """{event: {t: count}} of perf stat -t -I"""
    path = os.path.join(RUNS, name + ".thr.csv")
    out = {}
    if not os.path.exists(path):
        return out
    for line in open(path):
        f = line.strip().split(",")
        if len(f) < 4 or line.startswith("#"):
            continue
        try:
            out.setdefault(f[3], {})[round(float(f[0]))] = float(f[1])
        except ValueError:
            pass
    return out


def per_packet(name, event):
    """event count of the TX scheduler thread per video packet, per second"""
    run, ev = load(name), thr(name).get(event, {})
    if not run:
        return []
    out = []
    for t, pps in rate(run, "tx_video_pkts"):
        if pps > 0 and round(t) in ev:
            out.append((t, ev[round(t)] / pps))
    return out


def report(name):
    d = {}
    path = os.path.join(RUNS, name + ".report")
    if not os.path.exists(path):
        return d
    for line in open(path):
        m = re.match(r"\s*([\d.]+)%\s+\[\.\]\s+(\S+)", line)
        if m:
            d[m.group(2)] = float(m.group(1)) / 100
    return d


def step_ratios(run):
    rows, acc = run["rows"], {}
    for i in range(1, len(rows)):
        a = int(rows[i]["active"])
        if int(rows[i - 1]["active"]) != a:
            continue
        d, s = acc.get(a, (0.0, 0.0))
        acc[a] = (
            d + rows[i]["tx_frames"] - rows[i - 1]["tx_frames"],
            s + a * FPS * (rows[i]["t_s"] - rows[i - 1]["t_s"]),
        )
    return {a: d / s for a, (d, s) in acc.items() if s}


def held(run, need=0.98):
    """the most sessions whose frames went out on time (>= 98 %); a short dip below it at
    fewer sessions does not count"""
    return max((a for a, r in step_ratios(run).items() if r >= need), default=0)


def reps(prefix, key, n=3):
    return [r for r in (load(f"{prefix}{i}_{key}") for i in range(1, n + 1)) if r]


def steady(pts, t0=8, t1=17):
    """the seconds after the warm-up and before the last, partial perf second"""
    return [v for t, v in pts if t0 <= t <= t1]


def summary():
    s = {}
    for key, _, _ in BUILDS:
        sat = reps("sat", key)
        s[key] = {
            "mpps": med([med(steady(rate(r, "tx_video_pkts", 1e6))) for r in sat]),
            "mpps_all": [med(steady(rate(r, "tx_video_pkts", 1e6))) for r in sat],
            "port_mpps": med([med(steady(rate(r, "port_tx_pkts", 1e6))) for r in sat]),
            "fps": med([med(steady(rate(r, "tx_frames"))) for r in sat]),
            "ipp": med(
                [
                    med(steady(per_packet(f"sat{i}_{key}", "instructions")))
                    for i in (1, 2, 3)
                ]
            ),
            "cpp": med(
                [med(steady(per_packet(f"sat{i}_{key}", "cycles"))) for i in (1, 2, 3)]
            ),
            "loop": med([med(r["sch_loop_ns"] for r in x["rows"][3:]) for x in sat]),
            "held": [held(r) for r in reps("ramp", key)],
        }
        pac = reps("pacing", key, 2)
        n = sum(sum(r[k] for r in x["rows"][1:]) for x in pac for k in ("tp_narrow",))
        w = sum(sum(r["tp_wide"] for r in x["rows"][1:]) for x in pac)
        f = sum(sum(r["tp_failed"] for r in x["rows"][1:]) for x in pac)
        tot = n + w + f
        s[key].update(
            {
                "narrow_pct": 100.0 * n / tot if tot else float("nan"),
                "failed_pct": 100.0 * f / tot if tot else float("nan"),
                "frames_tp": tot,
                "vrx_min": min(
                    (r["vrx_min"] for x in pac for r in x["rows"][1:]), default=0
                ),
                "vrx_max": max(
                    (r["vrx_max"] for x in pac for r in x["rows"][1:]), default=0
                ),
                "cinst_max": max(
                    (r["cinst_max"] for x in pac for r in x["rows"][1:]), default=0
                ),
                "vrx_min_med": med(r["vrx_min"] for x in pac for r in x["rows"][1:]),
                "rx_fps": med([med(v for _, v in rate(x, "rx_frames")) for x in pac]),
            }
        )
    return s
