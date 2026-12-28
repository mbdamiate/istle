#!/bin/sh
# ci/release.sh [linux|macos]: makes the built program of Istle for this architecture (ADR-093), from
# the commit at HEAD, and tests it as on a clean machine:
#
#   build/release/istle-<version>-<system>-<architecture>.tar.gz, and .sha256 beside it
#   build/release/install.sh, the installer of that version (ADR-094)
#
# Linux builds and is tested in containers, with Podman, from any system; macOS only on itself. It
# publishes nothing. See docs/tech-stack.md.
set -u

fail() {
    echo "release: $*" >&2
    exit 1
}

case $(uname -s) in
Darwin) host_system=macos ;;
*) host_system=linux ;;
esac
system=${1:-$host_system}
case $(uname -m) in
arm64 | aarch64) architecture=arm64 ;;
x86_64 | amd64) architecture=x86_64 ;;
*) fail "no built program for $(uname -m)" ;;
esac
case $system in
linux) command -v podman >/dev/null 2>&1 || fail "needs Podman" ;;
macos) [ "$host_system" = macos ] || fail "this machine does not run macOS" ;;
*) fail "the system is linux or macos" ;;
esac

# Clean systems on which the program for Linux is tested: the oldest glibc that it serves, others
# with OpenSSL 3, and one that has only OpenSSL 4.
images="almalinux:9 ubuntu:22.04 debian:12 fedora:45"
# One that no built program serves, which the installer has to refuse.
refused_image="alpine:3"

top=$(git rev-parse --show-toplevel) && cd "$top" || fail "not in a git repository"
commit=$(git rev-parse --verify "HEAD^{commit}") || fail "no commit at HEAD"
[ -z "$(git status --porcelain --untracked-files=no)" ] ||
    echo "release: the changes that are not committed are left out" >&2
version=$(git show "$commit:VERSION") || fail "no VERSION at HEAD"
name="istle-$version-$system-$architecture"
output="$top/build/release"
work="$output/work-$system"
rm -rf "${output:?}/work-${system:?}"
rm -f "${output:?}/${name:?}.tar.gz" "${output:?}/${name:?}.sha256"
mkdir -p "$work/source" && git archive "$commit" | tar -x -C "$work/source" || exit 1

if [ "$system" = linux ]; then
    podman build -q -t istle-release ci/release >/dev/null || fail "cannot build ci/release/Dockerfile"
    podman run --rm -v "$work:/work:z" -w /work/source istle-release \
        sh ci/release/build.sh "$system" "$name" /work || fail "the build failed"
else
    (cd "$work/source" && sh ci/release/build.sh "$system" "$name" "$work") || fail "the build failed"
fi
mv "$work/$name.tar.gz" "$output" || exit 1
if command -v sha256sum >/dev/null 2>&1; then
    (cd "$output" && sha256sum "$name.tar.gz" >"$name.sha256") || exit 1
else
    (cd "$output" && shasum -a 256 "$name.tar.gz" >"$name.sha256") || exit 1
fi

sed "s/^release_version=\$/release_version=$version/" "$work/source/ci/release/install.sh" \
    >"$output/install.sh" || exit 1
grep -q "^release_version=$version\$" "$output/install.sh" || fail "install.sh has no version"

# What the tests use: the program, and the release as the installer finds it.
cp "$output/$name.tar.gz" "$work" || exit 1
mkdir -p "$work/releases/download/v$version" &&
    cp "$output/$name.tar.gz" "$output/$name.sha256" "$output/install.sh" \
        "$work/releases/download/v$version" || exit 1

status=0
if [ "$system" = linux ]; then
    # start_test <log> <image> <script> [argument]: one test in a clean container.
    start_test() {
        log=$1
        image=$2
        script=$3
        shift 3
        podman run --rm -v "$work:/work:ro,z" "docker.io/library/$image" \
            sh "/work/source/ci/release/$script" "$name" /work /tmp/release "$@" \
            >"$work/$log.log" 2>&1 &
        eval "test_$log=$!"
    }
    # end_test <log> <what>
    end_test() {
        eval "wait \$test_$1" || status=1
        echo "$2:"
        sed 's/^/  /' "$work/$1.log"
    }
    # The installer has containers of its own, as it may have to install curl there.
    for image in $images; do
        start_test "${image%%:*}" "$image" test.sh
        start_test "${image%%:*}_installer" "$image" test-installer.sh
    done
    start_test refused "$refused_image" test-installer.sh refused
    for image in $images; do
        end_test "${image%%:*}" "$image"
        end_test "${image%%:*}_installer" "$image, installer"
    done
    end_test refused "$refused_image, installer"
else
    tests="$work/source/ci/release"
    clean_environment() { env -i HOME="$HOME" PATH=/usr/bin:/bin:/usr/sbin:/sbin "$@"; }
    # Without what Homebrew installs, which a clean Mac does not have.
    on_a_clean_mac() {
        clean_environment sandbox-exec -p '(version 1) (allow default)
            (deny file-read* (subpath "/opt/homebrew") (subpath "/usr/local"))' "$@"
    }
    echo "a clean Mac:"
    on_a_clean_mac sh "$tests/test.sh" "$name" "$work" "$work/test" || status=1
    on_a_clean_mac sh "$tests/test-installer.sh" "$name" "$work" "$work/test-installer" || status=1
    # And with the OpenSSL that it was built with, which it then has to find.
    echo "with OpenSSL:"
    clean_environment NEEDS_OPENSSL=yes sh "$tests/test.sh" "$name" "$work" "$work/test-openssl" ||
        status=1
fi
[ "$status" -eq 0 ] || fail "$name failed its tests"
rm -rf "${output:?}/work-${system:?}"
echo "build/release/$name.tar.gz"
echo "build/release/install.sh"
