#!/bin/bash
# Build libmtl twice in THIS tree and link the demo to each:
#   build_without/ + demo_without : 91c53930, upstream main = the base of PR #1964
#   build_with/    + demo_with    : e6410f46, the head of PR #1964 (4 commits)
# Each demo has an RPATH to its own libmtl.so; /usr/local/lib64/libmtl.so is not used.
set -euo pipefail
cd "$(dirname "$0")/.."
D=pr1964_demo
BACK=$(git rev-parse --abbrev-ref HEAD)
cp $D/pr1964_demo.c /tmp/pr1964_demo.c # the source is untracked; keep a copy anyway

build() { # <name> <commit> [extra cflags]
	echo "== $1: checkout $2 and build libmtl into $D/build_$1"
	git checkout -q --detach "$2"
	[ -d "$D/build_$1" ] || meson setup "$D/build_$1" --buildtype=release >/dev/null
	ninja -C "$D/build_$1" >/dev/null
	# shellcheck disable=SC2086 # $3: extra cflags, empty or one flag
	gcc -O3 -march=native -Wall -I include -I "$D/build_$1" ${3:-} /tmp/pr1964_demo.c \
		-o "$D/demo_$1" -L "$D/build_$1/lib" -lmtl -lpthread \
		-Wl,--disable-new-dtags,-rpath,"$PWD/$D/build_$1/lib"
	echo "   $(ldd "$D/demo_$1" | grep libmtl)"
}

build without 91c53930
build with e6410f46 -DHAVE_CONVERT_BLOCK
git checkout -q "$BACK"
echo "== back on $BACK"
