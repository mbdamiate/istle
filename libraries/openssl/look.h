#ifndef ISTLE_OPENSSL_LOOK_H
#define ISTLE_OPENSSL_LOOK_H

/*
 * What istle doctor says about OpenSSL (ADR-093), apart from openssl.h so that who includes this
 * needs no header of OpenSSL.
 */

struct openssl_look {
    int needed;          /* the major version that this program was built for */
    char version[40];    /* the one that was loaded, or empty */
    const char *problem; /* why it cannot be used, or empty */
    int other;           /* another major version that this system has instead, or 0 */
};

/* Loads both libraries, as their first use does. */
struct openssl_look openssl_look(void);

#endif
