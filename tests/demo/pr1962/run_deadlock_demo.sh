#!/bin/bash
# PR #1962 deadlock demo: register a wrapper plugin whose create_fn registers the sample
# plugin. Needs the builds of run_demo.sh. A process alive after 15 s gets a gdb stack.
set -u
DEMO=$(cd "$(dirname "$0")" && pwd)
WORK=${WORK:-$HOME/wt/pr1962-demo}
for side in base pr; do
	bld="$WORK/$side-build" log="$DEMO/logs/$side-nested.log"
	echo "================ $side: create_fn calls st_plugin_register ================"
	(cd "$bld" && sudo DEMO_INNER_PLUGIN="$bld/libst_plugin_st22_sample.so" ASAN_OPTIONS=detect_leaks=0 \
		./nested_register_demo "$bld/libnested_plugin.so" >"$log.raw" 2>&1) &
	for _ in $(seq 15); do
		sleep 1
		pid=$(pgrep -f "^./nested_register_demo $bld/") || break
	done
	{
		echo "### $side: $(git -C "$WORK/$side-src" log --oneline -1)"
		cat "$log.raw"
		if pid=$(pgrep -f "^./nested_register_demo $bld/"); then
			echo "### HUNG: pid $pid still alive after 15 s, stack of the thread in st_plugin_register:"
			sudo gdb -p "$pid" -batch -ex 'thread apply all bt' 2>/dev/null |
				awk -v RS= '/st_plugin_register/' | grep -E '^#|^Thread ' | head -20
			sudo kill -9 "$pid"
			echo "### killed"
		fi
	} >"$log"
	wait
	rm -f "$log.raw"
	grep -E '^\[|^### |^#[0-9]|^Thread ' "$log" | grep -v -E '^\[NESTED\] create_fn: st_plugin_register\(/' || true
done
