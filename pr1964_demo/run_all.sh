#!/bin/bash
# All runs of the PR #1964 demo, then the SVG. Root (vfio, perf), hugepages on node 0,
# two VFs of one PF. perf samples each run once a second:
#   runs/<name>.thr.csv  : LLC load/store misses of each thread (app_tx_*, mtl_sch_*)
#   runs/<name>.dram.csv : DRAM read/write of the whole host (uncore IMC CAS)
set -uo pipefail
cd "$(dirname "$0")" || exit 1
TX=${TX:-0000:4b:01.0}
RX=${RX:-0000:4b:01.1}
APP=${APP:-7-15} # app threads: isolated CPUs of node 0
LC=${LC:-1-6}    # MTL schedulers
DUR=${DUR:-25}
mkdir -p runs

run() { # <name> <perf yes|no> <binary> <demo args...>
	local name=$1 perf=$2 bin=$3
	shift 3
	echo "################ $name: $bin $*"
	# shellcheck disable=SC2024 # the log belongs to the user, not to root
	sudo ./"$bin" "$@" --tx "$TX" --rx "$RX" --app-cpus "$APP" --lcores "$LC" \
		--csv "runs/$name.csv" >"runs/$name.log" 2>&1 &
	local pid=''
	for _ in $(seq 900); do
		pid=$(awk '/^READY/{print $2}' "runs/$name.log")
		[ -n "$pid" ] && break
		sleep 0.1
	done
	if [ "$perf" = yes ] && [ -n "$pid" ]; then
		sudo perf stat -p "$pid" --per-thread -I 1000 -x, -o "runs/$name.thr.csv" \
			-e LLC-load-misses,LLC-store-misses sleep $((DUR - 1)) &
		sudo perf stat -a -I 1000 -x, -o "runs/$name.dram.csv" \
			-e uncore_imc/cas_count_read/,uncore_imc/cas_count_write/ sleep $((DUR - 1)) &
	fi
	wait
	grep -E '^\[.*(sched|RESULT)' "runs/$name.log"
	sleep 2
}

# the host with no demo: the DRAM floor of the other processes
sudo perf stat -a -I 1000 -x, -o runs/idle.dram.csv \
	-e uncore_imc/cas_count_read/,uncore_imc/cas_count_write/ sleep 10

# TX: 8 sessions, one app thread each
for m in tx_full tx_block; do
	run "without_$m" yes demo_without --mode $m --label without --sessions 8 --duration "$DUR"
done
for m in tx_full tx_block tx_nt tx_nt_off; do
	run "with_$m" yes demo_with --mode $m --label with --sessions 8 --duration "$DUR"
done

# RX: 8 sessions, MTL's default placement (all on one RX scheduler here)
run without_rx yes demo_without --mode rx --label without --sessions 8 --duration "$DUR"
run with_rx yes demo_with --mode rx --label with --sessions 8 --duration "$DUR"
run with_rx_no_nt yes demo_with --mode rx --label with --sessions 8 --duration "$DUR" --rx-no-nt

# RX capacity of ONE scheduler: all sessions on one core, one more every 3 s
RAMP=(--mode rx --sessions 24 --quota 1000000 --ramp-start 6 --ramp-step 3 --duration 33)
for r in 1 2 3; do
	run "ramp${r}_without" no demo_without "${RAMP[@]}" --label without
	run "ramp${r}_with" no demo_with "${RAMP[@]}" --label with
	run "ramp${r}_with_no_nt" no demo_with "${RAMP[@]}" --label with --rx-no-nt
done

sudo chown -R "$(id -u):$(id -g)" runs
[ "${NOPLOT:-}" ] || .venv/bin/python plot.py runs pr1964_timeline.svg
