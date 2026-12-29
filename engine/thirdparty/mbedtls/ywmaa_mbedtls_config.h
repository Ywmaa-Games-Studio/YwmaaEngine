#pragma once

// Minimal YwmaaEngine mbedTLS 3.6.8 configuration overlay.
// Included via -DMBEDTLS_USER_CONFIG_FILE="ywmaa_mbedtls_config.h".

// Route all allocations through YwmaaEngine's MEMORY_TAG_NET allocator.
#define MBEDTLS_PLATFORM_C
#define MBEDTLS_PLATFORM_MEMORY

// Supply entropy via mbedtls_hardware_poll() backed by ynet_crypto_random_bytes().
#define MBEDTLS_NO_PLATFORM_ENTROPY
#define MBEDTLS_ENTROPY_HARDWARE_ALT

// Threading: use YMUTEX-backed alt mutexes on threaded builds; disable under -DYMEMORY_NO_THREADS.
#if !defined(YMEMORY_NO_THREADS) && !defined(YPLATFORM_NONE)
#define MBEDTLS_THREADING_C
#define MBEDTLS_THREADING_ALT
#else
#undef MBEDTLS_THREADING_C
#undef MBEDTLS_THREADING_ALT
#undef MBEDTLS_THREADING_PTHREAD
#endif

// TLS 1.2 + TLS 1.3 client and server with SNI and ALPN.
#define MBEDTLS_SSL_CLI_C
#define MBEDTLS_SSL_SRV_C
#define MBEDTLS_SSL_PROTO_TLS1_2
#define MBEDTLS_SSL_PROTO_TLS1_3
#define MBEDTLS_SSL_TLS1_3_COMPATIBILITY_MODE
#define MBEDTLS_SSL_SERVER_NAME_INDICATION
#define MBEDTLS_SSL_ALPN
#define MBEDTLS_PSA_CRYPTO_C

// Certificate expiration checking.
#define MBEDTLS_HAVE_TIME
#define MBEDTLS_HAVE_TIME_DATE

// Disable unused I/O, DTLS, legacy ciphers, and self-tests.
#undef MBEDTLS_NET_C
#undef MBEDTLS_FS_IO
#undef MBEDTLS_PSA_CRYPTO_STORAGE_C
#undef MBEDTLS_PSA_ITS_FILE_C
#undef MBEDTLS_SELF_TEST
#undef MBEDTLS_DEBUG_C
#undef MBEDTLS_TIMING_C
#undef MBEDTLS_SSL_PROTO_DTLS
#undef MBEDTLS_SSL_DTLS_ANTI_REPLAY
#undef MBEDTLS_SSL_DTLS_HELLO_VERIFY
#undef MBEDTLS_SSL_DTLS_CLIENT_PORT_REUSE
#undef MBEDTLS_SSL_DTLS_CONNECTION_ID
#undef MBEDTLS_ARIA_C
#undef MBEDTLS_CAMELLIA_C
#undef MBEDTLS_DES_C
#undef MBEDTLS_MD5_C
#undef MBEDTLS_RIPEMD160_C
#undef MBEDTLS_NIST_KW_C
#undef MBEDTLS_PKCS7_C
#undef MBEDTLS_LMS_C
#undef MBEDTLS_ECJPAKE_C
#undef MBEDTLS_SSL_COOKIE_C
#undef MBEDTLS_SSL_TICKET_C
#undef MBEDTLS_SSL_CACHE_C
#undef MBEDTLS_ECP_DP_CURVE448_ENABLED
#undef MBEDTLS_ECDH_VARIANT_EVEREST_ENABLED
#undef MBEDTLS_PSA_P256M_DRIVER_ENABLED
