#!/bin/sh
# ci/report.sh <target> <commit> <status> <run> ...: reports a run of CI on a machine of a
# developer to the host of the repository, GitHub, through ci/github.sh (see docs/tech-stack.md).
# <commit> is the full hash of the commit that the run tested, which HEAD may have left since. It
# sets a status named after the target on that commit, and comments the summary of each run on the
# open pull request of that commit.
set -u
target=$1
commit=$2
status=$3
shift 3

. ci/github.sh
if ! reason=$(github_ready 2>&1); then
    echo "$target: not reported: $reason" >&2
    exit 0
fi
if [ -z "$(git branch -r --contains "$commit" 2>/dev/null)" ]; then
    echo "$target: not reported, since $commit is not pushed" >&2
    exit 0
fi

case $(uname -s) in
Darwin) machine="a Mac" ;;
Linux)
    machine="a Linux machine"
    if grep -qi microsoft /proc/version 2>/dev/null; then machine="WSL on Windows"; fi
    ;;
*) machine="a $(uname -s) machine" ;;
esac
if [ "$status" -eq 0 ]; then state=success; else state=failure; fi

github_set_status "$commit" "$state" "$target" "make $target on $machine: $state" ||
    echo "$target: the status could not be set" >&2

pull_request=$(github_pull_request_of "$commit")
if [ -z "$pull_request" ]; then
    echo "$target: status set on $commit; no open pull request to comment on"
    exit 0
fi
body=$(mktemp)
{
    echo "\`make $target\` on $machine, commit $commit: **$state**"
    echo
    sh ci/logs.sh --markdown "$@"
} >"$body"
if github_comment "$pull_request" "$body"; then
    echo "$target: reported on pull request #$pull_request"
else
    echo "$target: the comment could not be added to pull request #$pull_request" >&2
fi
rm -f "$body"
