#!/bin/sh
# Installs Istle from a built program of its releases (ADR-094), without sudo:
#
#   curl -fsSL https://github.com/mbdamiate/istle/releases/latest/download/install.sh | sh
#
# After "| sh -s --" come the options, which --help shows. Each release has its own copy of this
# file, which installs that release. ISTLE_RELEASES gives another address for them, for the tests.
set -eu
umask 022

# ci/release.sh writes the version here in the copy of each release.
release_version=

usage() {
    cat <<'END'
usage: install.sh [--prefix directory] [--version number] [--uninstall]

  --prefix directory  where to install, in bin/ and share/ inside it (default: ~/.local)
  --version number    the version to install, such as 0.1.0 (default: that of this installer)
  --uninstall         remove what this installer installed there
END
}

fail() {
    echo "install.sh: $*" >&2
    exit 1
}

# at_least <version> <major> <minor>
at_least() {
    major=${1%%.*}
    minor=0
    case $1 in
    *.*) minor=${1#*.} minor=${minor%%.*} ;;
    esac
    case $major$minor in
    *[!0-9]* | '') return 1 ;;
    esac
    [ "$major" -gt "$2" ] || { [ "$major" -eq "$2" ] && [ "$minor" -ge "$3" ]; }
}

from_source="build Istle from its source, as https://github.com/mbdamiate/istle says"

# Sets system and architecture, or refuses a machine that no built program serves.
find_system() {
    architecture=$(uname -m)
    case $(uname -s) in
    Linux)
        system=linux
        # Such as "glibc 2.34". Other C libraries, as that of Alpine, do not know the name.
        library=$(getconf GNU_LIBC_VERSION 2>/dev/null) || library=
        [ -n "$library" ] ||
            fail "the built programs need glibc, which this system does not have: $from_source"
        at_least "${library#glibc }" 2 34 ||
            fail "the built programs need glibc 2.34 or later, and this system has ${library#glibc }: $from_source"
        ;;
    Darwin)
        system=macos
        release=$(sw_vers -productVersion)
        at_least "$release" 15 0 ||
            fail "the built programs need macOS 15 or later, and this is $release: $from_source"
        # A shell under Rosetta says x86_64 on Apple silicon.
        [ "$(sysctl -n sysctl.proc_translated 2>/dev/null)" != 1 ] || architecture=arm64
        ;;
    *) fail "there are built programs only for Linux and macOS, and this is $(uname -s)" ;;
    esac
    case $architecture in
    arm64 | aarch64) architecture=arm64 ;;
    x86_64 | amd64) architecture=x86_64 ;;
    *) fail "there are built programs only for x86_64 and arm64, and this is $architecture: $from_source" ;;
    esac
}

# get <address> <file>
get() {
    curl -fsSL --proto '=https,file' --proto-redir '=https' -o "$2" "$1" || fail "cannot get $1"
}

digest_of() {
    if command -v sha256sum >/dev/null 2>&1; then
        sha256sum "$1"
    else
        shasum -a 256 "$1"
    fi | cut -d ' ' -f 1
}

# remove_files <list>: removes the files of a list from the prefix, and the directories of Istle that
# are then empty. A list with any other path removes nothing.
remove_files() {
    while IFS= read -r file; do
        case /$file/ in
        */../*) fail "$list has a path that is not of Istle: $file" ;;
        /bin/?* | /share/?*) ;;
        *) fail "$list has a path that is not of Istle: $file" ;;
        esac
    done <"$1"
    while IFS= read -r file; do
        rm -f "${prefix:?}/${file:?}"
        directory=$(dirname "$file")
        while :; do
            case $directory in
            share/istle | share/istle/* | share/doc/istle | share/doc/istle/*) ;;
            *) break ;;
            esac
            rmdir "${prefix:?}/${directory:?}" 2>/dev/null || break
            directory=$(dirname "$directory")
        done
    done <"$1"
}

uninstall() {
    [ -f "$list" ] || fail "this installer installed nothing in $prefix"
    # The list goes last, so that a removal that stops in the middle can be repeated.
    { cat "$list" && echo share/istle/installed-files; } >"$work/installed"
    remove_files "$work/installed"
    echo "Istle was removed from $prefix"
}

install_istle() {
    find_system
    if [ ! -f "$list" ] && { [ -e "$prefix/bin/istle" ] || [ -L "$prefix/bin/istle" ]; }; then
        fail "$prefix/bin/istle was not put there by this installer: remove it, or choose another place with --prefix"
    fi

    name=istle-$version-$system-$architecture
    address=$releases/download/v$version
    echo "Getting $address/$name.tar.gz"
    get "$address/$name.tar.gz" "$work/$name.tar.gz"
    get "$address/$name.sha256" "$work/$name.sha256"
    expected=$(cut -d ' ' -f 1 "$work/$name.sha256")
    actual=$(digest_of "$work/$name.tar.gz")
    [ -n "$expected" ] && [ "$actual" = "$expected" ] ||
        fail "the SHA-256 of $name.tar.gz is $actual, and not $expected: nothing was installed"
    tar -xzf "$work/$name.tar.gz" -C "$work"
    [ "$("$work/$name/bin/istle" --version)" = "istle $version" ] ||
        fail "the built program does not run on this system: nothing was installed"

    # The list has the files of both versions while they change, so that an installation that stops
    # in the middle can still be repeated or removed.
    (cd "$work/$name" && find . ! -type d | sed 's|^\./||' | sort) >"$work/new"
    : >"$work/old"
    [ ! -f "$list" ] || sort "$list" >"$work/old"
    mkdir -p "$prefix/share/istle"
    sort -u "$work/old" "$work/new" >"$work/both"
    cp "$work/both" "$list"
    while IFS= read -r file; do
        mkdir -p "$(dirname "$prefix/$file")"
        # A rename, so that an Istle that is running goes on with the file that it has.
        cp -p "$work/$name/$file" "$prefix/$file.new"
        mv -f "$prefix/$file.new" "$prefix/$file"
    done <"$work/new"
    comm -23 "$work/old" "$work/new" >"$work/left"
    remove_files "$work/left"
    cp "$work/new" "$list"

    echo "istle $version is in $prefix/bin"
    found=$(command -v istle) || found=
    if [ "$found" != "$prefix/bin/istle" ]; then
        if [ -n "$found" ]; then
            echo "but istle runs $found, which comes first in the PATH."
        else
            echo "but that directory is not in the PATH."
        fi
        echo "Add this line to the file that your shell reads as it starts, such as ~/.profile or ~/.zshrc:"
        echo "  export PATH=\"$prefix/bin:\$PATH\""
    fi
    echo
    # What is missing in the system is for the user to install, and Istle runs without it.
    "$prefix/bin/istle" doctor || :
}

# Everything is in functions, so that a download that stops in the middle runs nothing.
main() {
    prefix=
    version=$release_version
    action=install_istle
    while [ $# -gt 0 ]; do
        case $1 in
        --prefix | --version)
            [ $# -ge 2 ] && [ -n "$2" ] || fail "$1 needs a value"
            if [ "$1" = --prefix ]; then prefix=$2; else version=${2#v}; fi
            shift
            ;;
        --uninstall) action=uninstall ;;
        --help)
            usage
            exit 0
            ;;
        *)
            usage >&2
            exit 2
            ;;
        esac
        shift
    done
    if [ -z "$prefix" ]; then
        [ -n "${HOME:-}" ] || fail "there is no HOME: choose a place with --prefix"
        prefix=$HOME/.local
    fi
    case $prefix in
    /*) ;;
    *) prefix=$PWD/$prefix ;;
    esac
    prefix=${prefix%/}
    [ -n "$prefix" ] || fail "choose another place than / with --prefix"
    case $version in
    '') [ "$action" = uninstall ] || fail "choose a version with --version" ;;
    *[!0-9a-z.-]*) fail "expected a version, such as 0.1.0, and not $version" ;;
    esac
    releases=${ISTLE_RELEASES:-https://github.com/mbdamiate/istle/releases}
    list=$prefix/share/istle/installed-files
    work=$(mktemp -d)
    trap 'rm -rf "${work:?}"' EXIT
    trap 'exit 1' HUP INT TERM
    "$action"
}

main "$@"
