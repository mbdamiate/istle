#!/bin/sh
# Tests istle packages (ADR-092): sh tests/packages.sh <istle executable> <output directory>
#
# The packages come from repositories that this script makes in the output directory, so it needs git
# and no network. Each command shows its output, which has to be what follows it here, but for the
# path of the output directory, which shows as ROOT.

set -u

istle=$(cd "$(dirname "$1")" && pwd)/$(basename "$1")
version=$(cat VERSION) # of Istle
rm -rf "${2:?}"
mkdir -p "$2" && cd "$2" || exit 1
root=$(pwd -P)
cd "$root" || exit 1

# What the user has configured does not change the repositories.
unset GIT_DIR GIT_WORK_TREE GIT_INDEX_FILE
GIT_CONFIG_GLOBAL=$root/git-config
GIT_CONFIG_NOSYSTEM=1
GIT_AUTHOR_NAME=test GIT_AUTHOR_EMAIL=test@example.com
GIT_COMMITTER_NAME=test GIT_COMMITTER_EMAIL=test@example.com
export GIT_CONFIG_GLOBAL GIT_CONFIG_NOSYSTEM GIT_AUTHOR_NAME GIT_AUTHOR_EMAIL GIT_COMMITTER_NAME \
    GIT_COMMITTER_EMAIL

# What git gets from example.com is here.
printf '[url "file://%s/"]\n\tinsteadOf = https://example.com/\n' "$root" >git-config

count=0
failures=0

fail() {
    echo "tests/packages: $1" >&2
    failures=$((failures + 1))
}

# check <name> <arguments of istle...>, with the expected output in the standard input.
check() {
    name=$1
    shift
    count=$((count + 1))
    cat >"$root/$name.expected"
    "$istle" "$@" >"$root/$name.out" 2>&1 </dev/null
    status=$?
    [ "$status" -eq 0 ] || echo "exit status $status" >>"$root/$name.out"
    sed "s|$root|ROOT|g" "$root/$name.out" >"$root/$name.actual"
    diff -u "$root/$name.expected" "$root/$name.actual" >&2 || fail "$name failed"
}

# same <name> <file or directory> <another>
same() {
    count=$((count + 1))
    diff -r "$2" "$3" >&2 || fail "$1 failed"
}

# file <path>, with the contents in the standard input.
file() {
    mkdir -p "$(dirname "$1")"
    cat >"$1"
}

# release <repository> <version>: commits what is in the repository, with the tag of the version.
release() {
    [ -d "$1/.git" ] || git init --quiet "$1"
    git -C "$1" add --all && git -C "$1" commit --quiet --allow-empty -m "$2" &&
        git -C "$1" tag --annotate -m "$2" "v$2"
}

# package <name> <version> [<used name> <version of it>]: releases a package that says which version it
# is, and which one of the package that it uses, if any.
package() {
    if [ $# -eq 2 ]; then
        echo "(table :name \"$1\")" | file "$1/project.ist"
        echo "(export text) (define text \"$1 $2\")" | file "$1/$1.ist"
    else
        echo "(table :name \"$1\" :packages (table \"$3\" (table :repository \"file://$root/$3\"" \
            ":version \"$4\")))" | file "$1/project.ist"
        printf '(use (package %s) text)\n(define used text)\n(export label)\n' "$3" |
            file "$1/$1.ist"
        echo "(define label (string \"$1 $2 with \" used))" >>"$1/$1.ist"
    fi
    release "$1" "$2"
}

package words 1.0.0
package words 1.1.0
package words 1.2.0
package words 2.0.0
package greetings 1.0.0 words 1.0.0
package greetings 1.1.0 words 1.1.0
package letters 0.1.0 words 1.2.0
package letters 0.2.0 words 2.0.0
git -C words tag v3.0.0-draft
git -C words tag other

# --- A project from nothing ---

file blog/project.ist <<'END'
; The project of a blog.
(table :name "blog") ; no packages yet
END
file blog/main.ist <<'END'
(use standard-streams print)
(use (package greetings) label)
(print label)
END
mkdir -p blog/inside
cd blog || exit 1

check fetch-nothing packages fetch <<'END'
0 packages, 0 fetched
END
[ ! -e .packages ] || fail "a project without packages has a .packages"

check add packages add "file://$root/greetings" 1.0.0 <<'END'
greetings 1.0.0
words 1.0.0
2 packages, 2 fetched
END
check run main.ist <<'END'
greetings 1.0.0 with words 1.0.0
END
sed "s|$root|ROOT|g" project.ist >"$root/project.actual"
file "$root/project.expected" <<'END'
; The project of a blog.
(table :name "blog"
       :packages (table "greetings" (table :repository "file://ROOT/greetings" :version "1.0.0"))) ; no packages yet
END
same add-keeps-comments "$root/project.expected" "$root/project.actual"
check check-project check <<'END'
3 files, 0 problems
END
check check-format format --check project.ist project-lock.ist <<'END'
2 files, 0 to format
END
check lint-project lint <<'END'
1 file, 0 warnings
END

# Everything is there, so the repositories are not needed, from any directory of the project.
mv "$root/greetings" "$root/greetings-away"
mv "$root/words" "$root/words-away"
cd inside || exit 1
check fetch-again packages fetch --locked <<'END'
2 packages, 0 fetched
END
cd ..
check fetch-without-repository packages update <<'END'
istle packages update: greetings: fatal: 'ROOT/greetings' does not appear to be a git repository
fatal: Could not read from remote repository.

Please make sure you have the correct access rights
and the repository exists.
exit status 1
END
mv "$root/greetings-away" "$root/greetings"
mv "$root/words-away" "$root/words"

# --- The same content from the same lock file ---

mkdir "$root/other"
cp main.ist project.ist project-lock.ist "$root/other"
cd "$root/other" || exit 1
check run-before-fetch main.ist <<'END'
main.ist:2:1: the packages in .packages are not those of project-lock.ist: run istle packages fetch
exit status 1
END
check check-before-fetch check project.ist <<'END'
project.ist:3:37: the packages in .packages are not those of project-lock.ist: run istle packages fetch
1 file, 1 problem
exit status 1
END
check fetch-locked packages fetch --locked <<'END'
greetings 1.0.0
words 1.0.0
2 packages, 2 fetched
END
same same-packages .packages "$root/blog/.packages"
same same-lock project-lock.ist "$root/blog/project-lock.ist"
# The digest is the same on every machine, as it depends only on the paths and the contents.
grep -q "sha-256:65900408c672bc186ee04ecd9e5d884640a98a4ed25edef0946c115cdcc841da\"" project-lock.ist || fail "words 1.0.0 has another digest"

# --- Versions ---

cd "$root/blog" || exit 1
check update packages update <<'END'
greetings 1.1.0
words 1.1.0
2 packages, 2 fetched
END
check run-updated main.ist <<'END'
greetings 1.1.0 with words 1.1.0
END
# The highest version that is asked for, not the highest one that exists.
check add-higher packages add "file://$root/letters" 0.1.0 <<'END'
letters 0.1.0
words 1.2.0
3 packages, 2 fetched
END
check run-higher main.ist <<'END'
greetings 1.1.0 with words 1.2.0
END
mkdir "$root/kept"
cp project.ist project-lock.ist "$root/kept"
check add-conflict packages add "file://$root/letters" <<'END'
istle packages add: words: letters 0.2.0 asks for version 2.0.0, and greetings 1.1.0 for 1.1.0, which are not compatible
exit status 1
END
same conflict-changes-nothing project.ist "$root/kept/project.ist"
same conflict-keeps-lock project-lock.ist "$root/kept/project-lock.ist"
[ ! -e .packages/.new ] || fail "a failure left .packages/.new"
check update-incompatible packages update letters <<'END'
letters 0.2.0 is there, and is not compatible with 0.1.0
3 packages, 0 fetched
END
check remove packages remove letters <<'END'
words 1.1.0
letters removed
2 packages, 1 fetched
END
check remove-unknown packages remove letters <<'END'
istle packages remove: the project does not have the package letters
exit status 1
END

# What git pull brings: another lock file, whose packages are not here yet.
cp main.ist project.ist project-lock.ist "$root/other"
cd "$root/other" || exit 1
check run-old-packages main.ist <<'END'
main.ist:2:1: the packages in .packages are not those of project-lock.ist: run istle packages fetch
exit status 1
END
check fetch-new-lock packages fetch <<'END'
greetings 1.1.0
words 1.1.0
2 packages, 2 fetched
END
# And a project.ist that somebody changed by hand.
sed 's/1\.1\.0/1.0.0/' project.ist >changed && mv changed project.ist
check run-lower main.ist <<'END'
greetings 1.1.0 with words 1.1.0
END
check fetch-changed-locked packages fetch --locked <<'END'
istle packages fetch: project-lock.ist is not what project.ist asks for: run istle packages fetch
exit status 1
END
check fetch-changed packages fetch <<'END'
greetings 1.0.0
words 1.0.0
2 packages, 2 fetched
END
sed 's/1\.0\.0/1.1.0/' project.ist >changed && mv changed project.ist
check run-not-in-lock main.ist <<'END'
main.ist:2:1: project-lock.ist does not have greetings 1.1.0 from file://ROOT/greetings: run istle packages fetch
exit status 1
END

# --- Content that changed ---

cd "$root/blog" || exit 1
echo "; changed" >>.packages/words/words.ist
check fetch-edited packages fetch <<'END'
istle packages fetch: .packages/words is not what was fetched: undo the change, or delete the directory to fetch it again
exit status 1
END
check remove-edited packages remove greetings <<'END'
istle packages remove: .packages/words is not what was fetched: undo the change, or delete the directory to fetch it again
exit status 1
END
rm -r .packages/words
check fetch-deleted packages fetch <<'END'
words 1.1.0
2 packages, 1 fetched
END
echo "another file" >.packages/words/another
check fetch-added packages fetch <<'END'
istle packages fetch: .packages/words is not what was fetched: undo the change, or delete the directory to fetch it again
exit status 1
END
rm -r .packages/words

cp project-lock.ist "$root/right-lock.ist"
sed 's/"sha-256:...../"sha-256:00000/' "$root/right-lock.ist" >project-lock.ist
rm -r .packages
check fetch-wrong-digest packages fetch <<'END'
istle packages fetch: greetings 1.1.0: its files are not those of the digest in project-lock.ist
exit status 1
END
sed 's/"sha-256:/"md5:/' "$root/right-lock.ist" >project-lock.ist
check check-lock check project-lock.ist <<'END'
project-lock.ist:3:3: this package is not as istle packages writes it: delete the file and run istle packages fetch, or take it from before the change
project-lock.ist:8:3: this package is not as istle packages writes it: delete the file and run istle packages fetch, or take it from before the change
1 file, 2 problems
exit status 1
END
cp "$root/right-lock.ist" project-lock.ist

old=$(git -C "$root/words" rev-parse "v1.1.0^{commit}")
new=$(git -C "$root/words" rev-parse "v2.0.0^{commit}")
git -C "$root/words" tag --force v1.1.0 v2.0.0 >"$root/tag.log"
check fetch-moved packages fetch <<END
istle packages fetch: words 1.1.0: the tag v1.1.0 was moved to another commit, $new, from the one in project-lock.ist, $old
exit status 1
END
git -C "$root/words" tag --force v1.1.0 "$old" >"$root/tag.log"
check fetch-moved-back packages fetch <<'END'
greetings 1.1.0
words 1.1.0
2 packages, 2 fetched
END

# --- Packages from directories ---

# One that the project uses from a directory takes the place of the one from the repository.
file "$root/local/project.ist" <<END
(table :name "local"
       :packages (table ; one of each
                        "words" (table :directory "../my-words")
                        "greetings" (table :repository "file://$root/greetings" :version "1.1.0")))
END
cp main.ist "$root/local"
file "$root/my-words/project.ist" <<'END'
(table :name "words")
END
file "$root/my-words/words.ist" <<'END'
(export text)
(define text "my words")
END
cd "$root/local" || exit 1
check fetch-replaced packages fetch <<'END'
greetings 1.1.0
1 package, 1 fetched
END
check run-replaced main.ist <<'END'
greetings 1.1.0 with my words
END
check add-replaced packages add "file://$root/words" <<'END'
istle packages add: the project already uses words from a directory
exit status 1
END
check remove-after-comment packages remove words <<'END'
words 1.1.0
2 packages, 1 fetched
END
check remove-last packages remove greetings <<'END'
greetings removed
words removed
0 packages, 0 fetched
END
[ ! -e project-lock.ist ] || fail "a project without packages has a lock file"
file "$root/removed.expected" <<'END'
(table :name "local")
END
same remove-packages-key "$root/removed.expected" project.ist

# A package in a directory brings what it asks for from repositories.
file "$root/near/project.ist" <<END
(table :name "near" :packages (table "words" (table :repository "file://$root/words" :version "1.2.0")))
END
file "$root/near/near.ist" <<'END'
(use (package words) text)
(export near)
(define near (string "near " text))
END
file project.ist <<'END'
(table :name "local" :packages (table "near" (table :directory "../near")))
END
file main.ist <<'END'
(use standard-streams print)
(use (package near) near)
(print near)
END
check fetch-near packages fetch <<'END'
words 1.2.0
1 package, 1 fetched
END
check run-near main.ist <<'END'
near words 1.2.0
END

# A package cannot name files outside it, whether it is fetched or not.
echo '(export near) (use "../my-words/words" text) (define near text)' >"$root/near/near.ist"
check use-outside main.ist <<'END'
../near/near.ist:1:15: ../my-words/words.ist is outside the package in ../near
exit status 1
END
echo '(export near) (define near (source-path "../my-words"))' >"$root/near/near.ist"
check source-path-outside main.ist <<'END'
../near/near.ist:1:29: ../my-words is outside the package in ../near
exit status 1
END
echo '(export near) (define near (source-path "inside/../."))' >"$root/near/near.ist"
check source-path-inside main.ist <<'END'
../near
END

# --- Hostile packages ---

# hostile <name>: what adding the last version of a repository says, which changes nothing.
mkdir "$root/victim" && cd "$root/victim" || exit 1
echo '(table :name "victim")' >project.ist
cp project.ist "$root/victim.ist"
hostile() {
    check "hostile-$1" packages add "file://$root/$1" 1.0.0
    same "hostile-$1-changes-nothing" project.ist "$root/victim.ist"
    [ "$(ls -A .packages)" = "$(printf '.gitignore\n.lock')" ] || fail "hostile-$1 left files"
}

# tree <name> <mode> <path>: releases a package whose tree has an entry that git add would refuse.
tree() {
    echo "(table :name \"$1\")" | file "$1/project.ist"
    git init --quiet "$1"
    git -C "$1" add project.ist
    object=$(echo '../../../stolen' | git -C "$1" hash-object -w --stdin)
    [ "$2" != 160000 ] || object=$new
    base=$(git -C "$1" write-tree)
    kind=blob
    [ "$2" != 160000 ] || kind=commit
    path=$3
    # Each directory of the path is a tree with one entry.
    while [ "$path" != "${path%/*}" ]; do
        object=$(printf '%s %s %s\t%s\n' "$2" "$kind" "$object" "${path##*/}" |
            git -C "$1" mktree --missing)
        path=${path%/*}
        set -- "$1" 040000 "$3"
        kind=tree
    done
    base=$({
        git -C "$1" ls-tree "$base"
        printf '%s %s %s\t%s\n' "$2" "$kind" "$object" "$path"
    } | git -C "$1" mktree --missing)
    git -C "$1" tag v1.0.0 "$(echo hostile | git -C "$1" commit-tree "$base")"
}

cd "$root" || exit 1
tree link 120000 stolen
tree link-inside 120000 a/link
tree submodule 160000 module
tree above 100644 ../stolen.ist
tree above-inside 100644 a/../../stolen.ist
tree git-directory 100644 a/.GIT/config
tree control "100644" "$(printf 'a\001b')"
tree invalid 100644 "$(printf 'a\377b')"
echo one | file cases/project.ist
git init --quiet cases
object=$(echo '(table :name "cases")' | git -C cases hash-object -w --stdin)
base=$(printf '100644 blob %s\tREADME\n100644 blob %s\tproject.ist\n100644 blob %s\treadme\n' \
    "$object" "$object" "$object" | git -C cases mktree)
git -C cases tag v1.0.0 "$(echo hostile | git -C cases commit-tree "$base")"
echo '(table :name "directory" :packages (table "words" (table :directory "../words")))' |
    file directory/project.ist
release directory 1.0.0
echo '(table :name "another")' | file wrong-name/project.ist
echo '(table :name "wrong-name" (exit 3))' | file code/project.ist
echo 'nothing' | file no-project/README.md
release code 1.0.0
release no-project 1.0.0
# Its attributes and its hooks would run something in a checkout.
echo '(table :name "filtered")' | file filtered/project.ist
printf '* filter=run ident export-subst\n' | file filtered/.gitattributes
# shellcheck disable=SC2016
echo '; $Id$ $Format:%H$' | file filtered/filtered.ist
release filtered 1.0.0

cd victim || exit 1
hostile link <<'END'
istle packages add: file://ROOT/link 1.0.0: the package is refused: ["stolen"] is a symbolic link
exit status 1
END
hostile link-inside <<'END'
istle packages add: file://ROOT/link-inside 1.0.0: the package is refused: ["a/link"] is a symbolic link
exit status 1
END
hostile submodule <<'END'
istle packages add: file://ROOT/submodule 1.0.0: the package is refused: ["module"] is a submodule
exit status 1
END
hostile above <<'END'
istle packages add: file://ROOT/above 1.0.0: the package is refused: ["../stolen.ist"] leaves the directory of the package
exit status 1
END
hostile above-inside <<'END'
istle packages add: file://ROOT/above-inside 1.0.0: the package is refused: ["a/../../stolen.ist"] leaves the directory of the package
exit status 1
END
hostile git-directory <<'END'
istle packages add: file://ROOT/git-directory 1.0.0: the package is refused: ["a/.GIT/config"] is inside a repository of Git
exit status 1
END
hostile invalid <<'END'
istle packages add: file://ROOT/invalid 1.0.0: a path is not valid UTF-8
exit status 1
END
hostile cases <<'END'
istle packages add: file://ROOT/cases 1.0.0: the package is refused: only the case of letters tells README from readme
exit status 1
END
hostile directory <<'END'
istle packages add: file://ROOT/directory 1.0.0: the package is refused: it uses words from a directory
exit status 1
END
hostile code <<'END'
istle packages add: file://ROOT/code 1.0.0: project.ist:1:1: expected (table key value ...)
exit status 1
END
hostile no-project <<'END'
istle packages add: file://ROOT/no-project 1.0.0: it has no project.ist, so it is not a package
exit status 1
END
echo "(table :name \"local-address\" :packages (table \"words\"" \
    "(table :repository \"file://$root/words\" :version \"1.0.0\")))" |
    file "$root/local-address/project.ist"
(cd "$root" && release local-address 1.0.0)
check hostile-local-address packages add https://example.com/local-address 1.0.0 <<'END'
istle packages add: https://example.com/local-address 1.0.0: the package is refused: it asks for words from this machine
exit status 1
END
count=$((count + 1))
"$istle" packages add "file://$root/control" 1.0.0 2>&1 | grep -q 'has control characters$' ||
    fail "hostile-control failed"
[ ! -e "$root/victim/stolen.ist" ] && [ ! -e "$root/stolen.ist" ] || fail "a package wrote outside"

check not-changed-by-git packages add "file://$root/filtered" <<'END'
filtered 1.0.0
1 package, 1 fetched
END
same not-changed-by-git-file .packages/filtered/filtered.ist "$root/filtered/filtered.ist"

# A name that is not the one of the package, here and in what a package asks for.
sed "s|\"filtered\"|\"wrong\"|" project.ist >changed && mv changed project.ist
check wrong-name packages fetch <<'END'
istle packages fetch: wrong 1.0.0: the project in this repository is named filtered
exit status 1
END

# Two commands at once.
file "$root/locked.ist" <<'END'
(use files)
(use standard-streams print)
(use system)
(define lock (try (files/open ".packages/.lock" :append)))
(try (files/lock lock))
(let (child (try (system/start-process (first program-arguments) ["packages" "fetch"])))
  (print (string (try (read-all (get child :error))))))
END
check already-locked "$root/locked.ist" "$istle" <<'END'
istle packages fetch: another istle packages is running in this project

END

# --- The command line ---

check address-invalid packages add "ext::sh -c touch% stolen" <<'END'
istle packages add: expected https://host/path, ssh://host/path, user@host:path or file:///path, not ext::sh -c touch% stolen
exit status 1
END
check address-option packages add -- "--upload-pack=touch stolen" <<'END'
istle packages add: expected https://host/path, ssh://host/path, user@host:path or file:///path, not --upload-pack=touch stolen
exit status 1
END
check version-invalid packages add "file://$root/words" 1.0 <<'END'
istle packages add: expected a version, three numbers as in 1.4.2, not 1.0
exit status 1
END
check version-missing packages add "file://$root/words" 9.0.0 <<'END'
istle packages add: file://ROOT/words 9.0.0: fatal: couldn't find remote ref refs/tags/v9.0.0
exit status 1
END
git init --quiet "$root/empty"
check version-none packages add "file://$root/empty" <<'END'
istle packages add: file://ROOT/empty: it has no tag with a version, as v1.4.2
exit status 1
END
file "$root/usage" <<'END'
usage: istle packages fetch [--locked]
       istle packages add repository [version]
       istle packages update [name ...]
       istle packages remove name
exit status 2
END
check usage packages <"$root/usage"
check usage-unknown packages install <"$root/usage"
check usage-argument packages remove <<'END'
istle packages remove: <name> is required
exit status 2
END
file mistakes/project.ist <<'END'
(table :name "mistakes"
       :packages (table "a" (table :repository "http://example.com/a" :version "1.0.0")
                        "b" (table :repository "https://user:secret@example.com/b" :version "1.0.0")
                        "c" (table :repository "https://example.com/c" :version "1.0")
                        "d" (table :repository "git@example.com:d" :version "01.0.0")
                        "e" (table :repository "ssh://git@example.com/e")
                        "f" (table :repository "ssh://example.com/f" :version "1.0.0" :directory "f")
                        "g" (table :repository "git@example.com:g" :version "1.0.0")))
END
check mistakes check mistakes/project.ist <<'END'
mistakes/project.ist:2:29: expected the address of a repository: https://host/path, ssh://host/path, user@host:path or file:///path
mistakes/project.ist:3:29: expected the address of a repository: https://host/path, ssh://host/path, user@host:path or file:///path
mistakes/project.ist:4:29: expected a version, three numbers as in 1.4.2
mistakes/project.ist:5:29: expected a version, three numbers as in 1.4.2
mistakes/project.ist:6:29: expected (table :directory "path") or (table :repository "address" :version "1.4.2"), with where the package comes from
mistakes/project.ist:7:29: expected (table :directory "path") or (table :repository "address" :version "1.4.2"), with where the package comes from
mistakes/project.ist:8:29: there is no mistakes/project-lock.ist: run istle packages fetch
1 file, 7 problems
exit status 1
END

# --- The version of Istle (ADR-093) ---

# The one in development counts as the one that it leads to.
mkdir "$root/needs" && cd "$root/needs" || exit 1
echo "(table :name \"needs\" :istle \"${version%-development}\")" >project.ist
check istle-enough check project.ist <<'END'
1 file, 0 problems
END
echo '(table :name "needs" :istle "0.0.9")' >project.ist
check istle-higher check project.ist <<'END'
1 file, 0 problems
END
echo '(table :name "needs" :istle "0.1")' >project.ist
check istle-mistake check project.ist <<'END'
project.ist:1:29: expected a version of Istle, three numbers as in 0.1.0
1 file, 1 problem
exit status 1
END
# Only that is said, as a newer Istle may know the other keys, even those before it.
echo '(table :name "needs" :later 1 :istle "999.0.0")' >project.ist
check istle-lower check project.ist <<END
project.ist:1:38: this project needs Istle 999.0.0 or later, and this is $version
1 file, 1 problem
exit status 1
END
echo '(table :name "later" :istle "999.0.0")' | file "$root/later/project.ist"
echo '(export text) (define text "later")' | file "$root/later/later.ist"
release "$root/later" 1.0.0
echo '(table :name "needs")' >project.ist
check add-needs-newer packages add "file://$root/later" <<END
istle packages add: file://ROOT/later 1.0.0: project.ist:1:29: this project needs Istle 999.0.0 or later, and this is $version
exit status 1
END
[ "$(cat project.ist)" = '(table :name "needs")' ] || fail "a refused package changed the project"
echo '(table :name "needs" :packages (table "later" (table :directory "../later")))' >project.ist
echo '(use (package later) text)' >main.ist
check use-needs-newer main.ist <<END
../later/project.ist:1:29: this project needs Istle 999.0.0 or later, and this is $version
exit status 1
END
cd "$root" || exit 1
check no-project-here packages fetch <<'END'
istle packages fetch: there is no project.ist here, nor in a directory above this one
exit status 1
END

[ "$failures" -eq 0 ] && echo "packages: $count tests passed"
[ "$failures" -eq 0 ]
