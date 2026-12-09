#!/usr/bin/env python3
"""compliance_loop.py: each INTERVAL s, capture one demo stream on the dev host
(netsniff-ng, hardware timestamps, capture.sh of dev4dw), check RTP loss and
rate, POST the result to the demo dashboard, then send the pcap to EBU LIST
and POST its ST 2110-21 verdict. Streams are taken in turn.

  compliance_loop.py [--rx 10.211.116.148] [--streams 15] [--interval 300] [--seconds 1] [--no-ebu]
"""

import argparse
import json
import os
import subprocess
import sys
import time
import urllib.request
from datetime import datetime, timezone

D4 = "/home/labrat/mtl/work/dev4dw"
OUT = "/home/labrat/mtl/work/win-demo/pcaps"
sys.path.insert(0, f"{D4}/ebu-work")


def post(rx, obj):
    req = urllib.request.Request(
        f"http://{rx}:8080/api/compliance",
        data=json.dumps(obj).encode(),
        headers={"Content-Type": "application/json"},
        method="POST",
    )
    try:
        with urllib.request.build_opener(urllib.request.ProxyHandler({})).open(
            req, timeout=5
        ) as r:
            r.read()
    except Exception as e:  # the dashboard can be down; keep going
        print("post failed:", e, flush=True)


def ebu(pcap):
    import ebu_analyse as ea

    js = pcap + ".ebu.json"
    r = subprocess.run(
        [sys.executable, f"{D4}/ebu-work/ebu_analyse.py", pcap, js],
        capture_output=True,
        text=True,
        timeout=1800,
    )
    if r.returncode or not os.path.exists(js):
        return None, (r.stderr or r.stdout)[-200:]
    full = json.load(open(js))
    rep = full.get("report") or {}
    for s in rep.get("streams") or []:
        if s.get("media_type") != "video":
            continue
        gv = s.get("global_video_analysis") or {}
        ci, vr = gv.get("cinst") or {}, gv.get("vrx") or {}
        ms = s.get("media_specific") or {}
        c_lo, c_hi = ea.hist_range(ci.get("histogram"))
        v_lo, v_hi = ea.hist_range(vr.get("histogram"))
        fmt = f"{ms.get('width')}x{ms.get('height')} {ms.get('sampling')} {ms.get('color_depth')}b"
        detail = (
            f"EBU LIST {fmt}: 2110-21 {gv.get('compliance')}, Cinst max {c_hi} (Cmax {ci.get('cmax_narrow')}), "
            f"VRX {v_lo}..{v_hi} (full {vr.get('vrx_full_narrow')}), TRO {round((ms.get('avg_tro_ns') or 0) / 1000)} us"
        )
        ok = rep.get("not_compliant_streams") == 0
        return ("pass" if ok else "fail"), detail
    return None, ea.no_verdict_reason(rep) or "no video stream"


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--rx", default="10.211.116.148")
    ap.add_argument("--streams", type=int, default=15)
    ap.add_argument("--interval", type=int, default=300)
    ap.add_argument("--seconds", type=int, default=1)
    ap.add_argument("--group-base", default="239.151.2.")
    ap.add_argument("--udp-base", type=int, default=20000)
    ap.add_argument("--no-ebu", action="store_true")
    ap.add_argument(
        "--pps",
        type=int,
        default=493247,
        help="expected packets/s of one stream (2160p29.97 BPM: 16458 x 29.97)",
    )
    a = ap.parse_args()
    os.makedirs(OUT, exist_ok=True)
    i = 0
    while True:
        t0 = time.time()
        g, p = f"{a.group_base}{i + 1}", a.udp_base + i
        name = f"demo-s{i:02d}-{datetime.now():%H%M%S}"
        r = subprocess.run(
            [
                f"{D4}/capture.sh",
                "--name",
                name,
                "--group",
                g,
                "--port",
                str(p),
                "--seconds",
                str(a.seconds),
                "--tries",
                "1",
                "--pps",
                str(a.pps),
                "--out",
                OUT,
            ],
            capture_output=True,
            text=True,
        )
        summ = next(
            (
                f
                for f in (
                    f"{OUT}/logs/{name}/{name}.summary.json",
                    f"/dev/shm/dev4dw-cap/{name}.summary.json",
                    f"{OUT}/{name}.failed.json",
                )
                if os.path.exists(f)
            ),
            "",
        )
        res = {
            "time": datetime.now(timezone.utc).isoformat(),
            "stream": f"#{i + 1} {g}:{p}",
            "verdict": "fail",
        }
        pcap = f"{OUT}/{name}.pcap"
        if os.path.exists(summ):
            s = json.load(open(summ))
            res.update(
                packets=s["packets"],
                lost=s["rtp_lost"],
                gbps=s["packets_per_s"] * 1322 * 8 / 1e9,
                verdict="pass" if s.get("ok") else "fail",
                detail=(
                    f"{(s['timestamp_source'] or '?').split(' ')[0]} timestamps, "
                    f"{round(s['packets_per_s'])} of {a.pps} pkt/s, drops {s.get('drops')}"
                ),
            )
        else:
            res["detail"] = "capture failed: " + (r.stderr or r.stdout)[-160:].replace(
                "\n", " "
            )
        print(json.dumps(res), flush=True)
        post(a.rx, res)
        if not a.no_ebu and os.path.exists(pcap) and res.get("packets"):
            v, detail = ebu(pcap)
            res2 = dict(
                res,
                time=datetime.now(timezone.utc).isoformat(),
                verdict=v or "n/a",
                detail=detail,
            )
            print(json.dumps(res2), flush=True)
            post(a.rx, res2)
        for f in sorted(
            (x for x in os.listdir(OUT) if x.endswith(".pcap")), reverse=True
        )[3:]:
            os.remove(os.path.join(OUT, f))
        i = (i + 1) % a.streams
        time.sleep(max(5, a.interval - (time.time() - t0)))


if __name__ == "__main__":
    main()
