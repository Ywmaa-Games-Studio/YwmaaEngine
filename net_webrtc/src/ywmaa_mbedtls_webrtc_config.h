#pragma once

// Plugin-private mbedTLS 3.6.8 configuration overlay for optional -Dwebrtc=true (libdatachannel).
// Included via -DMBEDTLS_USER_CONFIG_FILE="ywmaa_mbedtls_webrtc_config.h".
// Default builds (-Dwebrtc=false) never compile this config.

// Supply entropy via mbedtls_hardware_poll() backed by the engine's CSPRNG callback.
#define MBEDTLS_NO_PLATFORM_ENTROPY
#define MBEDTLS_ENTROPY_HARDWARE_ALT

// Threading: mandatory for mbedTLS 3.x + PSA Crypto inside libdatachannel worker threads.
#define MBEDTLS_THREADING_C
#define MBEDTLS_THREADING_ALT

// DTLS 1.2 + TLS 1.2 + X.509 cert generation + PSA Crypto for libdatachannel WebRTC.
#define MBEDTLS_SSL_CLI_C
#define MBEDTLS_SSL_SRV_C
#define MBEDTLS_SSL_PROTO_TLS1_2
#define MBEDTLS_SSL_PROTO_DTLS
#define MBEDTLS_SSL_DTLS_ANTI_REPLAY
#define MBEDTLS_SSL_DTLS_HELLO_VERIFY
#define MBEDTLS_SSL_DTLS_SRTP
#define MBEDTLS_SSL_EXPORT_KEYS
#define MBEDTLS_PSA_CRYPTO_C
#define MBEDTLS_HAVE_TIME
#define MBEDTLS_HAVE_TIME_DATE
#define MBEDTLS_FS_IO
#define MBEDTLS_X509_CRT_WRITE_C
#define MBEDTLS_X509_CREATE_C
#define MBEDTLS_PK_WRITE_C

// Disable unused networking, storage, legacy ciphers, and self-tests.
#undef MBEDTLS_NET_C
#undef MBEDTLS_PSA_CRYPTO_STORAGE_C
#undef MBEDTLS_PSA_ITS_FILE_C
#undef MBEDTLS_SELF_TEST
#undef MBEDTLS_DEBUG_C
#undef MBEDTLS_ARIA_C
#undef MBEDTLS_CAMELLIA_C
#undef MBEDTLS_DES_C
#undef MBEDTLS_MD5_C
#undef MBEDTLS_RIPEMD160_C
#undef MBEDTLS_NIST_KW_C
#undef MBEDTLS_PKCS7_C
#undef MBEDTLS_LMS_C
#undef MBEDTLS_ECJPAKE_C
#undef MBEDTLS_ECP_DP_CURVE448_ENABLED
#undef MBEDTLS_ECDH_VARIANT_EVEREST_ENABLED
#undef MBEDTLS_PSA_P256M_DRIVER_ENABLED
