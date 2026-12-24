#!/bin/sh
# Prints, as C, the names of the libraries of OpenSSL that a program linked with it would record:
#
#   sh libraries/openssl/libraries.sh <program linked with libssl and libcrypto>
#
# On macOS each is the path that the library declares as its own, and on Linux its name with its
# version, which the system then looks for in its directories. So what openssl.c opens is what
# linking would have loaded (ADR-079).
set -u

program=$1
case $(uname -s) in
Darwin) names=$(otool -L "$program" | sed -n 's/^[[:space:]]*\(.*\) (compatibility.*/\1/p') ;;
*) names=$(LC_ALL=C readelf -d "$program" | sed -n 's/.*(NEEDED).*\[\(.*\)\].*/\1/p') ;;
esac || exit 1

for library in crypto ssl; do
    name=$(echo "$names" | grep "lib$library\\." | head -n 1)
    if [ -z "$name" ]; then
        echo "the shared library lib$library of OpenSSL was not found: OPENSSL_LIBS has to name" \
            "shared libraries, not static ones" >&2
        exit 1
    fi
    echo "#define OPENSSL_LIB$(echo $library | tr '[:lower:]' '[:upper:]') \"$name\""
done
