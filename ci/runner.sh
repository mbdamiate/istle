#!/bin/sh
# ci/runner.sh [run | once | list | install | uninstall]: the local runner of CI (see
# docs/tech-stack.md). It watches the repository on GitHub through gh and runs the targets of CI of
# this machine on each commit that has no status for them yet: the head of each open pull request
# whose branch is in the repository itself, never in a fork, and the head of main.
#
#   ci/runner.sh            a pass every CI_RUNNER_INTERVAL seconds, until stopped
#   ci/runner.sh once       a single pass
#   ci/runner.sh list       the commits and targets a pass would run, without running them
#   ci/runner.sh install    starts the runner as a service of this user: launchd or systemd
#   ci/runner.sh uninstall  stops the service and removes it
#
# It tests in a clone of its own, in CI_RUNNER_HOME, never in the working tree of a developer. Each
# run sets a status "pending" on the commit, then make <target> runs ci/run.sh of that commit, which
# reports the result with ci/report.sh. One run at a time on each machine.
set -u

action=${1:-run}
interval=${CI_RUNNER_INTERVAL:-60}
home=${CI_RUNNER_HOME:-${XDG_DATA_HOME:-$HOME/.local/share}/istle-runner}
clone=$home/istle
work=$home/work
lock=$home/lock
# A status "pending" older than this, in seconds, belongs to a run that stopped without reporting.
timeout=${CI_RUNNER_TIMEOUT:-10800}

say() {
    echo "$(date -u +%Y-%m-%dT%H:%M:%SZ) ci-runner: $*"
}

fail() {
    say "$*" >&2
    exit 2
}

case $(uname -s) in
Darwin) host_system=macos ;;
Linux) host_system=linux ;;
*) fail "runs on macOS and Linux, not $(uname -s)" ;;
esac
case $(uname -m) in
arm64 | aarch64) host_architecture=arm64 ;;
x86_64 | amd64) host_architecture=x86_64 ;;
*) fail "no target of CI for the architecture $(uname -m)" ;;
esac
if [ "$host_system" = macos ]; then
    targets=${CI_RUNNER_TARGETS:-"ci-linux-$host_architecture ci-macos-$host_architecture"}
    machine="a Mac"
else
    targets=${CI_RUNNER_TARGETS:-"ci-linux-$host_architecture"}
    machine="a Linux machine"
    if grep -qi microsoft /proc/version 2>/dev/null; then
        machine="WSL on Windows"
    fi
fi

command -v gh >/dev/null 2>&1 || fail "needs gh, the command line of GitHub"
command -v git >/dev/null 2>&1 || fail "needs git"

# The clone of the runner, made once from the repository this script lives in.
prepare_clone() {
    if [ ! -d "$clone/.git" ]; then
        source_tree=$(cd "$(dirname "$0")" && git rev-parse --show-toplevel 2>/dev/null) ||
            fail "no clone in $clone, and $0 is not in a clone to make it from"
        url=$(git -C "$source_tree" remote get-url origin) || fail "the clone in $source_tree has no origin"
        mkdir -p "$home"
        say "cloning $url into $clone"
        git clone -q "$url" "$clone" || fail "could not clone $url"
    fi
}

fetch() {
    git -C "$clone" fetch -q --prune origin '+refs/heads/*:refs/remotes/origin/*'
}

# The commits to test, "<commit> <what>" on each line: main first, then the open pull requests.
candidates() {
    echo "$(git -C "$clone" rev-parse origin/main) main"
    (cd "$clone" && gh pr list --state open --limit 100 \
        --json number,headRefOid,isCrossRepository \
        --jq '.[] | select(.isCrossRepository | not) | "\(.headRefOid) #\(.number)"')
}

# The state of the latest status of $2 on commit $1, or nothing; a "pending" older than the timeout
# counts as none.
state_of() {
    (cd "$clone" && gh api "repos/{owner}/{repo}/commits/$1/statuses" --paginate \
        --jq "[.[] | select(.context == \"$2\")] | first // empty |
              if .state == \"pending\" and (now - (.updated_at | fromdateiso8601)) > $timeout
              then empty else .state end" 2>/dev/null) | head -n 1
}

set_status() {
    (cd "$clone" && gh api --silent "repos/{owner}/{repo}/statuses/$1" -f state="$2" \
        -f context="$3" -f description="make $3 on $machine: $4")
}

# Whether $1 can run now: the Linux targets need the engine of containers up.
can_run() {
    case $1 in
    ci-linux-*)
        if command -v docker >/dev/null 2>&1; then
            docker info >/dev/null 2>&1
        elif command -v podman >/dev/null 2>&1; then
            podman info >/dev/null 2>&1
        else
            return 1
        fi
        ;;
    esac
}

# Runs target $2 on commit $1, in a worktree of the clone kept between runs, so that its logs stay
# in $work/build/ci for ci/logs.sh.
run_one() {
    commit=$1
    target=$2
    what=$3
    say "make $target on $(echo "$commit" | cut -c 1-7) ($what)"
    set_status "$commit" pending "$target" running || say "the status pending could not be set"
    if [ ! -d "$work" ]; then
        git -C "$clone" worktree prune
        git -C "$clone" worktree add -q --detach "$work" "$commit" || return 1
    fi
    git -C "$work" checkout -q --force --detach "$commit" &&
        git -C "$work" clean -q -f -d -x -e /build/ci/ || return 1
    make -C "$work" "$target" </dev/null
    result=$?
    # ci/run.sh reports by itself; a run that stopped before it reported leaves "pending".
    if [ "$(state_of "$commit" "$target")" = pending ]; then
        set_status "$commit" error "$target" "stopped before reporting, see the log of the runner" ||
            say "the status error could not be set"
    fi
    say "make $target on $(echo "$commit" | cut -c 1-7): exit $result"
}

pass() {
    fetch || {
        say "could not fetch; trying again later"
        return 0
    }
    candidates | while read -r commit what; do
        [ -n "$commit" ] || continue
        for target in $targets; do
            if [ -n "$(state_of "$commit" "$target" </dev/null)" ]; then
                continue
            fi
            if [ "$1" = list ]; then
                echo "$commit $what $target"
            elif can_run "$target" </dev/null; then
                run_one "$commit" "$target" "$what" </dev/null
            else
                say "skipping $target, since Docker or Podman is not running"
            fi
        done
    done
}

# One runner at a time on each machine; a lock of a process that ended is taken over.
take_lock() {
    mkdir -p "$home"
    if ! mkdir "$lock" 2>/dev/null; then
        owner=$(cat "$lock/pid" 2>/dev/null || echo "")
        if [ -n "$owner" ] && [ "$owner" != $$ ] && kill -0 "$owner" 2>/dev/null; then
            fail "another runner is running, as process $owner"
        fi
        mkdir -p "$lock"
    fi
    echo $$ >"$lock/pid"
    trap 'rm -rf "$lock"' EXIT
    trap 'exit 1' INT TERM
}

# The service runs the runner of the clone, which follows main: after a fetch that moves main, the
# clone moves with it and the new runner takes over.
follow_main() {
    [ "$(cd "$(dirname "$0")" && pwd -P)" = "$(cd "$clone/ci" && pwd -P)" ] || return 0
    [ "$(git -C "$clone" rev-parse HEAD)" != "$(git -C "$clone" rev-parse origin/main)" ] || return 0
    git -C "$clone" merge -q --ff-only origin/main || {
        say "the clone could not follow main"
        return 0
    }
    say "main moved; restarting with its runner"
    trap - EXIT
    exec sh "$clone/ci/runner.sh" run
}

label=local.istle.runner
service=istle-runner

install() {
    prepare_clone
    fetch
    git -C "$clone" merge -q --ff-only origin/main ||
        fail "the clone in $clone could not follow main"
    [ -f "$clone/ci/runner.sh" ] || fail "main has no ci/runner.sh yet; merge it first"
    templates=$clone/ci/runner
    if [ "$host_system" = macos ]; then
        file=$HOME/Library/LaunchAgents/$label.plist
        mkdir -p "$(dirname "$file")"
        sed -e "s|@RUNNER@|$clone/ci/runner.sh|g" -e "s|@HOME@|$home|g" -e "s|@PATH@|$PATH|g" \
            "$templates/$label.plist" >"$file"
        launchctl bootout "gui/$(id -u)/$label" 2>/dev/null
        launchctl bootstrap "gui/$(id -u)" "$file" || fail "launchctl could not start $file"
        say "installed $file; its log is $home/runner.log"
    else
        command -v systemctl >/dev/null 2>&1 || fail "needs systemd; on WSL, set systemd=true in /etc/wsl.conf"
        file=${XDG_CONFIG_HOME:-$HOME/.config}/systemd/user/$service.service
        mkdir -p "$(dirname "$file")"
        sed -e "s|@RUNNER@|$clone/ci/runner.sh|g" -e "s|@HOME@|$home|g" -e "s|@PATH@|$PATH|g" \
            "$templates/$service.service" >"$file"
        systemctl --user daemon-reload &&
            systemctl --user enable --now "$service" || fail "systemctl could not start $service"
        say "installed $file; journalctl --user -u $service shows its log"
        if [ "$(loginctl show-user "$(id -un)" -p Linger --value 2>/dev/null)" != yes ]; then
            say "to keep it running without a session: loginctl enable-linger $(id -un)"
        fi
    fi
}

uninstall() {
    if [ "$host_system" = macos ]; then
        file=$HOME/Library/LaunchAgents/$label.plist
        launchctl bootout "gui/$(id -u)/$label" 2>/dev/null
    else
        file=${XDG_CONFIG_HOME:-$HOME/.config}/systemd/user/$service.service
        systemctl --user disable --now "$service" 2>/dev/null
        systemctl --user daemon-reload 2>/dev/null
    fi
    rm -f "$file"
    say "removed $file; the clone in $home stays"
}

case $action in
run)
    prepare_clone
    take_lock
    say "watching for $targets, every $interval seconds"
    while :; do
        pass run
        follow_main
        sleep "$interval"
    done
    ;;
once)
    prepare_clone
    take_lock
    pass run
    ;;
list)
    prepare_clone
    pass list
    ;;
install) install ;;
uninstall) uninstall ;;
*)
    echo "usage: ci/runner.sh [run | once | list | install | uninstall]" >&2
    exit 2
    ;;
esac
