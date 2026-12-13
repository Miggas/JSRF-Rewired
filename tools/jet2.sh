#!/bin/bash
# port/tools/jet2.sh -- the part of Jet2 that is not kept in this repository: Microsoft's libraries
# as decompiled (src/XDK), of which the port builds the Direct3D library and one XGraphics file.
#
#   jet2.sh fetch   make jet2/src/XDK the XDK of Jet2 at the commit in JET2_COMMIT, with xdk.patch
#                   (the port's changes to it) applied, unless it already is
#   jet2.sh patch   write xdk.patch from the changes made in jet2/src/XDK (after editing it)
#
# Jet2 (github.com/2Jet2Set/jet2decomp, CC0) is otherwise kept in jet2/, at the same commit, with
# the port's changes made in the files (jet2/README.md). Its XDK is fetched rather than kept: this
# repository does not redistribute Microsoft's libraries. The checkout of upstream (only src/XDK)
# is kept untouched in .jet2-cache; the patch has no context lines, so it quotes as little of the
# library as it can, and applies to the pinned commit only (git apply --unidiff-zero).
set -e
HERE=$(cd "$(dirname "$0")/.." && pwd)
URL=${JET2_URL:-https://github.com/2Jet2Set/jet2decomp}
COMMIT=$(tr -d ' \r\n' < "$HERE/JET2_COMMIT")
CACHE="$HERE/.jet2-cache"
XDK="$HERE/jet2/src/XDK"
PATCH="$HERE/xdk.patch"
STAMP="$XDK/.jsrf_port_stamp"

want_stamp() { echo "$COMMIT $(sha1sum < "$PATCH" | cut -d' ' -f1)"; }

# upstream's src/XDK at the pinned commit, untouched
cache() {
	if [ ! -d "$CACHE/.git" ]; then
		git clone -q --filter=blob:none --no-checkout "$URL" "$CACHE"
		git -C "$CACHE" sparse-checkout set src/XDK
	fi
	if [ "$(git -C "$CACHE" rev-parse HEAD 2>/dev/null)" != "$COMMIT" ] || [ ! -d "$CACHE/src/XDK" ]; then
		git -C "$CACHE" cat-file -e "$COMMIT^{commit}" 2>/dev/null || git -C "$CACHE" fetch -q origin
		git -C "$CACHE" -c advice.detachedHead=false checkout -q "$COMMIT"
	fi
}

# jet2/src/XDK against upstream's, as a patch with no context (new files included)
local_diff() {
	local t; t=$(mktemp -d)
	mkdir -p "$t/src" && cp -r "$CACHE/src/XDK" "$t/src/XDK"
	git -C "$t" init -q && git -C "$t" add -A && git -C "$t" -c user.name=x -c user.email=x commit -qm base
	rm -rf "$t/src/XDK" && cp -r "$XDK" "$t/src/XDK" && rm -f "$t/src/XDK/.jsrf_port_stamp"
	git -C "$t" add -A
	git -C "$t" diff --cached --unified=0 --no-color --no-ext-diff -- src | grep -v '^index ' || true
	rm -rf "$t"
}

case "$1" in
fetch)
	if [ -f "$STAMP" ] && [ "$(cat "$STAMP")" = "$(want_stamp)" ]; then exit 0; fi
	cache
	if [ -d "$XDK" ] && [ -f "$STAMP" ] && ! diff -q <(local_diff) <(grep -v '^index ' "$PATCH") >/dev/null; then
		echo "jet2/src/XDK holds changes that are not in xdk.patch."
		echo "Run tools/jet2.sh patch to keep them, or delete jet2/src/XDK to start over."
		exit 1
	fi
	rm -rf "$XDK"
	cp -r "$CACHE/src/XDK" "$XDK"
	t=$(mktemp -d)                         # applied in a scratch repository of its own
	mkdir -p "$t/src" && cp -r "$XDK" "$t/src/XDK"
	git -C "$t" init -q && git -C "$t" apply --unidiff-zero --whitespace=nowarn "$PATCH"
	rm -rf "$XDK" && cp -r "$t/src/XDK" "$XDK" && rm -rf "$t"
	want_stamp > "$STAMP"
	echo "Jet2's XDK ready, with the port's changes ($(grep -c '^diff ' "$PATCH") files)"
	;;
patch)
	[ -d "$XDK" ] && cache || { echo "no jet2/src/XDK (run tools/jet2.sh fetch)"; exit 1; }
	local_diff > "$PATCH"
	want_stamp > "$STAMP"
	echo "xdk.patch: $(grep -c '^diff ' "$PATCH") files"
	;;
*)
	echo "usage: $0 fetch | patch"
	exit 1
	;;
esac
