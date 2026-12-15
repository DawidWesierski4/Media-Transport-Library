#!/bin/bash
# PR #1962 local demo: build the PR parent (base) and the PR, each with ASan, and run
# the same app and the same sample plugin on both. Logs go to logs/{base,pr}.log.
# Needs sudo (hugepages, kernel socket). Uses kernel:lo, no NIC.
set -u
DEMO=$(cd "$(dirname "$0")" && pwd)
TREE=$(git -C "$DEMO" rev-parse --show-toplevel)
WORK=${WORK:-$HOME/wt/pr1962-demo}
PR_REV=${PR_REV:-pr-1962}
BASE_REV=${BASE_REV:-pr-1962^}
export PKG_CONFIG_PATH=${PKG_CONFIG_PATH:-/usr/local/lib/pkgconfig:/usr/local/lib64/pkgconfig}
DPDK_LIBDIR=$(pkg-config --variable=libdir libdpdk)
mkdir -p "$WORK" "$DEMO/logs"

build() { # side rev
	local side=$1 rev=$2 src="$WORK/$1-src" bld="$WORK/$1-build"
	[ -d "$src" ] || git -C "$TREE" worktree add --detach "$src" "$rev" || return 1
	git -C "$src" checkout -q --detach "$rev" || return 1
	[ -d "$bld" ] || meson setup "$bld" "$src" -Dbuildtype=debug -Denable_asan=true >"$WORK/$side-setup.log" 2>&1 || return 1
	ninja -C "$bld" >"$WORK/$side-ninja.log" 2>&1 || {
		tail -20 "$WORK/$side-ninja.log"
		return 1
	}
	mkdir -p "$bld/inc" && ln -sfn "$src/include" "$bld/inc/mtl"
	local cflags="-g -O0 -fsanitize=address -I$src/include -I$bld -I$bld/inc $(pkg-config --cflags libdpdk)"
	local ldflags="-L$bld/lib -lmtl -lpthread -Wl,--disable-new-dtags,-rpath,$bld/lib:$DPDK_LIBDIR"
	# shellcheck disable=SC2086
	gcc -shared -fPIC $cflags "$src/plugins/sample/st22_plugin_sample.c" -o "$bld/libst_plugin_st22_sample.so" $ldflags || return 1
	# shellcheck disable=SC2086
	gcc $cflags "$DEMO/plugin_unregister_demo.c" -o "$bld/plugin_unregister_demo" $ldflags || return 1
	echo "$side: $(git -C "$src" log --oneline -1)"
}

run() { # side [control]
	local bld="$WORK/$1-build" log="$DEMO/logs/$1${2:+-$2}.log" raw rc
	raw=$(mktemp)
	# from the build dir: mtl_init() loads each plugin of ./kahawai.json, and the tree root has one
	(cd "$bld" && sudo ASAN_OPTIONS=detect_leaks=0 timeout 60 ./plugin_unregister_demo "$bld/libst_plugin_st22_sample.so" ${2:-} >"$raw" 2>&1)
	rc=$?
	{
		echo "### $1${2:+ $2}: $(git -C "$WORK/$1-src" log --oneline -1)"
		# the sample plugin logs each empty poll of its encode thread at teardown, also on main
		grep -v 'no frame ready' "$raw"
		echo "### $(grep -c 'no frame ready' "$raw") lines 'encode_thread(0), no frame ready' dropped"
		echo "### exit code $rc"
	} >"$log"
	rm -f "$raw"
	grep -E '^\[DEMO\]|^### |ERROR: AddressSanitizer|has [0-9]+ devs' "$log"
}

build base "$BASE_REV" && build pr "$PR_REV" || exit 1
for mode in "" control; do
	for side in base pr; do
		echo "================ $side ${mode:-unregister while the session is open} ================"
		run "$side" $mode
	done
done
