#!/bin/sh
# ci/report.sh <target> <status> <run> ...: reports a run of CI on a machine of a developer to the
# host of the repository, GitHub, through its command line, gh (see docs/tech-stack.md). It sets a
# status named after the target on the commit, and comments the summary of each run on the open pull
# request of that commit. Another host needs only another version of this script.
set -u
target=$1
status=$2
shift 2

if ! command -v gh >/dev/null 2>&1; then
    echo "$target: not reported, since gh is not installed" >&2
    exit 0
fi
commit=$(git rev-parse HEAD)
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

gh api --silent "repos/{owner}/{repo}/statuses/$commit" -f state="$state" -f context="$target" \
    -f description="make $target on $machine: $state" ||
    echo "$target: the status could not be set" >&2

pull_request=$(gh pr list --state open --search "$commit" --json number --jq '.[0].number' 2>/dev/null)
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
gh pr comment "$pull_request" --body-file "$body" >/dev/null &&
    echo "$target: reported on pull request #$pull_request"
rm -f "$body"
