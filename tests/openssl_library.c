/*
 * A library that says that it is OpenSSL of some VERSION, and has none of its other functions, for
 * openssl_test.c. The Makefile builds one for each version that the test needs.
 */
#ifndef VERSION
#include <openssl/opensslv.h>
#define VERSION OPENSSL_VERSION_NUMBER
#endif

unsigned long OpenSSL_version_num(void);

unsigned long OpenSSL_version_num(void) { return VERSION; }
