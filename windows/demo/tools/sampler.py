#!/usr/bin/env python3
"""sampler.py: one CSV row per MTL stat dump of the demo (through the tunnel), to measure the stalls.

  sampler.py [--url http://localhost:8080/api/state] [--out ~/mtl/work/win-demo/logs/stability-<start>.csv]
  sampler.py --summary FILE      # the jumps of a recorded run

Columns: utc, rx/tx Gb/s, RX fps min/avg, RX NIC drops, incomplete frames, TX late events,
PTP avg/min/max of RX and TX (ns), core round of RX and TX (ns), DSA copies, watchdog restarts, stall tools.
"""

import argparse
import csv
import json
import os
import sys
import time
import urllib.request
from datetime import datetime, timezone

COLS = [
    "utc",
    "rx_gbps",
    "tx_gbps",
    "rx_fps_min",
    "rx_fps_avg",
    "rx_hw_drops",
    "rx_incomplete",
    "tx_late",
    "rx_ptp_avg",
    "rx_ptp_min",
    "rx_ptp_max",
    "tx_ptp_avg",
    "tx_ptp_min",
    "tx_ptp_max",
    "rx_round_ns",
    "tx_round_ns",
    "dsa_copies",
    "restarts",
    "stall_tools",
]


def last(h, k):
    a = (h or {}).get(k) or []
    return a[-1] if a else None


def row(d):
    rx = d["self"]
    tx = (d.get("peer_json") or {}).get("self") or {}
    fps = [s.get("fps", 0) for s in (rx.get("sessions") or {}).values()]
    top = lambda x: max((c["loop"] for c in (x.get("sch") or [])), default=None)
    p = lambda x, k: (x.get("ptp") or {}).get(k)
    return {
        "utc": datetime.now(timezone.utc).isoformat(timespec="seconds"),
        "rx_gbps": rx.get("rate_gbps"),
        "tx_gbps": tx.get("rate_gbps"),
        "rx_fps_min": round(min(fps), 2) if fps else None,
        "rx_fps_avg": round(sum(fps) / len(fps), 2) if fps else None,
        "rx_hw_drops": last(rx.get("hist"), "drops"),
        "rx_incomplete": last(rx.get("hist"), "inc"),
        "tx_late": last(tx.get("hist"), "late"),
        "rx_ptp_avg": p(rx, "delta_avg"),
        "rx_ptp_min": p(rx, "delta_min"),
        "rx_ptp_max": p(rx, "delta_max"),
        "tx_ptp_avg": p(tx, "delta_avg"),
        "tx_ptp_min": p(tx, "delta_min"),
        "tx_ptp_max": p(tx, "delta_max"),
        "rx_round_ns": top(rx),
        "tx_round_ns": top(tx),
        "dsa_copies": sum(
            x.get("completed", 0) for x in (rx.get("dma") or {}).values()
        ),
        "restarts": rx.get("recoveries"),
        "stall_tools": "+".join(
            (rx.get("stall_tools") or []) + (tx.get("stall_tools") or [])
        ),
    }


def summary(path, big=10000):
    rows = list(csv.DictReader(open(path)))
    f = lambda r, k: float(r[k]) if r.get(k) not in (None, "", "None") else 0.0
    jumps = [r for r in rows if f(r, "rx_hw_drops") > big]
    dur = len(rows) * 2
    print(
        f"{path}: {len(rows)} dumps (~{dur // 60} min), {len(jumps)} jumps (RX NIC drops > {big} per dump)"
    )
    if rows:
        print(
            f"  RX fps min over the run {min(f(r, 'rx_fps_min') for r in rows):.2f}, incomplete frames {sum(f(r, 'rx_incomplete') for r in rows):.0f}, "
            f"TX late events {sum(f(r, 'tx_late') for r in rows):.0f}, restarts {max(f(r, 'restarts') for r in rows):.0f}"
        )
    gaps = []
    prev = None
    for r in jumps:
        t = datetime.fromisoformat(r["utc"])
        gaps.append((t - prev).total_seconds() if prev else None)
        prev = t
        print(
            f"  {r['utc']}  drops {f(r, 'rx_hw_drops'):>8.0f}  inc {f(r, 'rx_incomplete'):>4.0f}  rx fps min {f(r, 'rx_fps_min'):5.2f}  "
            f"tx late {f(r, 'tx_late'):3.0f}  ptp rx [{f(r, 'rx_ptp_min'):.0f}, {f(r, 'rx_ptp_max'):.0f}]  tools {r['stall_tools'] or '-'}"
        )
    g = [x for x in gaps if x]
    if g:
        print(
            f"  gaps between jumps (s): min {min(g):.0f} median {sorted(g)[len(g) // 2]:.0f} max {max(g):.0f}"
        )


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--url", default="http://localhost:8080/api/state")
    ap.add_argument(
        "--out",
        default=os.path.expanduser(
            f"~/mtl/work/win-demo/logs/stability-{datetime.now():%Y%m%d-%H%M}.csv"
        ),
    )
    ap.add_argument("--summary")
    a = ap.parse_args()
    if a.summary:
        return summary(a.summary)
    opener = urllib.request.build_opener(urllib.request.ProxyHandler({}))
    new = not os.path.exists(a.out)
    with open(a.out, "a", newline="") as fh:
        w = csv.DictWriter(fh, fieldnames=COLS)
        if new:
            w.writeheader()
        seen = None
        while True:
            try:
                d = json.load(opener.open(a.url, timeout=5))
                stamp = last(d["self"].get("hist"), "t")
                if stamp != seen:
                    seen = stamp
                    w.writerow(row(d))
                    fh.flush()
            except Exception as e:  # the server can restart; keep sampling
                print("sample failed:", e, file=sys.stderr, flush=True)
            time.sleep(1)


if __name__ == "__main__":
    main()
