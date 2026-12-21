#!/bin/sh
# Runs the tests of the projects: sh tests/projects.sh <istle executable> <output directory>
#
# Each projects/<name>/ has its tests in files that end in -test.ist, which istle test runs in an
# empty directory, where they can leave files.

set -u

istle=$(cd "$(dirname "$1")" && pwd)/$(basename "$1")
root=$(cd "$(dirname "$0")/.." && pwd)
rm -rf "${2:?}"
mkdir -p "$2" && cd "$2" || exit 1

failures=0
for project in "$root"/projects/*/; do
    printf '%s: ' "$(basename "$project")"
    "$istle" test "$project"*-test.ist || failures=$((failures + 1))
done
[ "$failures" -eq 0 ]
