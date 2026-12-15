#!/bin/sh
# Makes the certificates of the TLS tests again, valid for a hundred years: sh make-certificates.sh
#
# authority.pem signs server.pem, made for localhost, 127.0.0.1 and ::1, whose key is
# server-key.pem. self-signed.pem signs itself, for the same names, with self-signed-key.pem.
# invalid.pem is not PEM at all. The keys are for tests only.

set -eu
cd "$(dirname "$0")"
days=36500
key() { openssl genpkey -algorithm EC -pkeyopt ec_paramgen_curve:P-256 -out "$1"; }
names="subjectAltName=DNS:localhost,IP:127.0.0.1,IP:::1"

key authority-key.pem
openssl req -x509 -new -key authority-key.pem -days "$days" -subj "/CN=Istle test authority" \
    -addext "basicConstraints=critical,CA:TRUE" -addext "keyUsage=critical,keyCertSign" \
    -out authority.pem

key server-key.pem
openssl req -new -key server-key.pem -subj "/CN=localhost" -out server.csr
printf '%s\nbasicConstraints=CA:FALSE\nextendedKeyUsage=serverAuth\n' "$names" >server.ext
openssl x509 -req -in server.csr -CA authority.pem -CAkey authority-key.pem -CAcreateserial \
    -days "$days" -extfile server.ext -out server.pem
rm -f server.csr server.ext authority.srl authority-key.pem

key self-signed-key.pem
openssl req -x509 -new -key self-signed-key.pem -days "$days" -subj "/CN=localhost" \
    -addext "$names" -out self-signed.pem

echo "this is not a certificate" >invalid.pem
