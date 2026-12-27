#!/bin/sh
# Runs after each edit that Claude Code makes with its Edit and Write tools: lays out the file, and
# for Istle also checks and lints it (see docs/tech-stack.md). Exit status 2 shows what is written
# to standard error to Claude. Whatever is missing, such as a build, is skipped in silence.
set -u
command -v jq >/dev/null 2>&1 || exit 0
file=$(jq -r '.tool_input.file_path // empty')
[ -f "$file" ] || exit 0

# The checkout that holds the file, since a session may edit a worktree other than its own.
directory=$(cd "$(dirname "$file")" && pwd -P) || exit 0
root=$(git -C "$directory" rev-parse --show-toplevel 2>/dev/null) || exit 0
[ -f "$root/include/istle.h" ] || exit 0
path=$directory/$(basename "$file")
path=${path#"$root"/}
cd "$root" || exit 0

problems=
# Runs a command, and keeps its output if it fails.
report() {
    output=$("$@" 2>&1) || problems="$problems$output
"
}

case $path in
# The two files that test what cannot be read, as in the Makefile.
tests/lang/fault-syntax.ist | tests/lang/fault-read-depth.ist) ;;
libraries/*.ist | packages/*.ist | tools/*.ist | tests/*.ist | editors/test/*.ist)
    [ -x build/istle ] || exit 0
    report ./build/istle format "$path"
    case $path in
    tests/lang/* | editors/test/*) ;; # many of these are wrong on purpose
    *)
        # A file that cannot be read already said so.
        if [ -z "$problems" ]; then
            report ./build/istle check "$path"
            report ./build/istle lint "$path"
        fi
        ;;
    esac
    ;;
libraries/repl/linenoise/*) ;; # not ours
core/*.[ch] | include/*.h | libraries/*.[ch] | cli/*.[ch] | tests/*.[ch])
    for formatter in clang-format /opt/homebrew/opt/llvm@22/bin/clang-format \
        /usr/local/opt/llvm@22/bin/clang-format; do
        if "$formatter" --version 2>/dev/null | grep -q 'version 22\.'; then
            report "$formatter" -i "$path"
            break
        fi
    done
    ;;
esac

[ -z "$problems" ] && exit 0
printf '%s' "$problems" >&2
exit 2
