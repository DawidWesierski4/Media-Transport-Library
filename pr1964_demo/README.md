# PR #1964 reproduction

Measures the two changes of PR #1964 against its base on one host, and draws the plots.

- Base (main): `91c53930`. PR head: `e6410f46`.
- `build_both.sh` builds libmtl at each commit into `build_without/` and `build_with/`,
  and links `pr1964_demo.c` to each (RPATH, no install).
- `run_all.sh`: TX (8 sessions, 8 app threads) in four modes, RX per-packet convert
  (8 sessions), and a ramp of RX sessions on one scheduler core (3 runs a build).
  perf samples LLC misses per thread and the DRAM traffic once a second.
- `run_tx_repeats.sh`: two more runs of each TX case.
- `why_loop.sh`: perf stat and perf record of the RX scheduler thread at 8 sessions.
- `plot.py`, `improve.py`, `why_plot.py`: the plots (matplotlib).

TX modes of `pr1964_demo --mode`:

| mode | what the app does |
| --- | --- |
| `tx_full` | makes a whole yuv422p10le frame, then `st20p_tx_put_ext_frame()` |
| `tx_block` | makes 8-line blocks and converts them itself (ordinary stores) |
| `tx_nt` | makes 8-line blocks, `st20p_tx_convert_block()` (PR build only) |
| `tx_nt_off` | the same with `ST20P_TX_FLAG_DISABLE_NT_CONVERT` |

Each mode checks the content: one received frame a second a session is checksummed
against the picture.

## Run

Root, hugepages on the NUMA node of the NIC, two VFs of one PF bound to vfio-pci.

```bash
python3 -m venv .venv && .venv/bin/pip install matplotlib
./build_both.sh
TX=0000:4b:01.0 RX=0000:4b:01.1 APP=7-15 LC=1-6 ./run_all.sh   # about 15 min
./run_tx_repeats.sh && ./why_loop.sh
.venv/bin/python plot.py runs pr1964_timeline.svg
.venv/bin/python improve.py runs pr1964_improvement
.venv/bin/python why_plot.py
```

`APP` are the CPUs of the app threads and `LC` the MTL lcores; use isolated CPUs of
the NIC node.

## Results (Xeon Gold 6348, Ice Lake-SP, E810-C)

![improvement](pr1964_improvement.png)
![why the RX loop is longer](pr1964_why_loop.png)
![timeline](pr1964_timeline.png)
