#!/bin/sh
# ci/release.sh [linux|macos]: makes the built program of Istle for this architecture (ADR-093), from
# the commit at HEAD, and tests it as on a clean machine:
#
#   build/release/istle-<version>-<system>-<architecture>.tar.gz, and .sha256 beside it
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

cp "$output/$name.tar.gz" "$work" || exit 1
status=0
if [ "$system" = linux ]; then
    for image in $images; do
        podman run --rm -v "$work:/work:ro,z" "docker.io/library/$image" \
            sh /work/source/ci/release/test.sh "$name" /work /tmp/release >"$work/${image%%:*}.log" 2>&1 &
        eval "test_${image%%:*}=$!"
    done
    for image in $images; do
        eval "wait \$test_${image%%:*}" || status=1
        echo "$image:"
        sed 's/^/  /' "$work/${image%%:*}.log"
    done
else
    # Without what Homebrew installs, which a clean Mac does not have.
    sandbox-exec -p '(version 1) (allow default)
        (deny file-read* (subpath "/opt/homebrew") (subpath "/usr/local"))' \
        env -i HOME="$HOME" PATH=/usr/bin:/bin:/usr/sbin:/sbin \
        sh "$work/source/ci/release/test.sh" "$name" "$work" "$work/test" || status=1
fi
[ "$status" -eq 0 ] || fail "$name failed its tests"
rm -rf "${output:?}/work-${system:?}"
echo "build/release/$name.tar.gz"
