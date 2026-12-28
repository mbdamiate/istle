#!/bin/sh
# Tests istle --version, istle doctor, make install and make uninstall (ADR-093):
# sh tests/installing.sh <istle executable> <output directory>
#
# ci/release/test.sh tests istle doctor on systems without OpenSSL.
set -u

istle=$1
rm -rf "${2:?}"
mkdir -p "$2" || exit 1
output=$(cd "$2" && pwd)
# The make that runs this one gives no jobs nor variables to the one below.
unset MAKEFLAGS MFLAGS MAKELEVEL MAKEOVERRIDES

count=0
failures=0
fail() {
    echo "tests/installing: $1" >&2
    failures=$((failures + 1))
}

# check <name> <expected exit status> <expected output> <command...>
check() {
    name=$1
    expected_status=$2
    count=$((count + 1))
    printf '%s\n' "$3" >"$output/$name.expected"
    shift 3
    "$@" >"$output/$name.actual" 2>&1 </dev/null
    status=$?
    [ "$status" -eq "$expected_status" ] || fail "$name: exit status $status"
    diff -u "$output/$name.expected" "$output/$name.actual" >&2 || fail "$name failed"
}

version=$(cat VERSION)
check version 0 "istle $version" "$istle" --version

# --- istle doctor ---

# doctor <name> <expected exit status> <what git --version writes, or nothing for no git>: what it says
# from the line of git on, but for how to install it, which depends on the system.
doctor() {
    mkdir -p "$output/$1"
    if [ -n "$3" ]; then
        printf '#!/bin/sh\necho "%s"\n' "$3" >"$output/$1/git" && chmod +x "$output/$1/git"
    fi
    PATH="$output/$1" "$istle" doctor >"$output/$1.all" 2>"$output/$1.errors"
    status=$?
    [ "$status" -eq "$2" ] || fail "$1: exit status $status"
    head -n 1 "$output/$1.all" | grep -q "^istle $version, on " || fail "$1: another first line"
    grep -q '^OpenSSL [0-9.]*: found$' "$output/$1.all" || fail "$1: no OpenSSL"
    check "$1" 0 "$4" sed -n '/^git/,$ { s/^\(  to have it: \)..*/\1.../; p; }' "$output/$1.all"
}
without_git='
  without it, these do not work: istle packages
  to have it: ...'
doctor with-git 0 "git version 2.54.0 (Apple Git-157)" "git 2.54.0: found"
doctor with-the-oldest-git 0 "git version 2.12.0" "git 2.12.0: found"
doctor with-an-old-git 1 "git version 2.9.5" \
    "git 2.9.5: too old, as it has to be 2.12 or later$without_git"
doctor with-another-git 1 "something else" "git: missing$without_git"
doctor without-git 1 "" "git: missing$without_git"

# --- make install and make uninstall ---

make_quietly() {
    make "$@" INSTALLED_PROGRAM="$istle" DESTDIR="$output/system" PREFIX="/a prefix" \
        >"$output/make.log" 2>&1 || {
        fail "make $1 failed"
        cat "$output/make.log" >&2
    }
}
place="$output/system/a prefix"
files() { (cd "$place" && find . ! -type d | sort); }

make_quietly install
check installed 0 "./bin/istle
./share/doc/istle/LICENSE
./share/doc/istle/linenoise
./share/doc/istle/zlib
./share/doc/istle/zstd
./share/istle/tools/debug-adapter/debug-adapter.ist
./share/istle/tools/debug-adapter/main.ist
./share/istle/tools/language-server/language-server.ist
./share/istle/tools/language-server/main.ist
./share/istle/tools/language-server/references.ist
./share/istle/tools/messages/messages.ist" files
check installed-version 0 "istle $version" "$place/bin/istle" --version
check installed-tools 0 "6 files, 0 problems" "$place/bin/istle" check "$place"/share/istle/tools/*/*.ist

# What is not of Istle stays.
echo other >"$place/bin/other"
make_quietly install
make_quietly uninstall
check uninstalled 0 "./bin/other" files
[ ! -e "$place/share/istle" ] && [ ! -e "$place/share/doc/istle" ] || fail "directories were left"

echo "installing: $count checks, $failures failures"
[ "$failures" -eq 0 ]
