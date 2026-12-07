#!/bin/bash
# Build libmtl twice in THIS tree and link the demo to each:
#   build_without/ + demo_without : 1c5bb95a, the parent of PR #1946 (main before it)
#   build_with/    + demo_with    : 50d34b9f, the PR #1946 squash commit on main
# Each demo has an RPATH to its own libmtl.so, so /usr/local/lib64/libmtl.so is not used.
set -euo pipefail
cd "$(dirname "$0")/.."
D=pr1946_demo
BACK=$(git rev-parse --abbrev-ref HEAD)
cp $D/pr1946_demo.c /tmp/pr1946_demo.c # the source is untracked; keep a copy anyway

build() { # <name> <commit>
	echo "== $1: checkout $2 and build libmtl into $D/build_$1"
	git checkout -q --detach "$2"
	[ -d "$D/build_$1" ] || meson setup "$D/build_$1" --buildtype=release >/dev/null
	ninja -C "$D/build_$1" >/dev/null
	gcc -O2 -Wall -I include -I "$D/build_$1" /tmp/pr1946_demo.c -o "$D/demo_$1" \
		-L "$D/build_$1/lib" -lmtl -Wl,--disable-new-dtags,-rpath,"$PWD/$D/build_$1/lib"
	echo "   $(ldd "$D/demo_$1" | grep libmtl)"
}

build without 1c5bb95a
build with 50d34b9f
git checkout -q "$BACK"
echo "== back on $BACK"
