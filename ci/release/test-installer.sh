#!/bin/sh
# ci/release/test-installer.sh <name> <directory> <output directory> [refused]: tests the installer
# (ADR-094) of the release in <directory>/releases, whose built program for this machine is <name>.
# With "refused", this is a system that the installer has to refuse. The output directory has to be
# new. ci/release.sh runs it, on the same clean systems as ci/release/test.sh.
set -u
name=$1
releases=$2/releases
mkdir "$3" && cd "$3" || exit 1
output=$PWD
version=${name#istle-}
version=${version%-*-*}
installer=$releases/download/v$version/install.sh
ISTLE_RELEASES=file://$releases
HOME="$output/a home"
export ISTLE_RELEASES HOME
mkdir "$HOME"

# A clean system may not have curl, which the command of README.md starts with.
if ! command -v curl >/dev/null 2>&1; then
    if command -v apt-get >/dev/null 2>&1; then
        { apt-get update && apt-get install -y --no-install-recommends curl; } >curl.log 2>&1
    else
        apk add curl >curl.log 2>&1
    fi || {
        cat curl.log
        exit 1
    }
fi

failures=0
fail() {
    echo "failed: $1"
    cat out
    failures=$((failures + 1))
}
# install <what> <expected exit status> <text> [option ...]: as the command of README.md, with this
# text somewhere in what it writes.
install() {
    what=$1
    expected=$2
    text=$3
    shift 3
    sh -s -- "$@" <"$installer" >out 2>&1
    status=$?
    [ "$status" -eq "$expected" ] || fail "$what: exit status $status"
    grep -qF -- "$text" out || fail "$what: without \"$text\""
}
files() { (cd "$1" && find . ! -type d | sort); }
nothing_in() { [ -z "$(files "$1")" ] || fail "$2: left files"; }

if [ "${4:-}" = refused ]; then
    install "a system without glibc" 1 "need glibc, which this system does not have"
    nothing_in "$HOME" "a system without glibc"
    [ "$failures" -eq 0 ] || exit 1
    echo "refused, as it has to be"
    exit
fi

place=$HOME/.local
tar -xzf "$releases/download/v$version/$name.tar.gz" || exit 1

# same_files <what>: the files in the place are those of the file expected.
same_files() {
    files "$place" >actual
    # Some clean systems have no diff.
    [ "$(cat expected)" = "$(cat actual)" ] || {
        cat actual
        fail "$1: other files"
    }
}

# --- Installing, updating and removing ---

install "installing" 0 "but that directory is not in the PATH."
grep -qF "export PATH=\"$place/bin:\$PATH\"" out || fail "installing: without the line of the PATH"
grep -q '^OpenSSL ' out || fail "installing: without istle doctor"
[ "$("$place/bin/istle" --version)" = "istle $version" ] || fail "the program that was installed"
{ files "$name" && echo ./share/istle/installed-files; } | sort >expected
same_files "installing"
[ "$(ls -A "$HOME")" = .local ] || fail "it wrote outside of ~/.local"

# An older version had another file, and the user has one beside those of Istle.
mkdir -p "$place/share/istle/tools/old"
echo old >"$place/share/istle/tools/old/old.ist"
echo share/istle/tools/old/old.ist >>"$place/share/istle/installed-files"
echo other >"$place/bin/other"
clean_path=$PATH
PATH=$place/bin:$clean_path
install "updating" 0 "istle $version is in $place/bin"
PATH=$clean_path
! grep -q PATH out || fail "updating: speaks of the PATH"
echo ./bin/other >>expected
sort -o expected expected
same_files "updating"
[ ! -e "$place/share/istle/tools/old" ] || fail "an update left a directory"

install "removing" 0 "Istle was removed from $place" --uninstall
echo ./bin/other >expected
same_files "removing"
[ ! -e "$place/share/istle" ] && [ ! -e "$place/share/doc/istle" ] || fail "removing left directories"
install "removing again" 1 "installed nothing in $place" --uninstall

install "another place" 0 "istle $version is in $output/another place/bin" \
    --prefix "another place" --version "$version"
printf 'bin/istle\nshare/../../stolen\n' >"another place/share/istle/installed-files"
echo kept >stolen
install "a list with another path" 1 "a path that is not of Istle" \
    --prefix "another place" --uninstall
[ -f stolen ] && [ -f "another place/bin/istle" ] || fail "a list with another path removed files"

# --- What it refuses, and leaves as it was ---

mkdir -p mine/bin && echo mine >mine/bin/istle
install "an istle of others" 1 "was not put there by this installer" --prefix mine
[ "$(files mine)" = ./bin/istle ] && [ "$(cat mine/bin/istle)" = mine ] ||
    fail "it changed an istle of others"

mkdir empty
install "a version that does not exist" 1 "cannot get" --prefix empty --version 999.0.0
install "a version that is not one" 1 "expected a version" --prefix empty --version ../1
install "an unknown option" 2 "usage:" --prefix empty --other
install "the root" 1 "choose another place" --prefix /
mkdir -p "changed/download/v$version"
cp "$releases/download/v$version/$name".* "changed/download/v$version"
echo changed >>"changed/download/v$version/$name.tar.gz"
ISTLE_RELEASES=file://$output/changed
install "another digest" 1 "nothing was installed" --prefix empty
ISTLE_RELEASES=file://$releases

# answer <directory> <command> <script>: a command that answers as that of another system.
answer() {
    mkdir -p "$1"
    printf '#!/bin/sh\n%s\n' "$3" >"$1/$2" && chmod +x "$1/$2"
}
# uname_of <directory> <system> <architecture>
uname_of() { answer "$1" uname "if [ \"\$1\" = -s ]; then echo $2; else echo $3; fi"; }
# refuse <directory> <text>
refuse() {
    PATH=$output/$1:$clean_path
    install "$1" 1 "$2" --prefix empty
    PATH=$clean_path
}
uname_of freebsd FreeBSD amd64
refuse freebsd "only for Linux and macOS"
uname_of risc-v Linux riscv64
answer risc-v getconf "echo glibc 2.41"
refuse risc-v "only for x86_64 and arm64"
uname_of old-glibc Linux x86_64
answer old-glibc getconf "echo glibc 2.31"
refuse old-glibc "this system has 2.31"
uname_of old-macos Darwin arm64
answer old-macos sw_vers "echo 14.7.1"
refuse old-macos "this is 14.7.1"
nothing_in empty "a refusal"

# A download that stops before the end of the file runs nothing.
sed '$d' "$installer" | sh >out 2>&1 || fail "a download that stopped: exit status"
[ ! -s out ] && [ ! -e "$place/bin/istle" ] || fail "a download that stopped did something"

[ "$failures" -eq 0 ] || exit 1
echo "the installer: all passed"
