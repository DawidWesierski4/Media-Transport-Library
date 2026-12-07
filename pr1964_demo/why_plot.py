#!/usr/bin/env python3
"""Why the RX scheduler loop of PR #1964 is 4x longer: ramp data + profile + stall counters."""

import re
import statistics as st

import matplotlib

matplotlib.use("Agg")
import matplotlib.pyplot as plt  # noqa: E402

BG, PANEL, GRID = "#191919", "#202020", "#383838"
TXT, TXT2 = "#efefef", "#9c9c9c"
MAIN, PR, NONT = "#338ced", "#00a888", "#d28e05"
CRIT = "#dc3c3d"
FPS = 59.94
PKT_S = 8 * FPS * 4320  # packets a second at 8 x 1080p59.94, 4320 packets a frame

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
    for line in open(f"runs/{name}.csv"):
        line = line.strip()
        if line.startswith("t_s"):
            hdr = line.split(",")
        elif line and not line.startswith("#"):
            rows.append(dict(zip(hdr, map(float, line.split(",")))))
    return rows


def steps(rows):
    """{sessions: (loop ns at the end of the step, delivered/sent)}"""
    acc = {}
    for i in range(1, len(rows)):
        a = int(rows[i]["active"])
        if int(rows[i - 1]["active"]) != a:
            continue
        d, s, loops = acc.get(a, (0.0, 0.0, []))
        loops.append(rows[i]["sch_loop_ns"])
        acc[a] = (
            d + rows[i]["rx_frames"] - rows[i - 1]["rx_frames"],
            s + a * FPS * (rows[i]["t_s"] - rows[i - 1]["t_s"]),
            loops,
        )
    return {a: (loops[-1], d / s) for a, (d, s, loops) in acc.items()}


def capacity(rows):
    held = 0
    for a, (_, r) in sorted(steps(rows).items()):
        if r < 0.95:
            break
        held = a
    return held


def stat(v):
    d = {}
    for line in open(f"runs/why_{v}.stat"):
        f = line.strip().split(",")
        if len(f) > 3 and not line.startswith("#"):
            try:
                d[f[2]] = float(f[0])
            except ValueError:
                pass
    return d


def rep(v):
    d = {}
    for line in open(f"runs/why_{v}.report"):
        m = re.match(r"\s*([\d.]+)%\s+\[\.\]\s+(\S+)", line)
        if m:
            d[m.group(2)] = float(m.group(1)) / 100
    return d


BUILDS = [
    ("without", "main", "main", MAIN),
    ("with", "PR", "pr", PR),
    ("with_no_nt", "PR + DISABLE_NT_CONVERT", "pr_no_nt", NONT),
]

fig = plt.figure(figsize=(20, 14.5))
fig.text(
    0.04,
    0.975,
    "Why the RX scheduler loop of PR #1964 is 4× longer at 8 sessions (571 → 2374 ns)",
    fontsize=23,
    fontweight="bold",
    va="top",
)
fig.text(
    0.04,
    0.943,
    "Xeon Gold 6348 (Ice Lake) · ST20P_RX_FLAG_PKT_CONVERT 1080p59.94 to yuv422p10le · "
    "avg loop = 1 s / scheduler loops (MTL stat)\nA loop is one pass over all tasklets; a pass "
    "takes the packets that wait, so a busier core makes fewer, longer passes.",
    fontsize=13.5,
    color=TXT2,
    va="top",
    linespacing=1.45,
)

# ---- A: loop vs sessions (ramps) ----
axA = fig.add_axes([0.06, 0.53, 0.40, 0.33])
axB = fig.add_axes([0.56, 0.53, 0.40, 0.33])
caps = {}
for key, label, _, col in BUILDS:
    per = {}
    cs = []
    for i in (1, 2, 3):
        rows = load(f"ramp{i}_{key}")
        cs.append(capacity(rows))
        for a, (loop, ratio) in steps(rows).items():
            if ratio >= 0.95:
                per.setdefault(a, []).append(loop)
    cap = st.median(cs)
    caps[key] = cap
    xs = sorted(per)
    ys = [st.median(per[a]) / 1000 for a in xs]
    axA.plot(
        xs,
        ys,
        color=col,
        lw=4,
        marker="o",
        ms=9,
        label=f"{label}: holds {cap:.0f}",
        solid_capstyle="round",
    )
    axB.plot(
        [a / cap * 100 for a in xs],
        ys,
        color=col,
        lw=4,
        marker="o",
        ms=9,
        label=label,
        solid_capstyle="round",
    )
axA.axvline(8, color=TXT2, lw=1.5, ls=(0, (3, 3)))
axA.text(
    8.1, 4.2, "8 sessions:\nthe 571 → 2374 ns\nrun of the page", color=TXT2, fontsize=12
)
axA.set_title(
    "A · loop length against sessions (all on one core, 3 ramps, only steps it holds)",
    loc="left",
    fontsize=14,
)
axA.set_xlabel("1080p59.94 sessions on the RX scheduler")
axA.set_ylabel("avg loop (µs)")
axB.set_title(
    "B · the same, against how full the core is (sessions / what it holds)",
    loc="left",
    fontsize=14,
)
axB.set_xlabel("load of the core (% of its capacity)")
axB.set_ylabel("avg loop (µs)")
for ax in (axA, axB):
    ax.grid(True, color=GRID, lw=0.8)
    ax.set_axisbelow(True)
    ax.set_ylim(bottom=0)
    for sp in ax.spines.values():
        sp.set_visible(False)
    ax.legend(
        loc="upper left",
        fontsize=12.5,
        facecolor=BG,
        edgecolor=GRID,
        labelcolor=TXT,
        framealpha=1,
    )
axB.text(
    0.98,
    0.06,
    "the three curves lie on one curve: the loop\ngrows with the load of the core, "
    "not with\nthe build. The PR only reaches the knee earlier.",
    transform=axB.transAxes,
    ha="right",
    fontsize=12.5,
    color=TXT,
    bbox=dict(boxstyle="round,pad=0.4", fc=BG, ec=GRID, lw=1.5),
)

# ---- C: cycles a packet, by function (profile x counters) ----
axC = fig.add_axes([0.06, 0.08, 0.40, 0.33])
GROUPS = [
    (
        "convert (into frame / into stage)",
        [
            "st20_rfc4175_422be10_to_yuv422p10le_avx512_vbmi",
            "st20_rfc4175_422be10_to_yuv422p10le_simd",
        ],
        "#338ced",
    ),
    (
        "rx_st20p_packet_convert: NT copy-out + partial memcpy",
        ["rx_st20p_packet_convert", "memcpy@plt", "__memmove_evex_unaligned_erms"],
        CRIT,
    ),
    (
        "RX tasklet, frame and slot work",
        [
            "rvs_pkt_rx_tasklet_handler",
            "rv_handle_frame_pkt",
            "mt_bitmap_test_and_set",
            "rv_slot_by_tmstamp.constprop.0",
        ],
        "#9887ef",
    ),
    ("mbuf free", ["rte_pktmbuf_free_bulk"], "#e24d8b"),
    (
        "NIC poll (also the empty polls)",
        [
            "iavf_recv_pkts_vec_avx2_flex_rxd",
            "iavf_recv_pkts_no_poll",
            "rx_dpdk_burst",
            "mt_rxq_burst",
            "sch_tasklet_func.isra.0",
        ],
        "#5c5c5c",
    ),
]
names = []
for j, (_, label, v, _) in enumerate(BUILDS):
    s, r = stat(v), rep(v)
    pkts = PKT_S * 8.0
    base = 0.0
    for gi, (gname, syms, gcol) in enumerate(GROUPS):
        val = sum(r.get(x, 0.0) for x in syms) * s["cycles"] / pkts
        axC.bar(
            j,
            val,
            bottom=base,
            color=gcol,
            edgecolor=BG,
            linewidth=2,
            width=0.6,
            label=gname if j == 0 else None,
        )
        if val > 40:
            axC.text(
                j,
                base + val / 2,
                f"{val:.0f}",
                ha="center",
                va="center",
                fontsize=12.5,
                color=TXT,
            )
        base += val
    names.append(label)
axC.set_xticks(range(len(names)))
axC.set_xticklabels([n.replace(" + ", "\n+ ") for n in names], fontsize=13)
axC.set_ylabel("CPU cycles a packet (~3.36 GHz)")
axC.set_title(
    "C · where the RX scheduler spends its cycles, a packet (perf profile × cycles)",
    loc="left",
    fontsize=14,
)
axC.grid(True, axis="y", color=GRID, lw=0.8)
axC.set_axisbelow(True)
for sp in axC.spines.values():
    sp.set_visible(False)
axC.set_xlim(-0.5, 7.6)
axC.text(
    7.55,
    80,
    "Each bar is 1 s of cycles / packets: the core always\n"
    "spins, so the bars are equal. Grey = NIC poll, mostly\n"
    "empty polls = the free time. The red NT copy-out\n"
    "of the PR eats it.",
    ha="right",
    va="bottom",
    fontsize=11.5,
    color=TXT,
    bbox=dict(boxstyle="round,pad=0.4", fc=BG, ec=GRID, lw=1.5),
)
axC.legend(
    loc="upper right",
    fontsize=11.5,
    facecolor=BG,
    edgecolor=GRID,
    labelcolor=TXT,
    framealpha=1,
)

# ---- D: stall counters a packet ----
axD = fig.add_axes([0.56, 0.08, 0.40, 0.33])
EV = [
    ("l1d_pend_miss.fb_full", "fill buffers full\n(L1 miss with no free buffer)"),
    ("resource_stalls.sb", "store buffer full"),
    ("cycle_activity.stalls_total", "all stall cycles"),
]
w = 0.26
for j, (_, label, v, col) in enumerate(BUILDS):
    s = stat(v)
    pkts = PKT_S * 8.0
    for k, (ev, _) in enumerate(EV):
        val = s[ev] / pkts
        axD.bar(
            k + (j - 1) * w,
            val,
            width=w,
            color=col,
            edgecolor=BG,
            linewidth=2,
            label=label if k == 0 else None,
        )
        axD.text(
            k + (j - 1) * w,
            val + 8,
            f"{val:.0f}",
            ha="center",
            va="bottom",
            fontsize=12,
            color=TXT,
        )
axD.set_xticks(range(len(EV)))
axD.set_xticklabels([e[1] for e in EV], fontsize=12.5)
axD.set_ylabel("stall cycles a packet")
axD.set_title(
    "D · stall counters of the RX scheduler thread, a packet (perf stat, 8 s)",
    loc="left",
    fontsize=14,
)
axD.grid(True, axis="y", color=GRID, lw=0.8)
axD.set_axisbelow(True)
for sp in axD.spines.values():
    sp.set_visible(False)
axD.legend(
    loc="upper left",
    fontsize=12.5,
    facecolor=BG,
    edgecolor=GRID,
    labelcolor=TXT,
    framealpha=1,
)

for ext in ("png", "svg"):
    fig.savefig(f"pr1964_why_loop.{ext}", facecolor=BG, dpi=110)
print("wrote pr1964_why_loop.png/.svg", caps)
