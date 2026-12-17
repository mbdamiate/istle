# ci/github.sh: the calls of CI to the host of the repository, GitHub, through its REST API with
# curl and jq (see docs/tech-stack.md). ci/runner.sh and ci/report.sh read it with ".". Another host
# needs only another version of this file.
#
# The token of the machine is in CI_TOKEN_FILE, ~/.config/istle-runner/token by default, a file
# that only its user can read. A fine-grained token of the repository alone needs two permissions:
# commit statuses and pull requests, read and write.

github_token_file=${CI_TOKEN_FILE:-${XDG_CONFIG_HOME:-$HOME/.config}/istle-runner/token}

# Whether this machine can call GitHub; says why not on standard error.
github_ready() {
    for tool in curl jq git; do
        if ! command -v "$tool" >/dev/null 2>&1; then
            echo "needs $tool" >&2
            return 1
        fi
    done
    if [ ! -r "$github_token_file" ] || [ ! -s "$github_token_file" ]; then
        echo "no token in $github_token_file" >&2
        return 1
    fi
}

# The repository as owner/name, from the remote origin of the clone in the current directory.
github_repository() {
    git remote get-url origin | sed -E 's#^(git@github\.com:|ssh://git@github\.com/|https://github\.com/)##; s#\.git$##'
}

# github_api <method> <path under the repository> [<body in JSON>]: prints the answer, and fails on
# an answer of error. The token goes to curl through its standard input, never on the command line,
# where any user of the machine could read it.
github_api() {
    method=$1
    path=$2
    url="https://api.github.com/repos/$(github_repository)/$path"
    if [ $# -ge 3 ]; then
        tr -d '\r\n' <"$github_token_file" | sed 's/^/header = "Authorization: Bearer /; s/$/"/' |
            curl --config - -fsS -X "$method" -H "Accept: application/vnd.github+json" \
                -H "X-GitHub-Api-Version: 2022-11-28" --data "$3" "$url"
    else
        tr -d '\r\n' <"$github_token_file" | sed 's/^/header = "Authorization: Bearer /; s/$/"/' |
            curl --config - -fsS -X "$method" -H "Accept: application/vnd.github+json" \
                -H "X-GitHub-Api-Version: 2022-11-28" "$url"
    fi
}

# The open pull requests whose branch is in the repository itself, "<commit> #<number>" on each
# line; a branch of a fork never runs, since its code would run on the machine.
github_pull_requests() {
    repository=$(github_repository)
    github_api GET "pulls?state=open&per_page=100" |
        jq -r --arg repository "$repository" \
            '.[] | select(.head.repo.full_name? == $repository) | "\(.head.sha) #\(.number)"'
}

# The number of the open pull request whose head is commit $1, or nothing.
github_pull_request_of() {
    github_pull_requests | awk -v commit="$1" '$1 == commit { sub("#", "", $2); print $2; exit }'
}

# The state of the latest status named $2 on commit $1, or nothing. A "pending" older than $3
# seconds belongs to a run that stopped without reporting, and counts as none.
github_state() {
    github_api GET "commits/$1/statuses?per_page=100" |
        jq -r --arg context "$2" --argjson timeout "$3" \
            '[.[] | select(.context == $context)] | first // empty |
             if .state == "pending" and (now - (.updated_at | fromdateiso8601)) > $timeout
             then empty else .state end'
}

# github_set_status <commit> <state> <context> <description>
github_set_status() {
    github_api POST "statuses/$1" "$(jq -n --arg state "$2" --arg context "$3" \
        --arg description "$4" '{state: $state, context: $context, description: $description}')" \
        >/dev/null
}

# github_comment <number of the pull request> <file with the body in Markdown>
github_comment() {
    github_api POST "issues/$1/comments" "$(jq -Rs '{body: .}' <"$2")" >/dev/null
}
