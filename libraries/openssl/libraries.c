/*
 * Never runs and is not part of Istle: the Makefile links it with OpenSSL, and libraries.sh reads
 * from it the names of the libraries.
 */
#include <openssl/crypto.h>
#include <openssl/ssl.h>

int main(void) { return TLS_client_method() != NULL && OpenSSL_version_num() != 0 ? 0 : 1; }
