#!/bin/sh
# Runs the tests of the projects: sh tests/projects.sh <istle executable> <output directory>
#
# Each projects/<name>/ has its tests in files that end in -test.ist, which istle test finds. They
# run in an empty directory, where they can leave files. istle check and istle lint look at all the
# files of each project, and at those of the plugins written in Istle.

set -u

istle=$(cd "$(dirname "$1")" && pwd)/$(basename "$1")
root=$(cd "$(dirname "$0")/.." && pwd)
rm -rf "${2:?}"
mkdir -p "$2" && cd "$2" || exit 1

failures=0
for project in "$root"/projects/*/; do
    printf '%s: ' "$(basename "$project")"
    "$istle" test "$project" || failures=$((failures + 1))
    # istle check finds no problem in the files of a project, nor in those of the plugins in Istle.
    printf '%s, checked: ' "$(basename "$project")"
    "$istle" check "$project"*.ist || failures=$((failures + 1))
    # Nor does istle lint warn about anything in them.
    printf '%s, linted: ' "$(basename "$project")"
    "$istle" lint "$project"*.ist || failures=$((failures + 1))
done
# The tests of the event store delete their stores (ADR-063).
for store in event-store-*.store; do
    if [ -e "$store" ]; then
        echo "a test left its store behind: $store"
        failures=$((failures + 1))
    fi
done
printf 'plugins, checked: '
"$istle" check "$root"/plugins/*/*.ist || failures=$((failures + 1))
printf 'plugins, linted: '
"$istle" lint "$root"/plugins/*/*.ist || failures=$((failures + 1))
[ "$failures" -eq 0 ]
