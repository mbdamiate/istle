#!/bin/sh
# Runs the examples of the documents: sh tests/docs.sh <istle executable> <output directory>
#
# An example is a block marked lisp followed at once, after blank lines only, by a block marked
# output. Each one runs alone, as a program of its own, in an empty directory, and what it prints is
# compared with the block of output: stdout, then stderr, then a line with the exit status when it
# is not zero, as tests/lang.sh does. A block marked lisp test holds tests, which istle test runs.
# istle check must find no problem in an example that runs without a fault.

set -u

mkdir -p "$2" || exit 1
istle=$(cd "$(dirname "$1")" && pwd)/$(basename "$1")
output=$(cd "$2" && pwd)
root=$(cd "$(dirname "$0")/.." && pwd)

count=0
failures=0

for document in README.md docs/reference.md docs/tutorial.md docs/event-store.md docs/language-server.md docs/static-site-generator.md docs/web-framework.md; do
    [ -f "$root/$document" ] || continue
    name=$(basename "$document" .md)
    rm -rf "${output:?}/$name"
    mkdir -p "$output/$name"
    # The project of the examples, which finds the packages that a document is about (ADR-090).
    {
        echo '(table :name "examples" :packages (table'
        for package in "$root"/packages/*/; do
            echo "\"$(basename "$package")\" (table :directory \"${package%/}\")"
        done
        echo '))'
    } >"$output/$name/project.ist"
    # Writes <line>.ist and <line>.expected for each example, named after the line of its code.
    awk -v directory="$output/$name" '
        function finish_code() { code_end = NR; state = "after" }
        state == "code" && /^```$/ { finish_code(); next }
        state == "code" { code = code $0 "\n"; next }
        state == "output" && /^```$/ {
            printf "%s", code > (directory "/" start ".ist")
            printf "%s", text > (directory "/" start ".expected")
            close(directory "/" start ".ist"); close(directory "/" start ".expected")
            state = ""; next
        }
        state == "output" { text = text $0 "\n"; next }
        state == "after" && /^$/ { next }
        state == "after" && /^```output$/ { state = "output"; text = ""; next }
        state == "after" { state = "" }
        /^```lisp( test)?$/ {
            state = "code"; code = ""; start = NR
            if ($2 == "test") { printf "" > (directory "/" start ".test") }
            next
        }
    ' "$root/$document" || exit 1
    for source in "$output/$name"/*.ist; do
        [ "$(basename "$source")" != project.ist ] || continue
        line=$(basename "$source" .ist)
        count=$((count + 1))
        work="$output/$name/$line.run"
        mkdir -p "$work"
        command=
        if [ -f "$output/$name/$line.test" ]; then
            command=test
        fi
        (cd "$work" && "$istle" $command "$source" >"$work/stdout" 2>"$work/stderr")
        status=$?
        cat "$work/stdout" "$work/stderr" >"$output/$name/$line.actual"
        if [ "$status" -ne 0 ]; then
            echo "exit status $status" >>"$output/$name/$line.actual"
        fi
        if ! diff -u "$output/$name/$line.expected" "$output/$name/$line.actual" >&2; then
            echo "tests/docs: the example at $document:$line failed" >&2
            failures=$((failures + 1))
        fi
        # istle check finds no problem in a program that runs without a fault (ADR-047).
        if [ -z "$command" ] && [ "$status" -eq 0 ]; then
            checked=$(cd "$work" && "$istle" check "$source")
            if [ "$checked" != "1 file, 0 problems" ]; then
                echo "$checked" >&2
                echo "tests/docs: istle check found problems in the example at $document:$line" >&2
                failures=$((failures + 1))
            fi
        fi
    done
done

echo "docs: $count examples, $failures failures"
[ "$failures" -eq 0 ]
