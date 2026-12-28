#!/bin/sh
# ci/release/test.sh <name> <directory> <output directory>: tests the built program in
# <directory>/<name>.tar.gz on this machine, which should have nothing of Istle nor of its
# development. The sources of the same commit are in <directory>/source. ci/release.sh runs it.
#
# It runs every program of README.md whose block starts with a comment with the name of its file, in
# the way that the document says, and the service of docs/services.md. The output directory has to be
# new. With NEEDS_OPENSSL=yes, the program has to find an OpenSSL here.
set -u
name=$1
source=$2/source
archive=$2/$1.tar.gz
mkdir "$3" && cd "$3" || exit 1

failures=0
fail() {
    echo "failed: $1"
    failures=$((failures + 1))
}
# expect <what> <text> <command...>: the command succeeds, with this text somewhere in what it writes.
expect() {
    what=$1
    text=$2
    shift 2
    "$@" >out 2>&1 </dev/null || {
        fail "$what: exit status $?"
        cat out
        return
    }
    grep -qF -- "$text" out || {
        fail "$what: without \"$text\""
        cat out
    }
}

tar -xzf "$archive" || exit 1
istle=$PWD/$name/bin/istle
version=${name#istle-}
version=${version%-*-*}
expect "istle --version" "istle $version" "$istle" --version

# The programs of the document, each in a file with its name.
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
done <"$source/README.md"
cp "$source/README.md" . || exit 1
expect "hello.ist" "hello, world" "$istle" hello.ist
expect "timers.ist" "two seconds" "$istle" timers.ist
expect "show.ist" "# Istle" "$istle" show.ist README.md
expect "show.ist with limits" "# Istle" "$istle" --memory 64M --time 5000 show.ist README.md
expect "main.ist" "hello, world!" "$istle" main.ist
expect "istle test" "1 test, 0 failures" "$istle" test double-test.ist
expect "istle test --name" "1 test, 0 failures" "$istle" test --name doubles .
expect "istle check" "2 files, 0 problems" "$istle" check main.ist greetings.ist
expect "istle lint" "2 files, 0 warnings" "$istle" lint main.ist greetings.ist
expect "istle profile" "" "$istle" profile --output profile.pb.gz main.ist
[ -s profile.pb.gz ] || fail "istle profile wrote no file"

cat >client.ist <<'END'
(use networking)
(use clock)
(use standard-streams print)
(define connect
  (function (left)
    (let (connection (networking/connect "127.0.0.1" 8080))
      (if (and (error? connection) (> left 0))
        (do (clock/sleep 100) (connect (- left 1)))
        connection))))
(print (string (try (read (try (connect 50))))))
END
"$istle" server.ist >server.out 2>&1 &
server=$!
expect "server.ist" "hello from istle" "$istle" client.ist
kill "$server" 2>/dev/null || cat server.out
wait "$server" 2>/dev/null

# The libraries that are inside the program, or come from the system on macOS.
cat >libraries.ist <<'END'
(use compression)
(use sqlite)
(use standard-streams print)
(define database (try (sqlite/open-database "test.sqlite")))
(print (try (sqlite/query-database database "select 'stored' as word")))
(define both-ways
  (function (text format)
    (string (try (compression/decompress (compression/compress (buffer text) format) format)))))
(print (both-ways "in zstd" :zstd))
(print (both-ways "in gzip" :gzip))
END
for text in stored "in zstd" "in gzip"; do
    expect "libraries.ist" "$text" "$istle" libraries.ist
done
expect "the tools for editors" "0 problems" "$istle" check "$name"/share/istle/tools/*/*.ist

# istle doctor has to say what a program finds.
"$istle" doctor >doctor.out
status=$?
cat doctor.out
echo '(use cryptography) (cryptography/digest :sha-256 "a")' >digest.ist
if "$istle" digest.ist >/dev/null 2>&1; then
    grep -q '^OpenSSL .*: found$' doctor.out || fail "istle doctor does not find OpenSSL"
    # TLS between a client and a server, and digests, encryption and passwords.
    for test in tls websockets-tls cryptography; do
        (cd "$source/tests/lang" && "$istle" "$test.ist") >"$test.actual" 2>&1
        # Some clean systems have no diff.
        [ "$(cat "$source/tests/lang/$test.expected")" = "$(cat "$test.actual")" ] || {
            cat "$test.actual"
            fail "$test.ist"
        }
    done
else
    [ "${NEEDS_OPENSSL:-no}" = no ] || fail "the program finds no OpenSSL"
    grep -q '^OpenSSL .*: missing' doctor.out || fail "istle doctor finds an OpenSSL that is not there"
fi
expected=0
grep -q '^  to have it: ' doctor.out && expected=1
[ "$status" -eq "$expected" ] || fail "the exit status of istle doctor"

sh "$source/tests/services.sh" "$istle" services || fail "the service of docs/services.md"

[ "$failures" -eq 0 ] || exit 1
echo "all passed"
