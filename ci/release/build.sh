#!/bin/sh
# ci/release/build.sh <linux|macos> <name> <directory>: builds the sources in the current directory
# and leaves <name>.tar.gz in the directory. ci/release.sh runs it.
#
# The program has SQLite and zlib inside on Linux, where a clean system may not have them, and takes
# them from the system on macOS. OpenSSL always comes from the system, as version 3.
set -eu
system=$1
name=$2
directory=$3

if [ "$system" = linux ]; then
    libraries=/usr/lib/$(gcc -dumpmachine)
    set -- SQLITE_LIBS="$libraries/libsqlite3.a" ZLIB_LIBS="$libraries/libz.a"
else
    # Another version of OpenSSL, for trying this on a machine without version 3.
    formula=${RELEASE_OPENSSL:-openssl@3}
    openssl=$(brew --prefix "$formula")
    [ -d "$openssl/include" ] || {
        echo "release: needs $formula: brew install $formula" >&2
        exit 1
    }
    set -- OPENSSL_CFLAGS="-I$openssl/include" OPENSSL_LIBS="-L$openssl/lib -lssl -lcrypto"
fi
jobs=$(getconf _NPROCESSORS_ONLN)
make -j"$jobs" CFLAGS=-O2 "$@" >"$directory/build.log" 2>&1 || {
    tail -n 40 "$directory/build.log" >&2
    exit 1
}
make install CFLAGS=-O2 "$@" DESTDIR="$directory/stage" PREFIX="/$name" >/dev/null

# The files belong to root, whoever extracts them as root.
if [ "$system" = linux ]; then
    tar -C "$directory/stage" --owner=0 --group=0 -czf "$directory/$name.tar.gz" "$name"
else
    COPYFILE_DISABLE=1 tar -C "$directory/stage" --uid 0 --gid 0 --uname root --gname wheel \
        -czf "$directory/$name.tar.gz" "$name"
fi
