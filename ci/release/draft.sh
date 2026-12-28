#!/bin/sh
# ci/release/draft.sh <tag>: makes a draft of the release of a version on GitHub (ADR-094),
# with what ci/release.sh left in build/release/ for the four systems and the notes of CHANGELOG.md.
# With CHECK_ONLY=yes, it only checks them and shows the notes. Nobody else sees a draft until a
# person publishes it. It needs gh.
set -eu

fail() {
    echo "draft: $*" >&2
    exit 1
}

tag=$1
version=$(cat VERSION)
[ "$tag" = "v$version" ] || fail "the tag is $tag, and VERSION has $version"
case $version in
*-development) fail "$version is not a version to publish" ;;
esac

cd build/release
set -- install.sh
for system in linux macos; do
    for architecture in x86_64 arm64; do
        set -- "$@" "istle-$version-$system-$architecture.tar.gz" \
            "istle-$version-$system-$architecture.sha256"
    done
done
for file in "$@"; do
    [ -s "$file" ] || fail "there is no build/release/$file"
    case $file in
    *.sha256) sha256sum --check --quiet "$file" || fail "$file is of another program" ;;
    esac
done
grep -q "^release_version=$version\$" install.sh || fail "install.sh is of another version"

# The section of the version, without its title.
awk -v title="## $version" '
    /^## / { inside = ($0 == title); next }
    inside { print }
' ../../CHANGELOG.md | sed '/./,$!d' >notes.md
[ -s notes.md ] || fail "CHANGELOG.md has no section \"## $version\""

cat notes.md
[ "${CHECK_ONLY:-no}" = no ] || exit 0
gh release create "$tag" --draft --verify-tag --title "Istle $version" --notes-file notes.md "$@"
