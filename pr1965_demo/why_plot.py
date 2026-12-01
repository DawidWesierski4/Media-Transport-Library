#!/usr/bin/env python3
"""PR #1965: where the TX scheduler spends its cycles at saturation (perf record x cycles)."""

from common import (
    BG,
    GRID,
    MAIN,
    PR,
    TXT,
    TXT2,
    med,
    per_packet,
    plt,
    report,
    steady,
    style_rc,
)

style_rc()

GROUPS = [  # name, color, test on the symbol
    (
        "RL transmitter\n(st_video_transmitter.c)",
        "#e24d8b",
        lambda s: s.startswith(("_video_trs", "video_trs", "video_burst", "__fmodf")),
    ),
    (
        "builder\n(st_tx_video_session.c)",
        "#9887ef",
        lambda s: s.startswith(("tv_", "tvs_")),
    ),
    (
        "NIC driver TX\n(iavf, DPDK)",
        "#5c5c5c",
        lambda s: s.startswith(
            ("ci_xmit", "iavf_", "tx_dpdk", "dev_tx", "rte_eth", "mt_txq")
        ),
    ),
]
BUILDS = [("without", "main", MAIN), ("with", "PR", PR)]


def cycles_per_packet(key):
    return med(steady(per_packet("sat1_" + key, "cycles")))


fig = plt.figure(figsize=(20, 11))
fig.text(
    0.04,
    0.965,
    "PR #1965: where one saturated TX scheduler spends its cycles, a video packet",
    fontsize=23,
    fontweight="bold",
    va="top",
)
fig.text(
    0.04,
    0.915,
    "Xeon Gold 6348 at 2.0 GHz · 24 × st20 1080p59.94, RL pacing, all on one TX scheduler · "
    "perf record of the mtl_sch thread, 10 s · share × the cycles a packet of perf stat",
    fontsize=13.5,
    color=TXT2,
    va="top",
)

# ---- left: stacked groups ----
ax = fig.add_axes([0.06, 0.12, 0.38, 0.68])
for j, (key, label, _) in enumerate(BUILDS):
    rep, cpp = report("why_" + key), cycles_per_packet(key)
    base = 0.0
    for gname, gcol, test in GROUPS:
        val = sum(v for s, v in rep.items() if test(s)) * cpp
        ax.bar(
            j,
            val,
            bottom=base,
            color=gcol,
            edgecolor=BG,
            linewidth=2,
            width=0.55,
            label=gname if j == 0 else None,
        )
        ax.text(
            j,
            base + val / 2,
            f"{val:.0f}",
            ha="center",
            va="center",
            fontsize=14,
            color=TXT,
        )
        base += val
    rest = cpp - base
    ax.bar(
        j,
        rest,
        bottom=base,
        color="#2e2e2e",
        edgecolor=BG,
        linewidth=2,
        width=0.55,
        label="other (each < 0.3 %)" if j == 0 else None,
    )
    ax.text(
        j,
        cpp + 4,
        f"{cpp:.0f} cycles",
        ha="center",
        va="bottom",
        fontsize=14,
        color=TXT,
        fontweight="bold",
    )
ax.set_xticks([0, 1])
ax.set_xticklabels([b[1] for b in BUILDS], fontsize=15)
ax.set_xlim(-0.6, 2.6)
ax.set_ylabel("CPU cycles a video packet")
ax.set_title("by part of the TX path", loc="left", fontsize=15)
ax.grid(True, axis="y", color=GRID, lw=0.8)
ax.set_axisbelow(True)
for sp in ax.spines.values():
    sp.set_visible(False)
ax.legend(
    loc="upper right",
    fontsize=12.5,
    facecolor=BG,
    edgecolor=GRID,
    labelcolor=TXT,
    framealpha=1,
    labelspacing=1.1,
)

# ---- right: the transmitter functions ----
ax = fig.add_axes([0.58, 0.12, 0.38, 0.68])
reps = {k: report("why_" + k) for k, _, _ in BUILDS}
cpps = {k: cycles_per_packet(k) for k, _, _ in BUILDS}
syms = sorted(
    {s for r in reps.values() for s in r if GROUPS[0][2](s)},
    key=lambda s: -max(reps[k].get(s, 0) * cpps[k] for k in reps),
)
y = list(range(len(syms)))
for j, (key, label, col) in enumerate(BUILDS):
    vals = [reps[key].get(s, 0) * cpps[key] for s in syms]
    ax.barh(
        [v + (j - 0.5) * 0.38 for v in y],
        vals,
        height=0.36,
        color=col,
        edgecolor=BG,
        label=label,
    )
    for yy, v in zip(y, vals):
        if v:
            ax.text(
                v + 0.6,
                yy + (j - 0.5) * 0.38,
                f"{v:.1f}",
                va="center",
                fontsize=11.5,
                color=TXT,
            )
        else:
            ax.text(
                0.6,
                yy + (j - 0.5) * 0.38,
                "gone" if key == "with" else "—",
                va="center",
                fontsize=11.5,
                color=TXT2,
            )
ax.set_yticks(y)
ax.set_yticklabels(
    [s.replace(".constprop.0", "").replace(".isra.0", "") for s in syms], fontsize=12.5
)
ax.invert_yaxis()
ax.set_xlabel("CPU cycles a video packet")
tot = {k: sum(reps[k].get(s, 0) for s in syms) * cpps[k] for k in reps}
ax.set_title(
    f"RL transmitter functions: {tot['without']:.0f} → {tot['with']:.0f} cycles a packet "
    f"({(tot['with'] / tot['without'] - 1) * 100:+.0f} %)",
    loc="left",
    fontsize=15,
)
ax.grid(True, axis="x", color=GRID, lw=0.8)
ax.set_axisbelow(True)
for sp in ax.spines.values():
    sp.set_visible(False)
ax.legend(
    loc="lower right",
    fontsize=13,
    facecolor=BG,
    edgecolor=GRID,
    labelcolor=TXT,
    framealpha=1,
)
fig.text(
    0.58,
    0.04,
    "The PR makes some helpers noinline, so code moves between functions: compare the sum.",
    fontsize=12,
    color=TXT2,
)

for ext in ("png", "svg"):
    fig.savefig(f"pr1965_why.{ext}", facecolor=BG, dpi=110)
print("wrote pr1965_why", tot, cpps)
