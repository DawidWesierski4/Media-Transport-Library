#!/bin/bash
# Five scenarios at the same time, each on its own PF, VF pair, NUMA node and cores, all
# with one TX scheduler at 2.0 GHz. Rounds: main, PR, main, PR, main, PR. In a round the
# processes start one after the other, then measure the same seconds (the go file).
set -uo pipefail
cd "$(dirname "$0")" || exit 1
LC=${LC:-1-9,48-53} # the same list for every process: lcore id N is the same CPU in each
CPUS=${CPUS:-1 2 3 4 5 6 7 8 9 48 49 50 51 52 53}
DUR=${DUR:-20}
OUT=runs_mix
GO=/tmp/pr1965_mix_go
mkdir -p "$OUT"
declare -A OLD
for c in $CPUS; do OLD[$c]=$(cat /sys/devices/system/cpu/cpu"$c"/cpufreq/scaling_max_freq); done
restore() { for c in $CPUS; do echo "${OLD[$c]}" | sudo tee /sys/devices/system/cpu/cpu"$c"/cpufreq/scaling_max_freq >/dev/null; done; }
trap 'restore; sudo rm -f $GO' EXIT
[ "${OLD[1]}" = 2000000 ] && for c in $CPUS; do OLD[$c]=3500000; done # a cap left from a test
for c in $CPUS; do echo 2000000 | sudo tee /sys/devices/system/cpu/cpu"$c"/cpufreq/scaling_max_freq >/dev/null; done

# name | NUMA | TX VF | RX VF | sessions
SCEN=(
	"S1|0|0000:31:01.0|0000:31:01.1|--anc 64 --anc-fps 119.88"
	"S3|0|0000:4b:01.0|0000:4b:01.1|--video 4"
	"S4|0|0000:4e:01.0|0000:4e:01.1|--video 4 --anc 4 --anc-fps 59.94"
	"S5|1|0000:b1:01.0|0000:b1:01.1|--video 4 --anc 32 --anc-fps 119.88"
	"S2|1|0000:b1:11.0|0000:b1:11.1|--audio 64"
)

round() { # <round> <without|with>
	local r=$1 b=$2 pids=() s name tx rx args pid
	sudo rm -f $GO
	for s in "${SCEN[@]}"; do
		IFS='|' read -r name _ tx rx args <<<"$s"
		local tag="r${r}_${b}_${name}"
		# shellcheck disable=SC2086,SC2024 # $args: several options; the log is the user's
		sudo ./mix_"$b" --label "$name" --lcores "$LC" --quota 1000000 --duration "$DUR" \
			--tx "$tx" --rx "$rx" --go $GO --csv "$OUT/$tag.csv" $args >"$OUT/$tag.log" 2>&1 &
		pid=''
		for _ in $(seq 900); do
			pid=$(awk '/^READY/{print $2}' "$OUT/$tag.log")
			[ -n "$pid" ] && break
			sleep 0.1
		done
		[ -z "$pid" ] && echo "$tag did not start" && tail -3 "$OUT/$tag.log"
		pids+=("$tag:$pid")
	done
	for e in "${pids[@]}"; do # the core of each scheduler thread, field 39 of stat
		tag=${e%%:*} pid=${e##*:}
		for t in /proc/"$pid"/task/*; do
			c=$(cat "$t"/comm 2>/dev/null)
			[[ $c == mtl_sch_* ]] && echo "$c $(awk '{print $39}' "$t"/stat)"
		done >"$OUT/$tag.cpus"
		sudo perf stat -p "$pid" --per-thread -I 1000 -x, -e instructions,cycles \
			-o "$OUT/$tag.thr.csv" sleep $((DUR - 1)) &
	done
	sudo touch $GO
	wait
	for e in "${pids[@]}"; do grep -h "RESULT" "$OUT/${e%%:*}.log" >/dev/null || echo "${e%%:*} no RESULT"; done
	echo "round $r $b done: $(for e in "${pids[@]}"; do printf '%s[%s] ' "${e%%:*}" "$(tr '\n' ' ' <"$OUT/${e%%:*}.cpus")"; done)"
	sleep 4
}

for r in 1 2 3; do
	round "$r" without
	round "$r" with
done
sudo chown -R "$(id -u):$(id -g)" "$OUT"
