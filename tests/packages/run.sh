#!/bin/sh
# Tests the packages that left this repository (ADR-087), with the istle just built:
# sh tests/packages/run.sh <istle executable> <editors_test executable> <output directory>
#
# istle packages gets them at the commits of project-lock.ist, which needs a network the first time.
# Their tests, the examples of their documents and the site of docs/ run on the machine and on the
# tree walker, its oracle (ADR-033), both at the same time.

set -u

if [ "$1" = --one ]; then
    # --one <root> <istle> <project> <output directory>: everything on one evaluator.
    root=$2
    ISTLE=$3
    project=$4
    output=$5
    export ISTLE
    mkdir -p "$output" && cd "$output" || exit 1
    failures=0
    for package in "$project"/.packages/*/; do
        name=$(basename "$package")
        printf '%s: ' "$name"
        "$ISTLE" test "$package" || failures=$((failures + 1))
        printf '%s, checked: ' "$name"
        "$ISTLE" check "$package"*.ist || failures=$((failures + 1))
        printf '%s, linted: ' "$name"
        "$ISTLE" lint "$package"*.ist || failures=$((failures + 1))
        # Inside the project, so that the examples find the packages as a program does.
        printf '%s, ' "$name"
        sh "$root/tests/docs.sh" "$ISTLE" "$output/examples/$name" "${package}README.md" ||
            failures=$((failures + 1))
    done
    # The site of the documents has no broken link, by what the generator says and by its HTML
    # (ADR-069).
    printf 'site of docs/: '
    "$ISTLE" "$project/.packages/static-site-generator/main.ist" --link-titles --title Istle \
        "$root/docs" site || failures=$((failures + 1))
    printf 'site of docs/, links: '
    "$ISTLE" "$root/tests/site-links.ist" site || failures=$((failures + 1))
    grep -q '<a href="reference.html"><em>Istle Reference</em></a>' site/tutorial.html || {
        echo "a title in italics is not a link"
        failures=$((failures + 1))
    }
    # The tests delete what they make (ADR-063).
    for left in event-store-*.store static-site-generator-*; do
        if [ -e "$left" ]; then
            echo "a test left this behind: $left"
            failures=$((failures + 1))
        fi
    done
    [ "$failures" -eq 0 ]
    exit
fi

istle=$(cd "$(dirname "$1")" && pwd)/$(basename "$1")
editors_test=$(cd "$(dirname "$2")" && pwd)/$(basename "$2")
root=$(cd "$(dirname "$0")/../.." && pwd)
mkdir -p "$3" && project=$(cd "$3" && pwd) || exit 1

# A copy, so that nothing is written among the sources. What was fetched before stays.
cp "$root/tests/packages/project.ist" "$root/tests/packages/project-lock.ist" "$project" || exit 1
(cd "$project" && "$istle" packages fetch --locked) || exit 1

rm -rf "$project/machine" "$project/tree"
sh "$0" --one "$root" "$istle" "$project" "$project/machine" >"$project/machine.log" 2>&1 &
machine=$!
ISTLE_EVALUATOR=tree sh "$0" --one "$root" "$istle" "$project" "$project/tree" \
    >"$project/tree.log" 2>&1 &
tree=$!
status=0
wait "$machine" || status=1
wait "$tree" || status=1
cat "$project/machine.log"
echo "On the tree walker:"
cat "$project/tree.log"

# The static site generator colors every special form and every macro of the prelude.
printf 'colors of the static site generator, '
"$editors_test" "$project/.packages/static-site-generator/istle-colors.ist" || status=1
exit $status
