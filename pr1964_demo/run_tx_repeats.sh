#!/bin/bash
# Two more runs of each TX case, main and PR in turn, to show the run-to-run spread.
set -uo pipefail
cd "$(dirname "$0")" || exit 1
# shellcheck source=/dev/null # the TX, RX, APP, LC, DUR and run() lines of run_all.sh
source <(sed -n '/^TX=/,/^mkdir -p runs/p;/^run() {/,/^}/p' run_all.sh)
for r in 2 3; do
	for m in tx_full tx_block; do
		run "rep${r}_without_$m" yes demo_without --mode $m --label without --sessions 8 --duration "$DUR"
		run "rep${r}_with_$m" yes demo_with --mode $m --label with --sessions 8 --duration "$DUR"
	done
	for m in tx_nt tx_nt_off; do
		run "rep${r}_with_$m" yes demo_with --mode $m --label with --sessions 8 --duration "$DUR"
	done
done
sudo chown -R "$(id -u):$(id -g)" runs
