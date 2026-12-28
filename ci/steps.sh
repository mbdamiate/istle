#!/bin/sh
# ci/steps.sh <system> <compiler> <log> <summary> <target>: runs the steps of CI for one compiler in
# the current directory, a copy of the commit under test. Every line of output goes to <log>; each
# step adds "name<TAB>ok|failed|skipped<TAB>seconds" to <summary>. A step that fails skips the rest.
# Only a line of progress for each step goes to the terminal. CI_MODE, from ci/changes.sh, runs only
# the examples of the documents ("docs") or nothing ("text"); the steps not run are skipped.
system=$1
compiler=$2
log=$3
summary=$4
target=$5

case $system in
linux)
    steps="make|make test|make packages-test|make format-check"
    if [ "$compiler" = clang ]; then
        steps="$steps|make -j4 tidy|make stress|make fuzz"
    fi
    ;;
*) steps="make|make test|make packages-test" ;;
esac
skipped=""
case ${CI_MODE:-full} in
text)
    skipped=$steps
    steps=""
    ;;
docs)
    skipped=$(echo "$steps" | sed 's/^make|//')
    steps="make|make build/test/istle|sh tests/docs.sh build/test/istle build/test/docs"
    steps="$steps|ISTLE_EVALUATOR=tree sh tests/docs.sh build/test/istle build/test/docs-tree"
    ;;
esac

# Every make runs as many jobs as the machine has processors, and so do the tests (tests/run.sh),
# unless CI_JOBS gives fewer, for a machine with little memory.
jobs=${CI_JOBS:-$(getconf _NPROCESSORS_ONLN 2>/dev/null || echo 1)}
MAKEFLAGS="-j$jobs"
TEST_JOBS=$jobs
export MAKEFLAGS TEST_JOBS

: >"$log"
: >"$summary"
status=0
IFS='|'
for step in $steps; do
    if [ $status -ne 0 ]; then
        printf '%s\tskipped\t0\n' "$step" >>"$summary"
        echo "$target: $compiler: $step skipped"
        continue
    fi
    printf '=== step: %s\n' "$step" >>"$log"
    printf '%s: %s: %s ... ' "$target" "$compiler" "$step"
    start=$(date +%s)
    (IFS=' ' && CC=$compiler && export CC && eval "$step") >>"$log" 2>&1
    result=$?
    seconds=$(($(date +%s) - start))
    if [ $result -eq 0 ]; then
        printf '%s\tok\t%s\n' "$step" "$seconds" >>"$summary"
        echo "ok ($seconds s)"
    else
        printf '=== failed: %s (status %s)\n' "$step" "$result" >>"$log"
        printf '%s\tfailed\t%s\n' "$step" "$seconds" >>"$summary"
        echo "FAILED ($seconds s), see build/ci/$(basename "$log")"
        status=1
    fi
done
for step in $skipped; do
    printf '%s\tskipped (text only)\t0\n' "$step" >>"$summary"
    echo "$target: $compiler: $step skipped (text only)"
done
exit $status
