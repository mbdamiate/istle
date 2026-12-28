#!/bin/sh
# Makes the service of docs/services.md as the document says, and runs it:
# sh tests/services.sh <istle executable> <output directory>
#
# Each block of code that starts with a comment with the name of a file becomes that file.
# ci/release/test.sh runs this too, on clean systems, so it needs only a shell and istle.
set -u

istle=$(cd "$(dirname "$1")" && pwd)/$(basename "$1")
root=$(cd "$(dirname "$0")/.." && pwd)
rm -rf "${2:?}"
mkdir -p "$2/notes" && cd "$2/notes" || exit 1

failures=0
fail() {
    echo "tests/services: $1" >&2
    failures=$((failures + 1))
}

file=
first=no
while IFS= read -r line; do
    case $line in
    '```lisp'*) first=yes ;;
    '```'*) file= first=no ;;
    *)
        if [ "$first" = yes ]; then
            first=no
            case $line in
            '; '*.ist) file=${line#; } ;;
            esac
        fi
        [ -z "$file" ] || printf '%s\n' "$line" >>"$file"
        ;;
    esac
done <"$root/docs/services.md"

# expect <text> <command...>: the command succeeds and writes this.
expect() {
    text=$1
    shift
    actual=$("$@" 2>&1 </dev/null) || fail "$*: exit status $?"
    [ "$actual" = "$text" ] || fail "$*: expected
$text
and it wrote
$actual"
}
expect "2 tests, 0 failures" "$istle" test
expect "4 files, 0 problems" "$istle" check
expect "3 files, 0 warnings" "$istle" lint
expect "4 files, 0 to format" "$istle" format --check project.ist notes.ist main.ist notes-test.ist

# A port that was free a moment ago, as the service takes the one that it is told.
cat >../port.ist <<'END'
(use networking)
(use standard-streams print)
(print (networking/listening-port (try (networking/listen "127.0.0.1" 0))))
END
cat >../client.ist <<'END'
(use clock)
(use http)
(use standard-streams print)
(define base (string "http://127.0.0.1:" (first program-arguments)))
(define ask
  (function (method path body)
    (http/request (table :url (string base path) :method method :body body :limit 60000))))
(define wait-for-service
  (function (left)
    (let (response (ask "GET" "/health" ""))
      (if (and (error? response) (> left 0))
        (do (clock/sleep 100) (wait-for-service (- left 1)))
        response))))
(define show
  (function (response) (print (get response :status) (string (get response :body)))))
(show (try (wait-for-service 300)))
(show (try (ask "POST" "/notes" "{\"text\": \"hello\"}")))
(show (try (ask "GET" "/notes" "")))
(show (try (ask "GET" "/other" "")))
END
# run <what a client reads>: starts the service, asks it, and ends it as a system does.
run() {
    NOTES_PORT=$("$istle" ../port.ist)
    export NOTES_PORT
    "$istle" --memory 256M main.ist >../service.log 2>&1 &
    service=$!
    expect "$1" "$istle" ../client.ist "$NOTES_PORT"
    kill "$service" || fail "the service ended by itself"
    wait "$service" 2>/dev/null
    [ "$(cat ../service.log)" = "listening on 127.0.0.1 $NOTES_PORT" ] ||
        fail "the service wrote: $(cat ../service.log)"
}
run '200 {"status":"ok"}
201 {"text":"hello"}
200 [{"text":"hello"}]
404 {"error":"not found"}'
# What it saved is there after it ends.
run '200 {"status":"ok"}
201 {"text":"hello"}
200 [{"text":"hello"},{"text":"hello"}]
404 {"error":"not found"}'

[ "$failures" -eq 0 ] && echo "services: all passed"
[ "$failures" -eq 0 ]
