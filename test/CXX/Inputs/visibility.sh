#!/bin/sh
# visibility.sh FILE TMP OPTION...: the symbols in the object have the same visibility as those of clang.
set -e
file=$1 tmp=$2
shift 2
symbols() { readelf -sW "$1" | awk '$8 ~ /^_Z|^c_/ && $5 != "LOCAL" { print $8, $6 }' | sort; }
clang++ -w -std=c++20 "$@" -c "$file" -o "$tmp.clang.o"
lamvil++ -fno-clang -w -std=c++20 "$@" -c "$file" -o "$tmp.o"
symbols "$tmp.clang.o" > "$tmp.clang"
symbols "$tmp.o" | diff "$tmp.clang" -
