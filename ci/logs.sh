#!/bin/sh
# ci/logs.sh: reads the logs that ci/run.sh leaves in build/ci/ (see docs/tech-stack.md).
#
#   ci/logs.sh                      the latest runs, one line each
#   ci/logs.sh <run> ...            the steps of each run that matches, and why a step failed
#   ci/logs.sh --compare <a> <b>    the steps whose result differs between two runs
#   ci/logs.sh --markdown <run> ... the same as <run>, for a comment on a pull request
#
# A run is named date-commit-system-architecture-compiler; any part of the name picks it, such as a
# commit or "linux-arm64-gcc".
set -u
directory=$(git rev-parse --show-toplevel 2>/dev/null || pwd)/build/ci

# The summaries whose name contains $1, oldest first.
matching() {
    ls "$directory"/*"$1"*.summary 2>/dev/null | sort
}

result_of() {
    if grep -q "	failed	" "$1"; then
        echo failed
    elif [ -f "${1%.summary}.changes" ]; then
        echo "ok (text only)"
    else
        echo ok
    fi
}

seconds_of() {
    awk -F '	' '{ total += $3 } END { print total + 0 }' "$1"
}

# The lines of the log of a failed step that explain it: what the sanitizers, the compiler, the
# differences of expected output and the fuzzer say, a process that the system killed, or else the
# last lines of the step.
explain() {
    log=$1
    step=$2
    awk -v step="$step" '
        $0 == "=== step: " step { inside = 1; next }
        /^=== (step|failed): / { inside = 0 }
        inside { print }
    ' "$log" >"$directory/.step"
    pattern='ERROR: (Address|Leak|Undefined)Sanitizer|^SUMMARY:|runtime error|error:|warning:|^--- |^\+\+\+ |^@@|^[-+]|fuzz: seed|failed|FAIL|differ|^Killed|^Terminated'
    if grep -E -q "$pattern" "$directory/.step"; then
        grep -E "$pattern" "$directory/.step" | head -n 40
    else
        tail -n 20 "$directory/.step"
    fi
    rm -f "$directory/.step"
}

list() {
    summaries=$(ls "$directory"/*.summary 2>/dev/null | sort | tail -n 20)
    if [ -z "$summaries" ]; then
        echo "no runs in build/ci/"
        return
    fi
    printf '%-44s %-7s %s\n' run result seconds
    for summary in $summaries; do
        printf '%-44s %-7s %s\n' "$(basename "$summary" .summary)" "$(result_of "$summary")" \
            "$(seconds_of "$summary")"
    done
}

show() {
    summary=$1
    name=$(basename "$summary" .summary)
    echo "$name: $(result_of "$summary"), $(seconds_of "$summary") s, log in build/ci/$name.log"
    while IFS='	' read -r step result seconds; do
        printf '  %-20s %-20s %s s\n' "$result" "$step" "$seconds"
    done <"$summary"
    if [ -f "${summary%.summary}.changes" ]; then
        echo "  only text changed:"
        sed 's/^/    /' "${summary%.summary}.changes"
    fi
    grep "	failed	" "$summary" | cut -f 1 | while IFS= read -r step; do
        echo "  why $step failed:"
        explain "${summary%.summary}.log" "$step" | sed 's/^/    /'
    done
}

markdown() {
    summary=$1
    name=$(basename "$summary" .summary)
    echo "**$name**: $(result_of "$summary"), $(seconds_of "$summary") s"
    echo
    echo "| Step | Result | Seconds |"
    echo "| --- | --- | --- |"
    while IFS='	' read -r step result seconds; do
        echo "| \`$step\` | $result | $seconds |"
    done <"$summary"
    if [ -f "${summary%.summary}.changes" ]; then
        echo
        echo "Only text changed: $(sed 's/.*/`&`/' "${summary%.summary}.changes" | paste -s -d ' ' - | sed 's/ /, /g')."
    fi
    grep "	failed	" "$summary" | cut -f 1 | while IFS= read -r step; do
        echo
        echo "Why \`$step\` failed:"
        echo
        echo '```'
        explain "${summary%.summary}.log" "$step"
        echo '```'
    done
    echo
}

compare() {
    a=$(matching "$1" | tail -n 1)
    b=$(matching "$2" | tail -n 1)
    [ -n "$a" ] || { echo "no run matches $1" >&2; exit 2; }
    [ -n "$b" ] || { echo "no run matches $2" >&2; exit 2; }
    echo "$(basename "$a" .summary) against $(basename "$b" .summary):"
    cut -f 1,2 "$a" | sort >"$directory/.a"
    cut -f 1,2 "$b" | sort >"$directory/.b"
    differences=$(join -t '	' -a 1 -a 2 -e none -o 0,1.2,2.2 "$directory/.a" "$directory/.b" |
        awk -F '	' '$2 != $3 { printf "  %-20s %s, then %s\n", $1, $2, $3 }')
    rm -f "$directory/.a" "$directory/.b"
    if [ -z "$differences" ]; then
        echo "  every step has the same result"
    else
        echo "$differences"
    fi
}

case ${1:-} in
"") list ;;
--compare)
    [ $# -eq 3 ] || { echo "usage: ci/logs.sh --compare <run> <run>" >&2; exit 2; }
    compare "$2" "$3"
    ;;
--markdown)
    shift
    for run in "$@"; do
        for summary in $(matching "$run"); do markdown "$summary"; done
    done
    ;;
*)
    for run in "$@"; do
        found=$(matching "$run")
        [ -n "$found" ] || { echo "no run matches $run" >&2; exit 2; }
        for summary in $found; do show "$summary"; done
    done
    ;;
esac
