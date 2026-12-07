#!/usr/bin/env bash
# SPDX-License-Identifier: BSD-3-Clause
# Copyright 2026 Intel Corporation
#
# Host side of perf-compare.yml (doc/perf_compare.md).

set -euo pipefail

root_dir=$(cd "$(dirname "${BASH_SOURCE[0]}")/../../../.." && pwd)
# Beside the workspace, which checkout-clean empties.
slots=$(dirname "$root_dir")/perf-compare
prefix=${root_dir}/.local_install
parts=(dpdk mtl)
[[ ${CODEC:-none} != jpegxs ]] || parts+=(jpegxs conf)

companion() {
	# shellcheck disable=SC2029 # the arguments expand here
	ssh -o BatchMode=yes "${SHADOW_HOST_USER}@${SHADOW_HOST_IP}" "$@"
}

move_parts() {
	mkdir -p "$1"
	for part in "${parts[@]}"; do
		[ ! -e "${prefix}/${part}" ] || mv "${prefix}/${part}" "$1/"
	done
}

# The workflow commit's parts, which build moved aside.
restore_platform() {
	for part in "${parts[@]}"; do
		[ ! -e "${slots}/platform/${part}" ] || { rm -rf "${prefix:?}/${part}" && mv "${slots}/platform/${part}" "${prefix}/"; }
	done
}

# Commit $1 at $prefix, the path DPDK bakes in, with this commit's build scripts.
build_slot() {
	local src=${slots}/src pc libs plugin i
	rm -rf "$src" && mkdir -p "$src"
	git -C "$root_dir" archive "$1" | tar -x -C "$src"
	cp "${root_dir}/script/build_dpdk.sh" "${root_dir}/script/common.sh" "${src}/script/"
	# versions.env up to v26.01 lacks DPDK_MTL_MINOR_VER, which it reads under set -u.
	DPDK_MTL_MINOR_VER='' MTL_INSTALL_PREFIX="${prefix}/mtl" bash "${src}/script/build_dpdk.sh" -f
	pc="${prefix}/dpdk/lib/x86_64-linux-gnu/pkgconfig:/usr/lib64/pkgconfig:/usr/local/lib/pkgconfig:/usr/local/lib/x86_64-linux-gnu/pkgconfig"
	PKG_CONFIG_PATH="$pc" meson setup "${src}/build" "$src" --prefix="${prefix}/mtl" -Dbuildtype=release
	ninja -C "${src}/build" install
	pc="${prefix}/mtl/lib/x86_64-linux-gnu/pkgconfig:${pc}"
	libs="${prefix}/mtl/lib/x86_64-linux-gnu:${prefix}/dpdk/lib/x86_64-linux-gnu"
	# RUNPATH, not RPATH: the instance's LD_LIBRARY_PATH must win over a system DPDK.
	LDFLAGS=-Wl,--enable-new-dtags LD_LIBRARY_PATH="$libs" PKG_CONFIG_PATH="$pc" \
		meson setup "${src}/rxtx" "${src}/tests/tools/RxTxApp" -Dbuildtype=release
	LD_LIBRARY_PATH="$libs" ninja -C "${src}/rxtx"
	# Older releases have no install rule for RxTxApp.
	install -D -m 755 "${src}/rxtx/RxTxApp" "${prefix}/mtl/bin/RxTxApp"
	if [[ ${CODEC:-none} == jpegxs ]]; then
		cp "${root_dir}/script/build_jpegxs.sh" "${src}/script/"
		mkdir -p "${prefix}/conf"
		echo '{}' >"${prefix}/conf/kahawai.json"
		MTL_INSTALL_PREFIX="${prefix}/mtl" bash "${src}/script/build_jpegxs.sh" \
			-v "$(sed -n 's/^SVT_JPEG_XS_VER=//p' "${root_dir}/versions.env")" \
			-p "${prefix}/jpegxs" -s "${slots}/svt" --config "${prefix}/conf/kahawai.json"
		# The plugin takes 8 sessions a registration, and MTL registers a path once:
		# 7 more links give 64, of which the st22 TX scheduler takes 60.
		plugin=$(jq -r '.plugins[0].path' "${prefix}/conf/kahawai.json")
		for i in 1 2 3 4 5 6 7; do
			ln -s "$(basename "$plugin")" "${plugin%.so}_${i}.so"
		done
		jq --arg p "${plugin%.so}" '.plugins += [range(1; 8) as $i |
			{enabled: 1, name: "st22_svt_jpegxs_\($i)", path: "\($p)_\($i).so"}]' \
			"${prefix}/conf/kahawai.json" >"${src}/kahawai.json"
		mv "${src}/kahawai.json" "${prefix}/conf/kahawai.json"
	fi
	rm -rf "$src"
}

resolve() {
	git -C "$root_dir" rev-parse --verify --quiet --end-of-options "origin/$1^{commit}" ||
		git -C "$root_dir" rev-parse --verify --end-of-options "$1^{commit}"
}

# The units, CAT groups and saved schemata of tests/acceptance/mtl_engine/perf_compare.py.
sweep() {
	sudo systemctl stop 'mtl-perf-*' || true
	sudo systemctl reset-failed 'mtl-perf-*' || true
	for group in /sys/fs/resctrl/mtl_perf_*; do
		[ ! -d "$group" ] || sudo rmdir "$group"
	done
	if [ -f /run/mtl-perf-compare.schemata ]; then
		sudo sh -c 'cat /run/mtl-perf-compare.schemata > /sys/fs/resctrl/schemata && rm /run/mtl-perf-compare.schemata'
	fi
}

case "${1:-}" in
build)
	sha_a=$(resolve "$REF_A")
	sha_b=$(resolve "$REF_B")
	sudo rm -rf "$slots"
	trap restore_platform EXIT
	move_parts "${slots}/platform"
	build_slot "$sha_a"
	move_parts "${slots}/a"
	if [ "$sha_b" = "$sha_a" ]; then
		cp -a "${slots}/a" "${slots}/b"
	else
		build_slot "$sha_b"
		move_parts "${slots}/b"
	fi
	printf '%s\n' "SHA_A=${sha_a}" "SHA_B=${sha_b}" "PERF_COMPARE_SLOTS=${slots}/a,${slots}/b" >>"$GITHUB_ENV"
	;;
sync)
	companion "sudo rm -rf '${slots}' && mkdir -p '${slots}'"
	rsync -az -e "ssh -o BatchMode=yes" "${slots}/a" "${slots}/b" "${SHADOW_HOST_USER}@${SHADOW_HOST_IP}:${slots}/"
	;;
clean)
	sweep
	sudo rm -rf "$slots"
	companion "$(declare -f sweep); sweep; sudo rm -rf '${slots}'"
	;;
*) echo "Usage: $0 {build|sync|clean}" >&2 && exit 2 ;;
esac
