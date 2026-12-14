#!/bin/sh
# Runs the language tests: sh tests/lang.sh <istle executable> <output directory>
#
# Each tests/lang/*.ist runs and its output is compared with the .expected file next to it. The
# output is stdout, then stderr, then a line with the exit status when it is not zero. Each
# tests/lang/*.input goes to the standard input of the REPL instead.

set -u

mkdir -p "$2" || exit 1
istle=$(cd "$(dirname "$1")" && pwd)/$(basename "$1")
output=$(cd "$2" && pwd)
cd "$(dirname "$0")/lang" || exit 1

count=0
failures=0

# check <name> <expected file> <arguments of istle...>
check() {
    name=$1
    expected=$2
    shift 2
    count=$((count + 1))
    "$istle" "$@" >"$output/$name.out" 2>"$output/$name.err"
    status=$?
    cat "$output/$name.out" "$output/$name.err" >"$output/$name.actual"
    if [ "$status" -ne 0 ]; then
        echo "exit status $status" >>"$output/$name.actual"
    fi
    if ! diff -u "$expected" "$output/$name.actual" >&2; then
        echo "tests/lang: $name failed" >&2
        failures=$((failures + 1))
    fi
}

for source in *.ist; do
    name=${source%.ist}
    check "$name" "$name.expected" "$source"
done

for input in *.input; do
    name=${input%.input}
    check "$name" "$name.expected" <"$input"
done

# The command line itself.
check usage usage.expected one.ist two.ist
check missing-file missing-file.expected does-not-exist.ist

echo "lang: $count tests, $failures failures"
[ "$failures" -eq 0 ]
