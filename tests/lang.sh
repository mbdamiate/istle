#!/bin/sh
# Runs the language tests: sh tests/lang.sh <istle executable> <output directory>
#
# Each tests/lang/*.ist runs and its output is compared with the .expected file next to it. The
# output is stdout, then stderr, then a line with the exit status when it is not zero. Each
# tests/lang/*.input goes to the standard input of the REPL instead. The files in
# tests/lang/command-line/ run with the arguments given below.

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
check usage command-line/usage.expected --option
check missing-file command-line/missing-file.expected does-not-exist.ist
check missing-module command-line/missing-module.expected command-line/missing-module.ist
check arguments command-line/arguments.expected command-line/arguments.ist one "two words" -x "" é
check invalid-argument command-line/invalid-argument.expected command-line/arguments.ist one \
    "$(printf '\377')"
check directory command-line/directory.expected command-line

# Longer than the first piece that the executable reads.
i=0
while [ "$i" -lt 2000 ]; do
    echo "(define name-$i $i)"
    i=$((i + 1))
done >"$output/large-source.ist"
echo "(print (+ name-0 name-1999))" >>"$output/large-source.ist"
check large-source command-line/large-source.expected "$output/large-source.ist"

# A server that reads its port from the command line, and one that cannot.
check http-server command-line/http-server.expected command-line/http-server.ist 0
check http-server-invalid-port command-line/http-server-invalid-port.expected \
    command-line/http-server.ist port

check copy command-line/copy.expected command-line/copy.ist command-line/copy.ist "$output/copy.txt"

# A store that a second program opens, and a wrong argument, whose store stays in the output directory.
check event-store-programs command-line/event-store.expected command-line/event-store.ist "$istle"
rm -rf "${output:?}/fault.store"
check event-store-fault command-line/event-store-fault.expected \
    command-line/event-store-fault.ist "$output/fault.store"

echo "lang: $count tests, $failures failures"
[ "$failures" -eq 0 ]
