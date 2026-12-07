#!/bin/bash
# Why the RX scheduler loop is longer on the PR: counters + a profile of the RX
# scheduler thread at 8 sessions, per build. Output: runs/why_<v>.{csv,log,stat,report}
set -uo pipefail
cd "$(dirname "$0")" || exit 1
TX=${TX:-0000:4b:01.0}
RX=${RX:-0000:4b:01.1}
APP=${APP:-7-15}
LC=${LC:-1-6}
EV=cycles,instructions,cycle_activity.stalls_total,exe_activity.bound_on_stores,resource_stalls.sb,l1d_pend_miss.fb_full,mem_inst_retired.all_stores
one() { # <name> <binary> [extra demo args]
	local v=$1 bin=$2
	shift 2
	# shellcheck disable=SC2024 # the log belongs to the user, not to root
	sudo ./"$bin" --mode rx --label "$v" --sessions 8 --duration 24 --tx "$TX" --rx "$RX" --app-cpus "$APP" --lcores "$LC" \
		--csv "runs/why_$v.csv" "$@" >"runs/why_$v.log" 2>&1 &
	local pid=''
	for _ in $(seq 900); do
		pid=$(awk '/^READY/{print $2}' "runs/why_$v.log")
		[ -n "$pid" ] && break
		sleep 0.1
	done
	local sch tid
	sch=$(grep -o 'RX sessions on sch \[[0-9]*' "runs/why_$v.log" | grep -o '[0-9]*$')
	tid=$(ps -T -p "$pid" -o tid=,comm= | awk -v n="mtl_sch_$sch" '$2==n{print $1}')
	echo "$v: pid $pid, RX scheduler mtl_sch_$sch tid $tid"
	sudo perf stat -t "$tid" -x, -e "$EV" -o "runs/why_$v.stat" sleep 8
	sudo perf record -q -t "$tid" -F 4999 -o "runs/why_$v.data" sleep 8 2>/dev/null
	wait
	sudo perf report -q -i "runs/why_$v.data" --stdio --sort sym --percent-limit 0.4 2>/dev/null |
		sed 's/  */ /g' >"runs/why_$v.report"
	sudo rm -f "runs/why_$v.data"
	sleep 2
}
one main demo_without
one pr demo_with
one pr_no_nt demo_with --rx-no-nt
sudo chown -R "$(id -u):$(id -g)" runs
