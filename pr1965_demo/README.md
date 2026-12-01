# PR #1965 reproduction

Measures the CPU cost of st20 rate-limit (RL) pacing at the base and at the head of PR #1965,
and draws the plots.

- Base (main): `91c53930`. PR head: `ceca5800`.
- `build_both.sh` builds libmtl at each commit into `build_without/` and `build_with/`, and
  links `pr1965_demo.c` to each (RPATH, no install).
- `run_all.sh` (about 12 min):
  - `sat*`: 24 × st20 1080p59.94 TX, RL pacing, all on one TX scheduler (`--quota`), the MTL
    lcores at 2.0 GHz (`CAP_KHZ`), more than the core can send. perf counts the cycles and the
    instructions of the scheduler thread. 3 runs a build, in turn.
  - `why_*`: perf record of the same thread.
  - `ramp*`: one more session every 3 s, to find the sessions it sends on time.
  - `pacing*`: 8 sessions at the normal clock; RX frame level with the timing parser and NIC
    timestamps (`MTL_FLAG_ENABLE_HW_TIMESTAMP`, `ST20_RX_FLAG_TIMING_PARSER_META`).
  - The script sets the cpufreq limits of the lcores back when it ends.
- `plot.py`, `improve.py`, `why_plot.py`: the plots (matplotlib), from `runs/`.

The RX side of the capacity runs only takes the packets (RTP level, a small ring that nobody
reads), so they do not go to the CNI queue.

## Run

Root, hugepages on the NUMA node of the NIC, two VFs of one PF bound to vfio-pci, the
out-of-tree ice driver for RL.

```bash
python3 -m venv .venv && .venv/bin/pip install matplotlib
./build_both.sh
TX=0000:4b:01.0 RX=0000:4b:01.1 LC=1-6 ./run_all.sh
.venv/bin/python plot.py && .venv/bin/python improve.py && .venv/bin/python why_plot.py
```

`LC` are the MTL lcores: isolated CPUs of the NIC node.

The timing parser reads the RX NIC clock, and the TX pacing runs on the system clock; with no
PTP between them the absolute VRX and the verdict are not a wire verdict. The page compares
the two builds.

## Results (Xeon Gold 6348, Ice Lake-SP, E810-C)

![improvement](pr1965_improvement.png)
![why](pr1965_why.png)
![timeline](pr1965_timeline.png)

## Five scenarios in parallel (`run_mix.sh`)

`pr1965_mix.c` puts 4K119.88 video, ANC and audio TX sessions on one TX scheduler (RL
pacing). `run_mix.sh` runs five of them at the same time, each on its own PF, VF pair, NUMA
node and cores, all at 2.0 GHz, in rounds main, PR, main, PR, main, PR:

| | PF (NUMA) | sessions |
| --- | --- | --- |
| S1 | 31:00.0 (0) | 64 ANC @ 119.88 |
| S2 | b1:00.1 (1) | 64 audio, PCM24, 2 ch, 1 ms |
| S3 | 4b:00.0 (0) | 4 × 4K119.88 video |
| S4 | 4e:00.0 (0) | 4 × 4K119.88 + 4 ANC @ 59.94 |
| S5 | b1:00.0 (1) | 4 × 4K119.88 + 32 ANC @ 119.88 |

Every process gets the same lcore list, so an lcore ID is the same CPU in each process and
MtlManager shares the CPUs out. `plot_mix.py` draws `pr1965_mix.png`.

![mix](pr1965_mix.png)
