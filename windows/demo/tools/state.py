#!/usr/bin/env python3
"""state.py: print the demo state of the RX dashboard (through the tunnel) and the TX peer."""

import json
import sys
import urllib.request

u = sys.argv[1] if len(sys.argv) > 1 else "http://localhost:8080/api/state"
d = json.load(
    urllib.request.build_opener(urllib.request.ProxyHandler({})).open(u, timeout=5)
)
s = d["self"]
t = (d.get("peer_json") or {}).get("self", {})
for n, x in (("rx", s), ("tx", t)):
    p = x.get("ptp") or {}
    print(
        n,
        x.get("phase"),
        "rate",
        x.get("rate_gbps"),
        "ptp",
        {k: p.get(k) for k in ("delta_avg", "delta_min", "delta_max", "gm", "locked")},
        "sch",
        [(c["lcore"], c["tasklets"], c["loop"]) for c in x.get("sch", [])],
        x.get("message"),
    )
    ss = x.get("sessions") or {}
    print(
        "  sessions",
        {
            k: (round(v.get("fps", 0), 2), round(v.get("mbps", 0)))
            for k, v in sorted(ss.items(), key=lambda kv: int(kv[0]))
        },
    )
    print(
        "  lat",
        {
            k: (v["first_avg"], v["app_avg"])
            for k, v in (x.get("latency") or {}).items()
        },
        "inc",
        x.get("incomplete"),
    )
    for e in (x.get("errors") or [])[-3:]:
        print("  E", e[:200])
for c in (d.get("compliance") or [])[:3]:
    print("C", c)
