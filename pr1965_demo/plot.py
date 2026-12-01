#!/usr/bin/env python3
"""PR #1965: the timeline, with the description of the change (SVG and PNG)."""

import sys

from common import (
    BG,
    BUILDS,
    CRIT,
    FPS,
    GOOD,
    GRID,
    TXT,
    TXT2,
    WARN,
    load,
    med,
    per_packet,
    plt,
    rate,
    reps,
    style,
    style_rc,
    summary,
)

OUT = sys.argv[1] if len(sys.argv) > 1 else "pr1965_timeline"
style_rc()
S = summary()

# narrow sender limits of ST 2110-21:2022 7.1.2 (p12), R_ACTIVE of 6.3.2 (p7)
T_FRAME = 1001 / 60000
pac = load("pacing1_without")
N_PACKETS = round(
    (pac["rows"][-1]["tx_video_pkts"] - pac["rows"][1]["tx_video_pkts"])
    / (pac["rows"][-1]["tx_frames"] - pac["rows"][1]["tx_frames"])
)
VRX_FULL = max(int(1500 * 8 / 1500), int(N_PACKETS / (27000 * T_FRAME)))
C_MAX = max(4, int(N_PACKETS / (43200 * (1080 / 1125) * T_FRAME)))

FW, FH = 20, 28.6
fig = plt.figure(figsize=(FW, FH))


def fy(inch):
    return 1 - inch / FH


def axes(x0, top, w, h):
    return fig.add_axes([x0, fy(top + h), w, h / FH])


fig.text(
    0.04,
    fy(0.45),
    "PR #1965 on Ice Lake: the CPU cost of st20 rate-limit (RL) pacing",
    fontsize=23,
    fontweight="bold",
    va="top",
)
fig.text(
    0.04,
    fy(0.95),
    "Xeon Gold 6348 (Ice Lake-SP) · E810-C VF → VF on one PF · st20 1080p59.94 4:2:2 10 bit, frame level, "
    "static frames, RL pacing\nmain 91c53930 vs PR head ceca5800 (8 commits) · the PR author measured on "
    "a Xeon 8480+ and a Xeon 6 6767P",
    fontsize=13,
    color=TXT2,
    va="top",
    linespacing=1.45,
)
what = [
    (
        "What changes",
        "the TX scheduler builds and paces each RL session (st_tx_video_session.c builder, "
        "st_video_transmitter.c transmitter). The PR removes work\nit repeated for nothing: a TSC read per builder "
        "visit, the release-scan call with no target held, the reclaim batch time per burst,\ncatch-up passes over "
        "ports with nothing to send, and the x87 / fmodf pad check. One fix: the visit that opens the warm-up window\n"
        "also reclaims a due batch.",
    ),
    (
        "PR's claim",
        "the pacing decisions do not change. One scheduler capped at 2.0 GHz sends +2.5 % to +2.7 % "
        "Mpps at saturation (Xeon 8480+, E810).",
    ),
    (
        "This page",
        "the same capacity test on Ice Lake (all TX sessions on one scheduler, CPUs of the MTL lcores "
        "at 2.0 GHz), and the pacing\non the wire at a light load, from MTL's RX timing parser with NIC timestamps "
        "(ST 2110-21:2022 §6.6.1 p10, §6.6.2 p11, §7.1.2 p12).",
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
    handlelength=3,
)


def section(top, text):
    fig.text(0.04, fy(top), text, fontsize=16, fontweight="bold", va="top")


def endlabel(ax, x, y, text, col):
    ax.text(
        x + 0.4,
        y,
        text,
        color=TXT,
        fontsize=12,
        va="center",
        bbox=dict(boxstyle="round,pad=0.2", fc=BG, ec=col, lw=2),
    )


# ---- row 1: saturated ----
T1 = 5.2
section(
    T1,
    "1 · Saturated: 24 sessions on ONE TX scheduler at 2.0 GHz, more than it can send · 3 runs a build, "
    "in turn",
)
ax = axes(L, T1 + 0.8, PW, PH)
ax2 = axes(R, T1 + 0.8, PW, PH)
for key, label, col in BUILDS:
    for i, run in enumerate(reps("sat", key)):
        xs, ys = zip(*rate(run, "tx_video_pkts", 1e6))
        ax.plot(
            xs,
            ys,
            color=col,
            lw=3.5 if i == 0 else 1.5,
            alpha=1 if i == 0 else 0.75,
            label=label if i == 0 else None,
            solid_capstyle="round",
        )
        pp = per_packet(f"sat{i + 1}_{key}", "instructions")
        if pp:
            px, py = zip(*pp)
            ax2.plot(
                px,
                py,
                color=col,
                lw=3.5 if i == 0 else 1.5,
                alpha=1 if i == 0 else 0.75,
                solid_capstyle="round",
            )
    endlabel(ax, 20.2, S[key]["mpps"], f"{S[key]['mpps']:.3f}", col)
    endlabel(ax2, 18.2, S[key]["ipp"], f"{S[key]['ipp']:.0f}", col)
d = (S["with"]["mpps"] / S["without"]["mpps"] - 1) * 100
lo = min(S[k]["mpps"] for k in ("without", "with"))
ax.axvspan(8, 17, color=TXT2, alpha=0.07, lw=0)
ax.text(8.2, lo * 0.962, "medians: 8-17 s (after the warm-up)", color=TXT2, fontsize=11)
ax.set_title(
    f"video packets sent a second (Mpps)   {d:+.1f} %",
    loc="left",
    fontsize=14,
    color=GOOD if d > 0.5 else (CRIT if d < -0.5 else TXT),
)
style(ax, "Mpps")
ax.set_xlim(0, 22.5)
lo = min(S[k]["mpps"] for k in ("without", "with"))
ax.set_ylim(lo * 0.96, lo * 1.05)
ax.legend(loc="lower left", **LEG)
di = (S["with"]["ipp"] / S["without"]["ipp"] - 1) * 100
ax2.set_title(
    f"instructions of the TX scheduler thread a video packet   {di:+.1f} %",
    loc="left",
    fontsize=14,
    color=GOOD if di < -0.5 else (CRIT if di > 0.5 else TXT),
)
style(ax2, "instructions / packet")
ax2.set_xlim(0, 20.5)

# ---- row 2: ramp + table ----
T2 = T1 + 6.0
section(
    T2,
    "2 · Sessions one TX core sends on time (>= 98 % of the frames) · one more session every 3 s, "
    "at 2.0 GHz · 3 runs a build",
)
ax = axes(L, T2 + 0.8, PW, PH)
drawn = False
for key, label, col in BUILDS:
    h = S[key]["held"]
    for i, run in enumerate(reps("ramp", key)):
        if not drawn:
            xs = [r["t_s"] for r in run["rows"]]
            ax.step(
                xs,
                [r["active"] * FPS for r in run["rows"]],
                where="post",
                color=TXT2,
                lw=2,
                ls=(0, (2, 2)),
                label="wanted: sessions × 59.94",
            )
            last = None
            for r in run["rows"]:
                if int(r["active"]) != last:
                    last = int(r["active"])
                    ax.text(
                        r["t_s"] + 0.2,
                        r["active"] * FPS + 12,
                        str(last),
                        color=TXT2,
                        fontsize=10.5,
                    )
            drawn = True
        xs, ys = zip(*rate(run, "tx_frames"))
        ax.plot(
            xs,
            ys,
            color=col,
            lw=3.2 if i == 0 else 1.4,
            alpha=1 if i == 0 else 0.8,
            label=(
                f"{label}: on time up to {' / '.join(map(str, h))}" if i == 0 else None
            ),
            solid_capstyle="round",
        )
ax.set_title("frames a second the TX sends (all sessions)", loc="left", fontsize=14)
style(ax, "frames / s")
ax.legend(loc="upper left", **LEG)

axt = axes(R, T2 + 0.8, PW + 0.05, PH)
axt.axis("off")
rows = [("medians", "main", "PR", "change")]


def row(name, a, b, fmt, unit=""):
    rows.append(
        (
            name,
            fmt.format(a) + unit,
            fmt.format(b) + unit,
            f"{(b / a - 1) * 100:+.1f} %" if a else "",
        )
    )


m, p = S["without"], S["with"]
row("saturated video Mpps (3 runs)", m["mpps"], p["mpps"], "{:.3f}")
row("saturated port Mpps (with pads)", m["port_mpps"], p["port_mpps"], "{:.3f}")
row("saturated frames / s", m["fps"], p["fps"], "{:.0f}")
row("instructions / video packet", m["ipp"], p["ipp"], "{:.0f}")
row("cycles / video packet", m["cpp"], p["cpp"], "{:.0f}")
rows.append(
    (
        "sessions on time (3 ramps)",
        " / ".join(map(str, m["held"])),
        " / ".join(map(str, p["held"])),
        "",
    )
)
rows.append(
    (
        "pacing · frames narrow",
        f"{m['narrow_pct']:.1f} %",
        f"{p['narrow_pct']:.1f} %",
        "",
    )
)
rows.append(
    (
        "pacing · VRX min … max",
        f"{m['vrx_min']:.0f} … {m['vrx_max']:.0f}",
        f"{p['vrx_min']:.0f} … {p['vrx_max']:.0f}",
        f"VRX_FULL {VRX_FULL}",
    )
)
rows.append(
    (
        "pacing · C_inst max",
        f"{m['cinst_max']:.0f}",
        f"{p['cinst_max']:.0f}",
        f"C_MAX {C_MAX}",
    )
)
rows.append(
    (
        "pacing · RX frames / s (8 sessions)",
        f"{m['rx_fps']:.0f}",
        f"{p['rx_fps']:.0f}",
        "",
    )
)
yy = 1.0
for k, r in enumerate(rows):
    for x, cell in zip((0.0, 0.52, 0.68, 0.84), r):
        axt.text(
            x,
            yy,
            cell,
            fontsize=12.5,
            va="top",
            transform=axt.transAxes,
            color=TXT2 if k == 0 else TXT,
            fontweight="bold" if k == 0 else "normal",
        )
    yy -= 0.085

# ---- row 3: pacing ----
T3 = T2 + 6.0
section(
    T3,
    f"3 · Pacing at a light load: 8 sessions, normal clock · RX timing parser, NIC timestamps · "
    f"N_PACKETS {N_PACKETS} a frame",
)
ax = axes(L, T3 + 0.8, PW, PH)
ax2 = axes(R, T3 + 0.8, PW, PH)
for key, label, col in BUILDS:
    for i, run in enumerate(reps("pacing", key, 2)):
        rr = run["rows"][1:]
        xs = [r["t_s"] for r in rr]
        tot = [r["tp_narrow"] + r["tp_wide"] + r["tp_failed"] for r in rr]
        ax.plot(
            xs,
            [100 * r["tp_narrow"] / t if t else 0 for r, t in zip(rr, tot)],
            color=col,
            lw=3.2 if i == 0 else 1.4,
            alpha=1 if i == 0 else 0.8,
            label=label if i == 0 else None,
        )
        ax2.plot(
            xs,
            [r["vrx_min"] for r in rr],
            color=col,
            lw=3.2 if i == 0 else 1.4,
            alpha=1 if i == 0 else 0.8,
            label=f"{label} VRX min" if i == 0 else None,
        )
        ax2.plot(
            xs,
            [r["vrx_max"] for r in rr],
            color=col,
            lw=3.2 if i == 0 else 1.4,
            ls=(0, (4, 2)),
            alpha=1 if i == 0 else 0.8,
            label=f"{label} VRX max" if i == 0 else None,
        )
        ax2.plot(
            xs,
            [r["cinst_max"] for r in rr],
            color=col,
            lw=2 if i == 0 else 1,
            ls=(0, (1, 2)),
            alpha=1 if i == 0 else 0.8,
            label=f"{label} C_inst max" if i == 0 else None,
        )
ax.set_title(
    "frames the timing parser rates narrow, % a second", loc="left", fontsize=14
)
style(ax, "% of frames")
ax.set_ylim(0, 105)
ax.legend(loc="lower left", **LEG)
ax2.axhline(VRX_FULL, color=TXT2, lw=1.5, ls=(0, (3, 3)))
ax2.axhline(0, color=TXT2, lw=1.5, ls=(0, (3, 3)))
ax2.axhline(C_MAX, color=TXT2, lw=1, ls=(0, (1, 3)))
ax2.text(
    0.3, VRX_FULL + 0.3, f"VRX_FULL = {VRX_FULL} (§7.1.2)", color=TXT2, fontsize=11
)
ax2.text(0.3, C_MAX + 0.3, f"C_MAX = {C_MAX} (§7.1.2)", color=TXT2, fontsize=11)
ax2.text(
    0.3, 0.3, "VRX = 0: the bucket must not underflow (§6.6.2)", color=TXT2, fontsize=11
)
ax2.set_title(
    "the worst VRX and C_inst of the frames of each second (packets)",
    loc="left",
    fontsize=14,
)
style(ax2, "packets")
ax2.set_ylim(-6, 12)
ax2.text(
    19.8,
    -5.5,
    f"single frames lower: main {m['vrx_min']:.0f}, PR {p['vrx_min']:.0f} (off the scale)",
    color=TXT2,
    fontsize=11,
    ha="right",
)
ax2.legend(loc="lower right", ncol=2, **LEG)

# ---- verdicts ----
v = []
runs_m = ", ".join(f"{x:.3f}" for x in m["mpps_all"])
runs_p = ", ".join(f"{x:.3f}" for x in p["mpps_all"])
dm = (p["mpps"] / m["mpps"] - 1) * 100
v.append(
    (
        GOOD if dm > 0.5 else WARN,
        "✔" if dm > 0.5 else "≈",
        f"Saturated, one TX core at 2.0 GHz: {m['mpps']:.3f} → {p['mpps']:.3f} Mpps of video ({dm:+.1f} %; "
        f"runs: main {runs_m}, PR {runs_p}). "
        f"The PR claims +2.5 %.",
    )
)
di = (p["ipp"] / m["ipp"] - 1) * 100
v.append(
    (
        GOOD if di < -0.5 else WARN,
        "✔" if di < -0.5 else "≈",
        f"The TX scheduler thread runs {m['ipp']:.0f} → {p['ipp']:.0f} instructions a video packet ({di:+.1f} %).",
    )
)
hm, hp = med(m["held"]), med(p["held"])
v.append(
    (
        GOOD if hp > hm else WARN,
        "✔" if hp > hm else "≈",
        f"Sessions one TX core sends on time at 2.0 GHz: main {' / '.join(map(str, m['held']))}, "
        f"PR {' / '.join(map(str, p['held']))} (a session is about 4 % of the core here).",
    )
)
same = (
    abs(p["narrow_pct"] - m["narrow_pct"]) < 5 and abs(p["vrx_min"] - m["vrx_min"]) <= 2
)
v.append(
    (
        GOOD if same else CRIT,
        "✔" if same else "✖",
        f"Pacing at 8 sessions: frames narrow {m['narrow_pct']:.1f} % → {p['narrow_pct']:.1f} %, VRX "
        f"{m['vrx_min']:.0f}…{m['vrx_max']:.0f} → {p['vrx_min']:.0f}…{p['vrx_max']:.0f}, C_inst max "
        f"{m['cinst_max']:.0f} → {p['cinst_max']:.0f}: {'the same' if same else 'NOT the same'} on both builds.\n"
        f"      The parser's absolute numbers are not a wire verdict here: the RX NIC clock and the clock of "
        f"the TX pacing are not synced (no PTP).",
    )
)
yv = T3 + 6.2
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

for ext in ("svg", "png"):
    fig.savefig(f"{OUT}.{ext}", facecolor=BG, dpi=100)
print(
    "wrote",
    OUT,
    {k: {a: b for a, b in s.items() if not isinstance(b, list)} for k, s in S.items()},
)
print(
    "held",
    {k: s["held"] for k, s in S.items()},
    "N_PACKETS",
    N_PACKETS,
    "VRX_FULL",
    VRX_FULL,
    "C_MAX",
    C_MAX,
)
