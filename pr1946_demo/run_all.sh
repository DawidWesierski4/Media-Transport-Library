#!/bin/bash
# Run the demo for each call x {without, with} PR #1946, then draw the SVG.
# Needs root (vfio), hugepages and two VFs of one PF (TX VF, RX VF).
set -uo pipefail
cd "$(dirname "$0")" || exit
TX=${TX:-0000:4b:01.0}
RX=${RX:-0000:4b:01.1}
CALLS=${CALLS:-update free stats}
mkdir -p runs
for call in $CALLS; do
	for b in without with; do
		echo
		echo "################ $b PR #1946 : $call ################"
		sudo ./demo_$b --tx "$TX" --rx "$RX" --call "$call" --label "$b" \
			--trigger 5 --duration 15 --csv "runs/${b}_${call}.csv" 2>&1 |
			tee "runs/${b}_${call}.log"
		echo "exit code: ${PIPESTATUS[0]}" | tee -a "runs/${b}_${call}.log"
		sleep 2
	done
done
sudo chown -R "$(id -u):$(id -g)" runs
[ "${NOPLOT:-}" ] || .venv/bin/python plot.py runs pr1946_timeline.svg
