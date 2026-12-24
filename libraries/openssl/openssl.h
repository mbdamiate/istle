#ifndef ISTLE_OPENSSL_H
#define ISTLE_OPENSSL_H

/*
 * OpenSSL for the libraries that use it, loaded when a program first needs it, since most programs
 * never do and loading it takes more than all the rest of a start (ADR-079). This is not a library.
 *
 * It includes the headers of OpenSSL, after which each function named below is called by its own
 * name, through a table. A function that is missing here does not link: add it to its list and to
 * the names at the end.
 */

#define OPENSSL_API_COMPAT 30000 /* only what OpenSSL 3.0 does not deprecate (ADR-029) */
#define OPENSSL_NO_DEPRECATED

#include "istle.h"

#include <openssl/core_names.h>
#include <openssl/crypto.h>
#include <openssl/err.h>
#include <openssl/evp.h>
#include <openssl/kdf.h>
#include <openssl/ssl.h>
#include <openssl/x509v3.h>

#if OPENSSL_VERSION_NUMBER < 0x30000000L
#error "Istle needs OpenSSL 3.0 or later"
#endif

#define OPENSSL_CRYPTO_FUNCTIONS(X)                                                                \
    X(BIO_ctrl)                                                                                    \
    X(BIO_ctrl_pending)                                                                            \
    X(BIO_free)                                                                                    \
    X(BIO_new)                                                                                     \
    X(BIO_read)                                                                                    \
    X(BIO_s_mem)                                                                                   \
    X(BIO_write)                                                                                   \
    X(CRYPTO_memcmp)                                                                               \
    X(CRYPTO_set_mem_functions)                                                                    \
    X(ERR_clear_error)                                                                             \
    X(ERR_error_string_n)                                                                          \
    X(ERR_peek_error)                                                                              \
    X(ERR_reason_error_string)                                                                     \
    X(EVP_CIPHER_CTX_ctrl)                                                                         \
    X(EVP_CIPHER_CTX_free)                                                                         \
    X(EVP_CIPHER_CTX_new)                                                                          \
    X(EVP_CipherFinal_ex)                                                                          \
    X(EVP_CipherInit_ex2)                                                                          \
    X(EVP_CipherUpdate)                                                                            \
    X(EVP_DecodeBlock)                                                                             \
    X(EVP_Digest)                                                                                  \
    X(EVP_EncodeBlock)                                                                             \
    X(EVP_KDF_CTX_free)                                                                            \
    X(EVP_KDF_CTX_new)                                                                             \
    X(EVP_KDF_derive)                                                                              \
    X(EVP_KDF_fetch)                                                                               \
    X(EVP_KDF_free)                                                                                \
    X(EVP_PBE_scrypt)                                                                              \
    X(EVP_Q_digest)                                                                                \
    X(EVP_Q_mac)                                                                                   \
    X(EVP_aes_256_gcm)                                                                             \
    X(EVP_sha1)                                                                                    \
    X(OPENSSL_cleanse)                                                                             \
    X(OPENSSL_init_crypto)                                                                         \
    X(OPENSSL_thread_stop)                                                                         \
    X(OSSL_PARAM_construct_end)                                                                    \
    X(OSSL_PARAM_construct_octet_string)                                                           \
    X(OSSL_PARAM_construct_utf8_string)                                                            \
    X(X509_VERIFY_PARAM_set1_ip_asc)                                                               \
    X(X509_verify_cert_error_string)                                                               \
    X(OpenSSL_version_num)

#define OPENSSL_SSL_FUNCTIONS(X)                                                                   \
    X(SSL_CTX_check_private_key)                                                                   \
    X(SSL_CTX_ctrl)                                                                                \
    X(SSL_CTX_free)                                                                                \
    X(SSL_CTX_load_verify_locations)                                                               \
    X(SSL_CTX_new)                                                                                 \
    X(SSL_CTX_set_default_verify_paths)                                                            \
    X(SSL_CTX_set_num_tickets)                                                                     \
    X(SSL_CTX_set_options)                                                                         \
    X(SSL_CTX_set_verify)                                                                          \
    X(SSL_CTX_use_PrivateKey_file)                                                                 \
    X(SSL_CTX_use_certificate_chain_file)                                                          \
    X(SSL_ctrl)                                                                                    \
    X(SSL_do_handshake)                                                                            \
    X(SSL_free)                                                                                    \
    X(SSL_get0_param)                                                                              \
    X(SSL_get_error)                                                                               \
    X(SSL_get_rbio)                                                                                \
    X(SSL_get_verify_result)                                                                       \
    X(SSL_get_wbio)                                                                                \
    X(SSL_new)                                                                                     \
    X(SSL_read_ex)                                                                                 \
    X(SSL_set1_host)                                                                               \
    X(SSL_set_accept_state)                                                                        \
    X(SSL_set_bio)                                                                                 \
    X(SSL_set_connect_state)                                                                       \
    X(SSL_shutdown)                                                                                \
    X(SSL_write_ex)                                                                                \
    X(TLS_client_method)                                                                           \
    X(TLS_server_method)

#define OPENSSL_DECLARE(name) __typeof__(name) *(name);
struct openssl_functions {
    OPENSSL_CRYPTO_FUNCTIONS(OPENSSL_DECLARE)
    OPENSSL_SSL_FUNCTIONS(OPENSSL_DECLARE)
};
#undef OPENSSL_DECLARE

/* Only for who has called openssl_require. */
extern struct openssl_functions openssl;

/* libcrypto alone, or libssl too, which takes longer to load. */
enum openssl_library { OPENSSL_CRYPTO, OPENSSL_SSL };

/*
 * Loads the shared library unless it was loaded before, and gives OpenSSL the allocator of the
 * core. Every function that programs call does this before it uses OpenSSL. When it cannot be
 * loaded, this is a fault of the caller, whose name it gets, and the same one each time in this
 * process.
 */
istle_status openssl_require(istle_context *context, const char *caller,
                             enum openssl_library library);

/*
 * For the tests: opens other shared libraries in place of those of the build. Before the first
 * load.
 */
void openssl_choose_libraries(const char *crypto, const char *ssl);

#ifndef ISTLE_OPENSSL_IMPLEMENTATION
#define BIO_ctrl openssl.BIO_ctrl
#define BIO_ctrl_pending openssl.BIO_ctrl_pending
#define BIO_free openssl.BIO_free
#define BIO_new openssl.BIO_new
#define BIO_read openssl.BIO_read
#define BIO_s_mem openssl.BIO_s_mem
#define BIO_write openssl.BIO_write
#define CRYPTO_memcmp openssl.CRYPTO_memcmp
#define CRYPTO_set_mem_functions openssl.CRYPTO_set_mem_functions
#define ERR_clear_error openssl.ERR_clear_error
#define ERR_error_string_n openssl.ERR_error_string_n
#define ERR_peek_error openssl.ERR_peek_error
#define ERR_reason_error_string openssl.ERR_reason_error_string
#define EVP_CIPHER_CTX_ctrl openssl.EVP_CIPHER_CTX_ctrl
#define EVP_CIPHER_CTX_free openssl.EVP_CIPHER_CTX_free
#define EVP_CIPHER_CTX_new openssl.EVP_CIPHER_CTX_new
#define EVP_CipherFinal_ex openssl.EVP_CipherFinal_ex
#define EVP_CipherInit_ex2 openssl.EVP_CipherInit_ex2
#define EVP_CipherUpdate openssl.EVP_CipherUpdate
#define EVP_DecodeBlock openssl.EVP_DecodeBlock
#define EVP_Digest openssl.EVP_Digest
#define EVP_EncodeBlock openssl.EVP_EncodeBlock
#define EVP_KDF_CTX_free openssl.EVP_KDF_CTX_free
#define EVP_KDF_CTX_new openssl.EVP_KDF_CTX_new
#define EVP_KDF_derive openssl.EVP_KDF_derive
#define EVP_KDF_fetch openssl.EVP_KDF_fetch
#define EVP_KDF_free openssl.EVP_KDF_free
#define EVP_PBE_scrypt openssl.EVP_PBE_scrypt
#define EVP_Q_digest openssl.EVP_Q_digest
#define EVP_Q_mac openssl.EVP_Q_mac
#define EVP_aes_256_gcm openssl.EVP_aes_256_gcm
#define EVP_sha1 openssl.EVP_sha1
#define OPENSSL_cleanse openssl.OPENSSL_cleanse
#define OPENSSL_init_crypto openssl.OPENSSL_init_crypto
#define OPENSSL_thread_stop openssl.OPENSSL_thread_stop
#define OSSL_PARAM_construct_end openssl.OSSL_PARAM_construct_end
#define OSSL_PARAM_construct_octet_string openssl.OSSL_PARAM_construct_octet_string
#define OSSL_PARAM_construct_utf8_string openssl.OSSL_PARAM_construct_utf8_string
#define X509_VERIFY_PARAM_set1_ip_asc openssl.X509_VERIFY_PARAM_set1_ip_asc
#define X509_verify_cert_error_string openssl.X509_verify_cert_error_string
#define SSL_CTX_check_private_key openssl.SSL_CTX_check_private_key
#define SSL_CTX_ctrl openssl.SSL_CTX_ctrl
#define SSL_CTX_free openssl.SSL_CTX_free
#define SSL_CTX_load_verify_locations openssl.SSL_CTX_load_verify_locations
#define SSL_CTX_new openssl.SSL_CTX_new
#define SSL_CTX_set_default_verify_paths openssl.SSL_CTX_set_default_verify_paths
#define SSL_CTX_set_num_tickets openssl.SSL_CTX_set_num_tickets
#define SSL_CTX_set_options openssl.SSL_CTX_set_options
#define SSL_CTX_set_verify openssl.SSL_CTX_set_verify
#define SSL_CTX_use_PrivateKey_file openssl.SSL_CTX_use_PrivateKey_file
#define SSL_CTX_use_certificate_chain_file openssl.SSL_CTX_use_certificate_chain_file
#define SSL_ctrl openssl.SSL_ctrl
#define SSL_do_handshake openssl.SSL_do_handshake
#define SSL_free openssl.SSL_free
#define SSL_get0_param openssl.SSL_get0_param
#define SSL_get_error openssl.SSL_get_error
#define SSL_get_rbio openssl.SSL_get_rbio
#define SSL_get_verify_result openssl.SSL_get_verify_result
#define SSL_get_wbio openssl.SSL_get_wbio
#define SSL_new openssl.SSL_new
#define SSL_read_ex openssl.SSL_read_ex
#define SSL_set1_host openssl.SSL_set1_host
#define SSL_set_accept_state openssl.SSL_set_accept_state
#define SSL_set_bio openssl.SSL_set_bio
#define SSL_set_connect_state openssl.SSL_set_connect_state
#define SSL_shutdown openssl.SSL_shutdown
#define SSL_write_ex openssl.SSL_write_ex
#define TLS_client_method openssl.TLS_client_method
#define TLS_server_method openssl.TLS_server_method
#endif

#endif
