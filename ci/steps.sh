#!/bin/sh
# ci/steps.sh <system> <compiler> <log> <summary>: runs the steps of CI for one compiler in the
# current directory, a copy of the commit under test. Every line of output goes to <log>; each step
# adds "name<TAB>ok|failed|skipped<TAB>seconds" to <summary>. A step that fails skips the rest.
system=$1
compiler=$2
log=$3
summary=$4

case $system in
linux)
    steps="make|make test|make format-check"
    if [ "$compiler" = clang ]; then
        steps="$steps|make -j4 tidy|make stress|make fuzz"
    fi
    ;;
*) steps="make|make test" ;;
esac

: >"$log"
: >"$summary"
status=0
IFS='|'
for step in $steps; do
    if [ $status -ne 0 ]; then
        printf '%s\tskipped\t0\n' "$step" >>"$summary"
        continue
    fi
    printf '=== step: %s\n' "$step" >>"$log"
    start=$(date +%s)
    (IFS=' ' && CC=$compiler && export CC && eval "$step") >>"$log" 2>&1
    result=$?
    seconds=$(($(date +%s) - start))
    if [ $result -eq 0 ]; then
        printf '%s\tok\t%s\n' "$step" "$seconds" >>"$summary"
    else
        printf '=== failed: %s (status %s)\n' "$step" "$result" >>"$log"
        printf '%s\tfailed\t%s\n' "$step" "$seconds" >>"$summary"
        status=1
    fi
done
exit $status
