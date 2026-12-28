#!/bin/sh
# Runs the language tests: sh tests/lang.sh <istle executable> <output directory>
#
# Each tests/lang/*.ist runs and its output is compared with the .expected file next to it. The
# output is stdout, then stderr, then a line with the exit status when it is not zero. Each
# tests/lang/*.input goes to the standard input of the REPL instead. The files in
# tests/lang/command-line/ run with the arguments given below.

set -u
unset NO_COLOR COLORTERM

mkdir -p "$2" || exit 1
istle=$(cd "$(dirname "$1")" && pwd)/$(basename "$1")
output=$(cd "$2" && pwd)
cd "$(dirname "$0")/lang" || exit 1

count=0
failures=0

# check <name> <expected file> <arguments of istle...>
check() {
    name=$1
    expected=$2
    shift 2
    count=$((count + 1))
    "$istle" "$@" >"$output/$name.out" 2>"$output/$name.err"
    status=$?
    cat "$output/$name.out" "$output/$name.err" >"$output/$name.actual"
    if [ "$status" -ne 0 ]; then
        echo "exit status $status" >>"$output/$name.actual"
    fi
    if ! diff -u "$expected" "$output/$name.actual" >&2; then
        echo "tests/lang: $name failed" >&2
        failures=$((failures + 1))
    fi
}

for source in *.ist; do
    name=${source%.ist}
    check "$name" "$name.expected" "$source"
done

# istle check finds no problem in a program that runs without a fault (ADR-047).
echo "1 file, 0 problems" >"$output/no-problems.expected"
for source in *.ist; do
    name=${source%.ist}
    if ! grep -q '^exit status' "$name.expected"; then
        check "$name-check" "$output/no-problems.expected" check "$source"
    fi
done

for input in *.input; do
    name=${input%.input}
    check "$name" "$name.expected" <"$input"
done

# The command line itself.
check usage command-line/usage.expected --option
check missing-file command-line/missing-file.expected does-not-exist.ist
check missing-module command-line/missing-module.expected command-line/missing-module.ist
check arguments command-line/arguments.expected command-line/arguments.ist one "two words" -x "" é
check invalid-argument command-line/invalid-argument.expected command-line/arguments.ist one \
    "$(printf '\377')"
check directory command-line/directory.expected command-line

# The limits of a program, whose options come before its file. Those of time, here and below, leave a
# busy machine enough to do what comes before the limit.
check limit-memory command-line/limit-memory.expected --memory 8M command-line/limits.ist memory
check limit-steps command-line/limit-steps.expected --steps 100000 command-line/limits.ist steps
check limit-time command-line/limit-time.expected --time 1000 command-line/limits.ist time
check limit-time-steps command-line/limit-time-steps.expected --time 1000 \
    command-line/limits.ist steps
check limits-enough command-line/limits-enough.expected --time 60000 --memory 1G --steps 1000000 \
    command-line/limits.ist none --steps 1
check limit-invalid command-line/limit-invalid.expected --memory 8X command-line/limits.ist none
check limit-zero command-line/limit-zero.expected --steps 0 command-line/limits.ist none
check limit-unit command-line/limit-unit.expected --time 5K command-line/limits.ist none
check limit-large command-line/limit-large.expected --memory 8589934592G command-line/limits.ist none
check limit-without-value command-line/usage.expected --steps
check limit-without-file command-line/usage.expected --steps 5
check limit-of-command command-line/usage.expected --steps 5 test command-line/passing-test.ist

# Longer than the first piece that the executable reads.
i=0
while [ "$i" -lt 2000 ]; do
    echo "(define name-$i $i)"
    i=$((i + 1))
done >"$output/large-source.ist"
echo "(use standard-streams print) (print (+ name-0 name-1999))" >>"$output/large-source.ist"
check large-source command-line/large-source.expected "$output/large-source.ist"

# A server that reads its port from the command line, and one that cannot.
check http-server command-line/http-server.expected command-line/http-server.ist 0
check http-server-invalid-port command-line/http-server-invalid-port.expected \
    command-line/http-server.ist port

# A program that describes its command line (ADR-061), with a variable of the environment too.
check command-line-help command-line/backup-help.expected command-line/backup.ist --help
check command-line-values command-line/backup-values.expected command-line/backup.ist \
    photos --retries=5 -v
check command-line-error command-line/backup-error.expected command-line/backup.ist --retries many
ISTLE_TEST_RETRIES=7
export ISTLE_TEST_RETRIES
check command-line-variable command-line/backup-variable.expected command-line/backup.ist photos
unset ISTLE_TEST_RETRIES

check copy command-line/copy.expected command-line/copy.ist command-line/copy.ist "$output/copy.txt"

# istle test, which goes on after a failure and after a file that it cannot run.
check test-without-project command-line/test-without-project.expected test
check test-option command-line/usage.expected test --option
check test-passing command-line/passing-test.expected test command-line/passing-test.ist
check test-failing command-line/failing-test.expected test command-line/failing-test.ist
check test-files command-line/test-files.expected test does-not-exist.ist \
    command-line/none-test.ist command-line/faulty-test.ist command-line/repeated-test.ist \
    command-line/empty-test.ist command-line/name-test.ist command-line/text-test.ist \
    command-line/passing-test.ist
check test-as-program command-line/test-as-program.expected command-line/passing-test.ist
(cd "$output" && echo '(use standard-streams print) (print "a file named test" program-arguments)' >test)
check test-file-name command-line/test-file-name.expected "$output/test" test

# The options of istle test (ADR-063).
check test-name command-line/test-name.expected test --name passes command-line/failing-test.ist
check test-names command-line/test-names.expected test --name exits --name "in a fiber" \
    command-line/failing-test.ist command-line/passing-test.ist
check test-no-name command-line/test-no-name.expected test --name "no such name" \
    command-line/failing-test.ist command-line/passing-test.ist
check test-time command-line/test-time.expected test --time 2000 command-line/time-test.ist \
    command-line/slow-file-test.ist command-line/passing-test.ist
check test-usual-time command-line/test-usual-time.expected test --name "within the usual time" \
    command-line/time-test.ist
check test-cleaning command-line/test-cleaning.expected test command-line/cleaning-test.ist \
    command-line/cleaning-file-test.ist
check test-name-without-value command-line/usage.expected test --name
check test-without-path command-line/test-without-project.expected test --name one --time 5
check test-time-invalid command-line/test-time-invalid.expected test --time 0 \
    command-line/passing-test.ist

# Properties (ADR-071). With a seed, their inputs are always the same.
check property-passing command-line/property-passing-test.expected test \
    command-line/property-passing-test.ist
check property-failing command-line/property-failing-test.expected test --seed 1 --runs 1000 \
    command-line/property-failing-test.ist
check property-runs command-line/property-runs-test.expected test --runs 2 --name "says when" \
    command-line/property-runs-test.ist
check property-time command-line/property-time.expected test --seed 1 --time 4000 \
    command-line/property-time-test.ist
check property-invalid command-line/property-invalid-test.expected test \
    command-line/property-invalid-test.ist
check property-check command-line/property-check.expected check \
    command-line/property-passing-test.ist command-line/round-trip-test.ist
check property-lint command-line/property-lint.expected lint command-line/property-passing-test.ist \
    command-line/round-trip-test.ist
check round-trip command-line/round-trip-test.expected test command-line/round-trip-test.ist
check test-runs-invalid command-line/test-runs-invalid.expected test --runs 0 \
    command-line/passing-test.ist
check test-seed-invalid command-line/test-seed-invalid.expected test --seed x \
    command-line/passing-test.ist
check test-seed-without-value command-line/usage.expected test --seed
# A failure without a seed shows one that repeats it.
"$istle" test --name "only small" command-line/property-failing-test.ist >"$output/seed.expected"
seed=$(sed -n 's/^  repeat with: --seed //p' "$output/seed.expected")
echo "exit status 1" >>"$output/seed.expected"
check test-seed "$output/seed.expected" test --seed "$seed" --runs 1 --name "only small" \
    command-line/property-failing-test.ist

# The files of tests in a directory, which has others too.
rm -rf "$output/tests" && mkdir -p "$output/tests/first/inner" "$output/tests/.hidden" \
    "$output/tests/nothing" "$output/tests/directory-test.ist"
for name in b-test a-test first/inner/c-test directory-test.ist/d-test .hidden/hidden-test \
    .hidden-test test-helpers contest; do
    echo "(use standard-streams print) (test \"$name\" (print \"$name\"))" >"$output/tests/$name.ist"
done
echo '(use standard-streams print) (test "linked" (print "linked"))' >"$output/linked.ist"
ln -s ../linked.ist "$output/tests/linked-test.ist"
ln -s missing.ist "$output/tests/missing-test.ist"
ln -s .. "$output/tests/first/loop"
root=$PWD
cd "$output" || exit 1
check test-directory "$root/command-line/test-directory.expected" test tests
check test-directory-slash "$root/command-line/test-directory-slash.expected" test tests/first/ \
    tests/contest.ist
check test-directory-empty "$root/command-line/test-directory-empty.expected" test tests/nothing \
    tests/a-test.ist
# Nothing keeps root, which runs CI in a container, from reading a directory.
if [ "$(id -u)" -ne 0 ]; then
    chmod 000 tests/nothing
    check test-directory-unreadable "$root/command-line/test-directory-unreadable.expected" test \
        tests/nothing
    chmod 755 tests/nothing
fi
cd "$root" || exit 1

# istle check, which runs nothing, and goes on after a file that it cannot read.
check check-without-project command-line/check-without-project.expected check
check check-option command-line/usage.expected check --option
check check-problems command-line/check-problems.expected check command-line/check-problems.ist
check check-files command-line/check-files.expected check does-not-exist.ist \
    command-line/passing-test.ist command-line/arguments.ist modules/shapes.ist
(cd "$output" && echo '(use standard-streams print) (print "a file named check" program-arguments)' >check)
check check-file-name command-line/check-file-name.expected "$output/check" check

# istle lint, whose warnings leave out what istle check finds.
check lint-without-project command-line/lint-without-project.expected lint
check lint-option command-line/usage.expected lint --option
check lint-warnings command-line/lint-warnings.expected lint command-line/lint-warnings.ist
check lint-files command-line/lint-files.expected lint does-not-exist.ist \
    command-line/lint-warnings.ist fault-syntax.ist modules/shapes.ist
(cd "$output" && echo '(use standard-streams print) (print "a file named lint" program-arguments)' >lint)
check lint-file-name command-line/lint-file-name.expected "$output/lint" lint

# istle format, which rewrites only what is not in the layout, and goes on after a file that it
# cannot read or lay out.
check format-usage command-line/usage.expected format
check format-check-usage command-line/usage.expected format --check
check format-option command-line/usage.expected format --option
rm -rf "$output/format" && mkdir "$output/format"
printf '(define f\n(function (x)\n  x) )\n' >"$output/format/messy.ist"
printf '(print 1)\n' >"$output/format/tidy.ist"
printf '(print\n  (f 1\n' >"$output/format/open.ist"
cp "$output/format/messy.ist" "$output/format/messy.before"
cp "$output/format/open.ist" "$output/format/open.before"
root=$PWD
cd "$output/format" || exit 1
check format-check "$root/command-line/format-check.expected" format --check does-not-exist.ist \
    messy.ist open.ist tidy.ist
cmp messy.ist messy.before || failures=$((failures + 1))
check format-files "$root/command-line/format-files.expected" format does-not-exist.ist messy.ist \
    open.ist tidy.ist
cmp open.ist open.before || failures=$((failures + 1))
check format-again "$root/command-line/format-again.expected" format --check messy.ist tidy.ist
(echo '(use standard-streams print) (print "a file named format" program-arguments)' >format)
check format-file-name "$root/command-line/format-file-name.expected" ./format --check
cd "$root" || exit 1
check format-source command-line/format-source.expected command-line/format-source.ist

# Projects and packages (ADR-090), from the directory of the project and from others.
check project-run projects/run.expected projects/app/source/main.ist
cd projects/app/source || exit 1
check project-run-inside "$root/projects/run.expected" main.ist
check project-check "$root/projects/check.expected" check
check project-lint "$root/projects/lint.expected" lint
check project-test "$root/projects/test.expected" test
check project-test-name "$root/projects/test-name.expected" test --name nothing
cd "$root/projects/greetings" || exit 1
check project-own-directory "$root/projects/own-directory.expected" check.ist
cd "$root" || exit 1
check project-copies projects/copies.expected projects/copies/main.ist
check project-mistakes projects/mistakes.expected check projects/mistakes/project.ist
check project-mistakes-used projects/mistakes-used.expected projects/mistakes/main.ist
check project-refused projects/refused.expected check projects/refused/main.ist
check package-without-project projects/without-project.expected projects/without-project.ist

# A session of the language server, with the framing of the protocol (ADR-048).
check language-server command-line/language-server.expected \
    ../../tools/language-server/main.ist <command-line/language-server.input

# A program of several files that runs the same after its names change (ADR-067).
rm -rf "$output/renamed"
check rename command-line/rename.expected command-line/rename.ist "$istle" "$output/renamed"

# A store that a second program opens.
check event-store-programs command-line/event-store.expected command-line/event-store.ist "$istle"

echo "lang: $count tests, $failures failures"
[ "$failures" -eq 0 ]
