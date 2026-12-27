#!/bin/sh
# Runs the tests of istle profile: sh tests/profile.sh <istle executable> <output directory>
#
# Times change from one run to the next, so these tests look at which calls the samples have, which
# those of memory always tell, and at how the profile ends. tests/profile-reader.ist shows what the
# file for viewers holds.

set -u

istle=$(cd "$(dirname "$1")" && pwd)/$(basename "$1")
rm -rf "${2:?}"
mkdir -p "$2" || exit 1
output=$(cd "$2" && pwd)
cd "$(dirname "$0")" || exit 1

count=0
failures=0

fail() {
    echo "tests/profile: $1" >&2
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

# --- Which calls the samples have ---

"$istle" profile/work.ist >"$output/plain.out"
"$istle" profile --output "$output/work.pb.gz" profile/work.ist >"$output/work.out" 2>"$output/work.err"
expect_status "a program that ends" $? 0
count=$((count + 1))
cmp -s "$output/plain.out" "$output/work.out" || fail "a profile changes what the program writes"
expect "the title" "$output/work.err" '^Profile of profile/work.ist: [0-9.]* ms, .* MiB allocated$'
expect "a function in Istle" "$output/work.err" ' MiB  build (profile/work.ist:10)$'
expect "a function in C" "$output/work.err" ' MiB  append$'
expect "a line" "$output/work.err" ' MiB  profile/work.ist:11$'

"$istle" profile-reader.ist "$output/work.pb.gz" >"$output/work.txt" || fail "the file cannot be read"
work=profile/work.ist
expect "samples" "$output/work.txt" '^type samples count$'
expect "time" "$output/work.txt" '^type cpu nanoseconds$'
expect "memory" "$output/work.txt" '^type alloc_space bytes$'
expect "nested calls" "$output/work.txt" \
    " append@:0 build@$work:11 calls-it@$work:13 (top level)@$work:31\$"
expect "a tail call, which replaces its caller" "$output/work.txt" \
    " append@:0 build@$work:11 (top level)@$work:32\$"
expect "a fiber, which starts at its function" "$output/work.txt" \
    " append@:0 build@$work:11 in-fiber@$work:17\$"
expect "a macro, at its call" "$output/work.txt" \
    " append@:0 build@$work:11 in-macro@$work:26 (top level)@$work:34\$"
expect "a function of a library in C" "$output/work.txt" \
    " text/split@:0 words@$work:[0-9]* (top level)@"
expect "one in Istle, and a function without a name" "$output/work.txt" \
    " function@$work:[0-9]* function@:0 reduce@:0 .*(top level)@$work:"
expect "a module" "$output/work.txt" \
    " append@:0 build-elsewhere@profile/module.ist:6 (top level)@"

# --- How it ends ---

"$istle" profile profile/ends.ist exit >"$output/exit.out" 2>"$output/exit.err"
expect_status "exit" $? 3
expect "exit" "$output/exit.err" ' spin (profile/ends.ist:7)$'

"$istle" profile profile/ends.ist fault >"$output/fault.out" 2>"$output/fault.err"
expect_status "a fault" $? 1
expect "the message of a fault" "$output/fault.err" '^profile/ends.ist:.*on purpose$'
expect "a fault" "$output/fault.err" ' spin (profile/ends.ist:7)$'

"$istle" profile --time 500 profile/ends.ist never >"$output/time.out" 2>"$output/time.err"
expect_status "a limit" $? 1
expect "the message of a limit" "$output/time.err" 'the limit of time was reached'
expect "a limit" "$output/time.err" ' spin (profile/ends.ist:7)$'

# end_by <signal> <exit status> <program> [argument ...]: once the program has written a line.
end_by() {
    signal=$1
    expected=$2
    shift 2
    # A shell makes what it runs in the background ignore SIGINT, and perl undoes it.
    perl -e '$SIG{INT} = "DEFAULT"; exec @ARGV' "$istle" profile --output "$output/$signal.pb.gz" "$@" >"$output/$signal.out" \
        2>"$output/$signal.err" &
    process=$!
    tries=0
    while [ ! -s "$output/$signal.out" ] && [ $tries -lt 600 ]; do
        sleep 0.1
        tries=$((tries + 1))
    done
    kill "-$signal" $process
    wait $process 2>/dev/null
    expect_status "$signal" $? "$expected"
    expect "$signal" "$output/$signal.err" ' spin ('
    "$istle" profile-reader.ist "$output/$signal.pb.gz" >"$output/$signal.txt" ||
        fail "$signal: the file cannot be read"
    expect "the file after $signal" "$output/$signal.txt" ' spin@'
}
end_by TERM 143 profile/forever.ist       # while it waits
end_by INT 130 profile/ends.ist never     # while it computes

"$istle" profile --output "$output/none/work.pb.gz" profile/work.ist >"$output/none.out" \
    2>"$output/none.err"
expect_status "a file that cannot be written" $? 1
expect "a file that cannot be written" "$output/none.err" '^istle: cannot write .*: No such file'
count=$((count + 1))
[ ! -s "$output/none.out" ] || fail "a file that cannot be written: the program ran"

"$istle" profile >"$output/usage.out" 2>"$output/usage.err"
expect_status "no program" $? 2
expect "no program" "$output/usage.err" '^usage: '
"$istle" --output file profile/work.ist >"$output/option.out" 2>"$output/option.err"
expect_status "--output without profile" $? 2

# --- What is left in memory ---

"$istle" profile profile/keeps.ist >"$output/keeps.out" 2>"$output/keeps.err"
expect_status "a program that keeps values" $? 0
expect "memory at the end" "$output/keeps.err" \
    '^Memory at the end: [0-9.]* KiB in use, and [0-9.]* KiB in the pools, of [0-9]* freed objects$'
expect "living objects" "$output/keeps.err" '^ *3  cell$'
sed -n '/^By line that made cells/{n;n;p;q;}' "$output/keeps.err" >"$output/keeps.first"
expect "the cell that keeps the most" "$output/keeps.first" '^ *1  .* KiB  profile/keeps.ist:3$'
expect "cells of the same line" "$output/keeps.err" '^ *2  .* KiB  profile/keeps.ist:7$'

"$istle" profile --steps 100 profile/keeps.ist >"$output/few.out" 2>"$output/few.err"
expect_status "a limit of steps" $? 1
expect "the message of that limit" "$output/few.err" 'the limit of steps was reached'
expect "cells after a limit" "$output/few.err" ' KiB  profile/keeps.ist:3$'

expect "memory after a signal" "$output/TERM.err" '^Memory at the last sample: '
count=$((count + 1))
! grep -q 'made cells' "$output/TERM.err" || fail "cells were looked at after a signal"

# --- The slow part of the benchmarks that have a single one ---

# first_of <benchmark> <basic regular expression>: matches the function with the most time.
first_of() {
    "$istle" profile "bench/$1.ist" >"$output/$1.out" 2>"$output/$1.err"
    sed -n '/^By function/{n;n;p;q;}' "$output/$1.err" >"$output/$1.first"
    expect "the slow part of $1.ist" "$output/$1.first" "$2"
}
first_of calls ' fibonacci (bench/calls.ist:7)$'
first_of json ' json/[a-z]*$'
first_of text-patterns ' text-patterns/[a-z-]*$'

# Work between waits belongs to its function, not to what comes after each wait.
"$istle" profile profile/bursts.ist >"$output/bursts.out" 2>"$output/bursts.err"
sed -n '/^By function/{n;n;p;q;}' "$output/bursts.err" >"$output/bursts.first"
expect "work between waits" "$output/bursts.first" ' spin (profile/bursts.ist:7)$'

echo "tests/profile: $count checks, $failures failures"
[ "$failures" -eq 0 ]
