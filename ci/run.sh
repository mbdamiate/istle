#!/bin/sh
# ci/run.sh <system> <architecture>: the CI of Istle (see docs/tech-stack.md), run by the targets
# ci-macos-arm64, ci-macos-x86_64, ci-linux-arm64 and ci-linux-x86_64 of the Makefile.
#
# It tests the commit at HEAD, copied out of the working tree, so that what passes is exactly what
# was committed. Linux runs in the container of ci/Dockerfile, with Docker or Podman. Each compiler
# leaves a log and a summary in build/ci/, named after the date, the commit, the system, the
# architecture and the compiler; ci/logs.sh reads them. A run on a machine of a developer then
# reports to the pull request with ci/report.sh, unless CI_REPORT=no.
set -u
system=$1
architecture=$2
target="ci-$system-$architecture"

fail() {
    echo "$target: $*" >&2
    exit 2
}

case $(uname -s) in
Darwin) host_system=macos ;;
Linux) host_system=linux ;;
*) host_system=$(uname -s) ;;
esac
case $(uname -m) in
arm64 | aarch64) host_architecture=arm64 ;;
x86_64 | amd64) host_architecture=x86_64 ;;
*) host_architecture=$(uname -m) ;;
esac

# Linux runs in a container on any system; macOS only on itself. Neither is ever emulated.
if [ "$architecture" != "$host_architecture" ]; then
    fail "this machine is $host_architecture; run ci-$system-$host_architecture instead"
fi
if [ "$system" = macos ] && [ "$host_system" != macos ]; then
    fail "this machine runs $host_system, not macOS"
fi

top=$(git rev-parse --show-toplevel) || fail "not in a git repository"
cd "$top" || exit 2
commit=$(git rev-parse --short=7 HEAD)
if [ -n "$(git status --porcelain --untracked-files=no)" ]; then
    echo "$target: the working tree has changes that are not committed; testing $commit without them" >&2
fi
stamp=$(date -u +%Y-%m-%dT%H%M)
mkdir -p build/ci

case $system in
macos) compilers="clang" ;;
*) compilers="gcc clang" ;;
esac

# Changes of text alone skip the steps that do not read them, unless CI_FULL=yes.
if [ "${CI_FULL:-no}" = yes ]; then
    mode=full
    changes=""
else
    changes=$(sh ci/changes.sh)
    mode=$(echo "$changes" | head -n 1)
    changes=$(echo "$changes" | sed 1d)
fi
if [ "$mode" != full ]; then
    echo "$target: only text changed ($mode); CI_FULL=yes runs every step"
fi

if [ "$system" = linux ] && [ "$mode" != text ]; then
    engine=$(command -v docker || command -v podman) || fail "needs Docker or Podman"
    "$engine" build -q -t istle-ci ci >/dev/null || fail "could not build the image of ci/Dockerfile"
fi

# Runs the steps of one compiler; gives their status.
run_compiler() {
    compiler=$1
    name=$2
    echo "$target: $compiler on $commit, logging to build/ci/$name.log"
    if [ "$mode" != full ]; then
        echo "$changes" >"build/ci/$name.changes"
    fi
    if [ "$mode" = text ]; then
        CI_MODE=text sh ci/steps.sh "$system" "$compiler" "build/ci/$name.log" \
            "build/ci/$name.summary" "$target"
    elif [ "$system" = linux ]; then
        # As the user of this machine, so that the logs belong to it. On arm64, the fake stacks with
        # which AddressSanitizer finds uses of a stack after return make some tests of gcc take
        # minutes instead of a second, so that check stays for x86_64.
        options=""
        if [ "$architecture" = arm64 ]; then
            options="detect_stack_use_after_return=0"
        fi
        git archive HEAD | "$engine" run --rm -i -u "$(id -u):$(id -g)" -e HOME=/tmp \
            -e ASAN_OPTIONS="$options" -e CI_MODE="$mode" \
            -v "$top/build/ci:/logs" istle-ci sh -c "mkdir /tmp/work && cd /tmp/work && tar -x &&
                sh ci/steps.sh linux $compiler /logs/$name.log /logs/$name.summary $target"
    else
        work="build/ci/work-$name"
        rm -rf "$work" && mkdir -p "$work" && git archive HEAD | tar -x -C "$work"
        (cd "$work" && CI_MODE=$mode sh ci/steps.sh macos "$compiler" "$top/build/ci/$name.log" \
            "$top/build/ci/$name.summary" "$target")
        result=$?
        rm -rf "$work"
        return $result
    fi
}

# The compilers run at the same time, each in a container of its own on Linux; the lines of progress
# of each show once all have ended, so that they do not mix.
status=0
names=""
for compiler in $compilers; do
    name="$stamp-$commit-$system-$architecture-$compiler"
    names="$names $name"
    (
        run_compiler "$compiler" "$name"
        echo $? >"build/ci/$name.status"
    ) >"build/ci/$name.progress" 2>&1 &
done
echo "$target: running $(echo $compilers | sed 's/ / and /g') on $commit"
wait
for name in $names; do
    cat "build/ci/$name.progress"
    [ "$(cat "build/ci/$name.status" 2>/dev/null)" = 0 ] || status=1
    rm -f "build/ci/$name.progress" "build/ci/$name.status"
done

echo
for name in $names; do
    sh ci/logs.sh "$name"
done

if [ "${CI_REPORT:-yes}" != no ] && [ -z "${CI:-}" ]; then
    sh ci/report.sh "$target" "$status" $names
fi
exit $status
