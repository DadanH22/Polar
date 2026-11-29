#!/bin/sh
# Builds lz5unoodle, the PC builder's LZ5 decoder worker (README.md). Usage: build.sh <output program> [compiler ...]
# The decoder source is pinned LZ5 v2.0 (sha256.tsv); nothing in this folder is edited by the build.
set -eu
if [ $# -lt 1 ]; then echo 'usage: build.sh <output program> [compiler and its flags...]' >&2; exit 1; fi
OUT=$1; shift
case $(uname -m) in
    x86_64|amd64|aarch64|arm64) ;;
    *) echo "lz5unoodle: not built on $(uname -m): the LZ5 decoder is C, but this build is only checked on x86-64 and arm64 Linux/macOS" >&2; exit 3;;
esac
cd "$(dirname "$0")"
while read -r h f; do
    [ "$f" = lz5unoodle.c ] && continue
    [ "$(sha256sum "$f" | cut -d' ' -f1)" = "$h" ] || { echo "lz5unoodle: $f is not the pinned upstream file (sha256.tsv)" >&2; exit 1; }
done < sha256.tsv
CC=${1:-${CC:-cc}}
if [ $# -gt 0 ]; then shift; fi
mkdir -p "$(dirname "$OUT")"
"$CC" -O2 -I. "$@" -o "$OUT.tmp" lz5unoodle.c lz5_decompress.c entropy/huf_decompress.c entropy/entropy_common.c entropy/fse_decompress.c
mv "$OUT.tmp" "$OUT"
