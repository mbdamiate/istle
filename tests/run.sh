#!/bin/sh
# Runs every test: sh tests/run.sh <jobs> <output directory> <istle executable> <test binary> ...
#
# Each test binary runs on the machine, then on the tree walker that is its oracle (ADR-033); the
# fuzzer compares the two itself, so it runs once. The language tests and the examples of the
# documents run on both as well, and so do the tests of the
# projects, of the service of docs/services.md and of istle packages. Only the
# machine takes the samples of istle profile (ADR-086) and stops for istle debug (ADR-089), so their
# tests run once, and so do those of installing, which evaluate almost nothing. Up to <jobs> runs go at the same time, each with its output and its exit status in
# <output directory>; the outputs show in a fixed order once all of them have ended, so that the log
# reads the same whatever the number of jobs.
set -u

if [ "$1" = --one ]; then
    # --one <output directory> <name> <evaluator> <command> ...: a single run, for xargs.
    output=$2
    name=$3
    evaluator=$4
    shift 4
    if [ "$evaluator" = tree ]; then
        ISTLE_EVALUATOR=tree
        export ISTLE_EVALUATOR
    fi
    "$@" >"$output/$name.log" 2>&1
    echo $? >"$output/$name.status"
    exit 0
fi

jobs=$1
output=$2
istle=$3
shift 3
build=$(dirname "$output")
# The descriptors that make gives its jobs belong to make, not to the tests.
exec 3>&- 4>&- 5>&- 6>&- 7>&- 8>&- 9>&-
mkdir -p "$output" || exit 1
rm -f "$output"/*.log "$output"/*.status

# One line for each run: its name, its evaluator and its command, in the order of the outputs.
runs() {
    for binary in "$@"; do
        echo "$(basename "$binary").machine machine $binary"
    done
    echo "language.machine machine sh tests/lang.sh $istle $build/lang"
    echo "documents.machine machine sh tests/docs.sh $istle $build/docs"
    echo "projects.machine machine sh tests/projects.sh $istle $build/projects"
    echo "services.machine machine sh tests/services.sh $istle $build/services"
    echo "packages.machine machine sh tests/packages.sh $istle $build/packages"
    echo "installing.machine machine sh tests/installing.sh $istle $build/installing"
    echo "profile.machine machine sh tests/profile.sh $istle $build/profile"
    echo "debug.machine machine sh tests/debug.sh $istle $build/debug"
    for binary in "$@"; do
        case $binary in
        */fuzz_test) ;;
        *) echo "$(basename "$binary").tree tree $binary" ;;
        esac
    done
    echo "language.tree tree sh tests/lang.sh $istle $build/lang-tree"
    echo "documents.tree tree sh tests/docs.sh $istle $build/docs-tree"
    echo "projects.tree tree sh tests/projects.sh $istle $build/projects-tree"
    echo "services.tree tree sh tests/services.sh $istle $build/services-tree"
    echo "packages.tree tree sh tests/packages.sh $istle $build/packages-tree"
}

runs "$@" | xargs -P "$jobs" -L 1 sh "$0" --one "$output"

status=0
heading=no
for name in $(runs "$@" | cut -d ' ' -f 1); do
    case $name in
    *.tree)
        if [ "$heading" = no ]; then
            echo "On the tree walker:"
            heading=yes
        fi
        ;;
    esac
    cat "$output/$name.log"
    [ "$(cat "$output/$name.status" 2>/dev/null)" = 0 ] || status=1
done
exit $status
