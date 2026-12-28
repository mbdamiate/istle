#!/bin/sh
# Runs the tests of istle debug: sh tests/debug.sh <istle executable> <output directory>
#
# Each session of tests/debug/ is a file of commands, whose whole output, that of the program
# included, is in the .expected file next to it. UPDATE=yes writes those files again.

set -u

istle=$(cd "$(dirname "$1")" && pwd)/$(basename "$1")
rm -rf "${2:?}"
mkdir -p "$2" || exit 1
output=$(cd "$2" && pwd)
cd "$(dirname "$0")/debug" || exit 1

count=0
failures=0

fail() {
    echo "tests/debug: $1" >&2
    failures=$((failures + 1))
}

# expect <what> <file> <basic regular expression>: a line of the file matches.
expect() {
    count=$((count + 1))
    grep -q -- "$3" "$2" || fail "$1: no line of $(basename "$2") matches $3"
}

# expect_status <what> <status> <expected status>
expect_status() {
    count=$((count + 1))
    [ "$2" -eq "$3" ] || fail "$1: exit status $2 instead of $3"
}

# session <name> <expected status> <argument of istle debug> ...
session() {
    name=$1
    expected=$2
    shift 2
    "$istle" debug --commands "$name.commands" "$@" >"$output/$name.out" 2>&1
    expect_status "$name" $? "$expected"
    [ "${UPDATE:-no}" = no ] || cp "$output/$name.out" "$name.expected"
    count=$((count + 1))
    diff -u "$name.expected" "$output/$name.out" >&2 || fail "$name: another output"
}

session steps 0 steps.ist   # lines, a macro, names of every kind and calls
session loops 0 steps.ist   # turns of a loop, a closure and commands that are wrong
session tails 0 steps.ist   # a function that calls itself, and one that calls another at its end
session fibers 0 fibers.ist # fibers that wait for each other
session faults 1 faults.ist # one that a fiber keeps, and one that ends the program
session stuck 1 stuck.ist   # one of no fiber
session modules 0 modules.ist
session exit 0 steps.ist
session limit 1 --steps 40 steps.ist

# --- Without stops, a program does the same as without the debugger ---

: >"$output/none"
for program in ../profile/work.ist ../bench/fibers.ist ../bench/text.ist; do
    "$istle" "$program" >"$output/plain.out" 2>&1
    "$istle" debug --commands "$output/none" "$program" >"$output/debugged.out" 2>/dev/null
    count=$((count + 1))
    cmp -s "$output/plain.out" "$output/debugged.out" || fail "$program does something else"
done

# --- Ctrl-C ---

# interrupt <argument of the program> <what the debugger says>
interrupt() {
    printf 'continue\nfibers\ncalls\nexit\n' >"$output/interrupt.commands"
    # A shell makes what it runs in the background ignore SIGINT, and perl undoes it.
    perl -e '$SIG{INT} = "DEFAULT"; exec @ARGV' "$istle" debug \
        --commands "$output/interrupt.commands" waits.ist "$1" >"$output/$1.out" 2>"$output/$1.err" &
    process=$!
    tries=0
    while [ ! -s "$output/$1.out" ] && [ $tries -lt 600 ]; do
        sleep 0.1
        tries=$((tries + 1))
    done
    kill -INT $process
    wait $process
    expect_status "Ctrl-C, $1" $? 0
    expect "Ctrl-C, $1" "$output/$1.err" "$2"
}
interrupt spin '^>    1  spin at waits.ist:9$'
interrupt wait '^Stopped while every fiber waits.$'
expect "a fiber that waits" "$output/wait.err" \
    '^     0  the program, waits for a time, (top level) at waits.ist:14$'

# --- The connection (ADR-091) ---

"$istle" connection.ist "$istle" connected.commands connected.ist >"$output/connected.out" 2>&1
expect_status "the connection" $? 0
[ "${UPDATE:-no}" = no ] || cp "$output/connected.out" connected.expected
count=$((count + 1))
diff -u connected.expected "$output/connected.out" >&2 || fail "the connection: another output"

# --- The command line ---

"$istle" debug >"$output/usage.out" 2>"$output/usage.err"
expect_status "no program" $? 2
expect "no program" "$output/usage.err" '^usage: '
"$istle" debug --time 5 steps.ist >"$output/time.out" 2>"$output/time.err"
expect_status "a limit of time" $? 2
expect "a limit of time" "$output/time.err" '^istle: debug takes no --time'
"$istle" --commands exit.commands steps.ist >"$output/option.out" 2>"$output/option.err"
expect_status "--commands without debug" $? 2
"$istle" debug --commands none.commands steps.ist >"$output/none.out" 2>"$output/none.err"
expect_status "commands that cannot be read" $? 1
expect "commands that cannot be read" "$output/none.err" '^istle: cannot read none.commands: '

"$istle" debug --connect none.socket steps.ist >"$output/socket.out" 2>"$output/socket.err"
expect_status "a socket that nobody has" $? 1
expect "a socket that nobody has" "$output/socket.err" '^istle: cannot connect to none.socket: '
"$istle" debug --connect none.socket --commands exit.commands steps.ist >"$output/both.out" 2>&1
expect_status "commands and a connection" $? 2

echo "tests/debug: $count checks, $failures failures"
[ "$failures" -eq 0 ]
