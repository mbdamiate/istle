#!/bin/sh
# Runs the tests of the projects: sh tests/projects.sh <istle executable> <output directory>
#
# Each packages/<name>/ and tools/<name>/ has its tests in files that end in -test.ist, which
# istle test finds. They run in an empty directory, where they can leave files. istle check and
# istle lint look at all the files of each project, and tests/libraries.ist at those of the
# libraries written in Istle. The static site generator also makes the site of docs/, whose links
# are checked.

set -u

istle=$(cd "$(dirname "$1")" && pwd)/$(basename "$1")
root=$(cd "$(dirname "$0")/.." && pwd)
rm -rf "${2:?}"
mkdir -p "$2" && cd "$2" || exit 1

failures=0
# The tests of the debug adapter start it, and programs, as an editor does. Only the machine stops for
# the debugger (ADR-089), so they do not run on the tree walker.
ISTLE=$istle
ISTLE_DEBUG_ADAPTER=$root/tools/debug-adapter/main.ist
export ISTLE ISTLE_DEBUG_ADAPTER
for project in "$root"/packages/*/ "$root"/tools/*/; do
    if [ "$(basename "$project")" != debug-adapter ] || [ "${ISTLE_EVALUATOR:-}" != tree ]; then
        printf '%s: ' "$(basename "$project")"
        "$istle" test "$project" || failures=$((failures + 1))
    fi
    # istle check finds no problem in the files of a project.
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
# The site of the documents has no broken link, by what the generator says and by its HTML (ADR-069).
printf 'site of docs/: '
"$istle" "$root/packages/static-site-generator/main.ist" --link-titles --title Istle "$root/docs" site ||
    failures=$((failures + 1))
printf 'site of docs/, links: '
"$istle" "$root/tests/site-links.ist" site || failures=$((failures + 1))
grep -q '<a href="reference.html"><em>Istle Reference</em></a>' site/tutorial.html || {
    echo "a title in italics is not a link"
    failures=$((failures + 1))
}
for left in static-site-generator-*; do
    if [ -e "$left" ]; then
        echo "a test left its site behind: $left"
        failures=$((failures + 1))
    fi
done
printf 'libraries: '
"$istle" "$root/tests/libraries.ist" "$root"/libraries/*/*.ist || failures=$((failures + 1))
# So does the program of istle packages, with the names that the executable adds for it (ADR-092).
{
    printf '(define read-project nil) (define read-lock nil) '
    printf '(define repository? nil) (define current-project nil) '
    cat "$root/cli/packages.ist"
} >packages.ist
printf 'istle packages, checked: '
"$istle" check packages.ist || failures=$((failures + 1))
printf 'istle packages, linted: '
"$istle" lint packages.ist || failures=$((failures + 1))
[ "$failures" -eq 0 ]
