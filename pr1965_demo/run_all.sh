#!/bin/bash
# All runs of the PR #1965 demo. Root (vfio, perf, cpufreq), hugepages on the NIC node,
# two VFs of one PF. The MTL lcores run at 2.0 GHz for the capacity runs (as the PR's
# txbench), so the TX core and not the NIC is the limit; the script sets them back.
set -uo pipefail
cd "$(dirname "$0")" || exit 1
TX=${TX:-0000:4b:01.0}
RX=${RX:-0000:4b:01.1}
LC=${LC:-1-6} # MTL lcores
CAP_KHZ=${CAP_KHZ:-2000000}
mkdir -p runs

cpus() { # the CPU numbers of $LC
	local a b
	for r in ${LC//,/ }; do
		a=${r%-*} b=${r#*-}
		seq "$a" "$b"
	done
}
declare -A OLD
for c in $(cpus); do OLD[$c]=$(cat /sys/devices/system/cpu/cpu"$c"/cpufreq/scaling_max_freq); done
set_khz() { # <kHz | old>
	for c in $(cpus); do
		local v=$1
		[ "$v" = old ] && v=${OLD[$c]}
		echo "$v" | sudo tee /sys/devices/system/cpu/cpu"$c"/cpufreq/scaling_max_freq >/dev/null
	done
}
trap 'set_khz old' EXIT

run() { # <name> <perf: no|stat|record> <binary> <demo args...>
	local name=$1 perf=$2 bin=$3
	shift 3
	echo "################ $name: $bin $*"
	# shellcheck disable=SC2024 # the log belongs to the user, not to root
	sudo ./"$bin" "$@" --tx "$TX" --rx "$RX" --lcores "$LC" --csv "runs/$name.csv" \
		>"runs/$name.log" 2>&1 &
	local pid=''
	for _ in $(seq 900); do
		pid=$(awk '/^READY/{print $2}' "runs/$name.log")
		[ -n "$pid" ] && break
		sleep 0.1
	done
	local sch tid
	sch=$(grep -o 'TX sessions on sch \[[0-9]*' "runs/$name.log" | grep -o '[0-9]*$')
	tid=$(ps -T -p "$pid" -o tid=,comm= | awk -v n="mtl_sch_$sch" '$2==n{print $1}')
	if [ "$perf" = stat ] && [ -n "$tid" ]; then
		sudo perf stat -t "$tid" -I 1000 -x, -o "runs/$name.thr.csv" \
			-e cycles,instructions sleep 18
	elif [ "$perf" = record ] && [ -n "$tid" ]; then
		sleep 2
		sudo perf record -q -t "$tid" -F 4999 -o "runs/$name.data" sleep 10 2>/dev/null
	fi
	wait
	if [ "$perf" = record ]; then
		sudo perf report -q -i "runs/$name.data" --stdio --sort sym --percent-limit 0.3 \
			2>/dev/null | sed 's/  */ /g' >"runs/$name.report"
		sudo rm -f "runs/$name.data"
	fi
	grep -E '^\[.*(sched|RESULT)' "runs/$name.log"
	sleep 2
}

set_khz "$CAP_KHZ"
SAT=(--mode cap --sessions 24 --quota 1000000 --duration 20)
RAMP=(--mode cap --sessions 24 --quota 1000000 --ramp-start 14 --ramp-step 3 --duration 33)
for r in 1 2 3; do
	run "sat${r}_without" stat demo_without "${SAT[@]}" --label without
	run "sat${r}_with" stat demo_with "${SAT[@]}" --label with
done
run why_without record demo_without "${SAT[@]}" --label without
run why_with record demo_with "${SAT[@]}" --label with
for r in 1 2 3; do
	run "ramp${r}_without" no demo_without "${RAMP[@]}" --label without
	run "ramp${r}_with" no demo_with "${RAMP[@]}" --label with
done

set_khz old # the pacing check at the normal clock, MTL's own placement
PAC=(--mode pacing --sessions 8 --duration 20)
for r in 1 2; do
	run "pacing${r}_without" no demo_without "${PAC[@]}" --label without
	run "pacing${r}_with" no demo_with "${PAC[@]}" --label with
done
sudo chown -R "$(id -u):$(id -g)" runs
