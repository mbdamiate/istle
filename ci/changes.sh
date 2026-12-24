#!/bin/sh
# ci/changes.sh <commit>: what the commit changes against its merge base with origin/main (or with
# CI_BASE), for the shortcut of CI (see docs/tech-stack.md). Prints one word, then the changed files,
# one per line:
#
#   text   only files of plain text, which no test reads: CI runs nothing
#   docs   also Istle Reference, Istle Tutorial or Istle Event Store, whose examples run: CI runs only those
#   full   anything else, or no base to compare with: CI runs every step
commit=$1
text_files="STATUS.md README.md GLOSSARY.md LICENSE docs/roadmap.md docs/adrs.md docs/ideas.md
docs/benchmarks.md docs/tech-stack.md"
docs_files="docs/reference.md docs/tutorial.md docs/event-store.md"

base=$(git merge-base "$commit" "${CI_BASE:-origin/main}" 2>/dev/null)
if [ -z "$base" ]; then
    echo full
    exit 0
fi
files=$(git diff --name-only "$base" "$commit")
if [ -z "$files" ]; then
    echo full # main itself, or nothing to compare
    exit 0
fi

mode=text
for file in $files; do
    case " $(echo $text_files) " in
    *" $file "*) continue ;;
    esac
    case " $docs_files " in
    *" $file "*) mode=docs ;;
    *) mode=full ;;
    esac
    [ $mode = full ] && break
done
echo $mode
[ $mode = full ] || echo "$files"
