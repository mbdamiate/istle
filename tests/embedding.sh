#!/bin/sh
# Runs the example of Istle Embedding: sh tests/embedding.sh <executable> <output directory>
#
# The Makefile compiles the block of docs/embedding.md marked c. What it prints is compared with the
# block marked output that follows it.

set -u

executable=$1
output=$2
mkdir -p "$output" || exit 1

awk '/^```$/ { text = 0 } text; /^```output$/ { text = 1 }' docs/embedding.md \
    >"$output/embedding.expected"
"$executable" >"$output/embedding.actual" 2>&1
status=$?
if [ "$status" -ne 0 ] ||
    ! diff -u "$output/embedding.expected" "$output/embedding.actual" >&2; then
    echo "embedding: the example of docs/embedding.md failed, with exit status $status" >&2
    exit 1
fi
echo "embedding: 1 example, 0 failures"
