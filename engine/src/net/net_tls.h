#pragma once

#include "defines.h"
#include "memory/allocator.h"
#include "net/net_socket.h"

#if defined(YPLATFORM_NONE) && !defined(YNET_DISABLED)
#define YNET_DISABLED 1
#endif

typedef enum NET_TLS_RESULT {
    NET_TLS_OK = 0,
    NET_TLS_WANT_READ = 1,
    NET_TLS_WANT_WRITE = 2,
    NET_TLS_CLOSED = 3,
    NET_TLS_ERR_INVALID = -1,
    NET_TLS_ERR_UNSUPPORTED = -2,
    NET_TLS_ERR_NO_MEMORY = -3,
    NET_TLS_ERR_CONFIG = -4,
    NET_TLS_ERR_CERT_LOAD = -5,
    NET_TLS_ERR_CERT_VERIFY = -6,
    NET_TLS_ERR_HANDSHAKE = -7,
    NET_TLS_ERR_IO = -8,
    NET_TLS_ERR_TIMEOUT = -9,
} NET_TLS_RESULT;

typedef enum NET_TLS_VERIFY_MODE {
    /** @brief Strict certificate & hostname verification enabled (default). */
    NET_TLS_VERIFY_DEFAULT = 0,
    /** @brief Explicitly require certificate & hostname verification. */
    NET_TLS_VERIFY_REQUIRED = 1,
    /** @brief Disable certificate verification (insecure; only for explicit debugging). */
    NET_TLS_VERIFY_NONE_INSECURE = 2,
} NET_TLS_VERIFY_MODE;

typedef struct NET_TLS_CLIENT_CONFIG {
    /** @brief Hostname for SNI and certificate SAN/CN verification (required when verifying). */
    const char* server_name;
    NET_TLS_VERIFY_MODE verify_mode;
    /** @brief Optional PEM-encoded trusted CA certificate bundle (may or may not be NUL-terminated). */
    const char* ca_pem;
    u32 ca_pem_size;
    /** @brief Optional path to a PEM CA bundle file. */
    const char* ca_file_path;
    /** @brief If true, also load OS root CAs even when ca_pem/ca_file_path is set. Default: auto when neither ca_pem nor ca_file_path is provided. */
    b8 use_system_roots;
    /** @brief Optional pointer to a 32-byte SHA-256 digest pinning the peer leaf certificate (DER). */
    const u8* pinned_cert_sha256;
    /** @brief Optional NULL-terminated array of ALPN protocol names (e.g. {"http/1.1", NULL}). */
    const char* const* alpn_protocols;
    /** @brief Optional allocator override for session state (zero-init => engine heap with MEMORY_TAG_NET). */
    ALLOCATOR allocator;
} NET_TLS_CLIENT_CONFIG;

typedef struct NET_TLS_SERVER_CONFIG {
    /** @brief PEM-encoded server certificate chain (may or may not be NUL-terminated). */
    const char* cert_pem;
    u32 cert_pem_size;
    /** @brief PEM-encoded server private key (may or may not be NUL-terminated). */
    const char* key_pem;
    u32 key_pem_size;
    /** @brief Optional NULL-terminated array of ALPN protocol names. */
    const char* const* alpn_protocols;
    /** @brief Optional allocator override for session state (zero-init => engine heap with MEMORY_TAG_NET). */
    ALLOCATOR allocator;
} NET_TLS_SERVER_CONFIG;

typedef struct NET_TLS_SESSION NET_TLS_SESSION;

/** @brief Returns true when TLS is compiled in and supported on this platform. */
YAPI b8 net_tls_is_available(void);

/** @brief Initializes global TLS/crypto library state (thread-safe, ref-counted). */
YAPI b8 net_tls_system_init(void);

/** @brief Releases a global TLS/crypto library reference; frees internal state at zero. */
YAPI void net_tls_system_shutdown(void);

/** @brief Creates a non-blocking TLS client session wrapping an already-open TCP socket (non-owning). */
YAPI NET_TLS_SESSION* net_tls_client_create(NET_TCP_SOCKET* tcp_sock, const NET_TLS_CLIENT_CONFIG* config, NET_TLS_RESULT* out_err);

/** @brief Creates a non-blocking TLS server session wrapping an accepted TCP socket (non-owning). */
YAPI NET_TLS_SESSION* net_tls_server_create(NET_TCP_SOCKET* tcp_sock, const NET_TLS_SERVER_CONFIG* config, NET_TLS_RESULT* out_err);

/** @brief Destroys a TLS session and releases all associated memory. Does not close the TCP socket. */
YAPI void net_tls_session_destroy(NET_TLS_SESSION* session);

/** @brief Advances the non-blocking TLS handshake. Returns NET_TLS_OK when established, or WANT_READ/WANT_WRITE. */
YAPI NET_TLS_RESULT net_tls_handshake_step(NET_TLS_SESSION* session);

/** @brief Encrypts and sends up to size bytes. Returns NET_TLS_WANT_READ/WANT_WRITE if socket would block. */
YAPI NET_TLS_RESULT net_tls_send(NET_TLS_SESSION* session, const void* data, u32 size, u32* out_sent);

/** @brief Reads and decrypts up to capacity bytes. Returns NET_TLS_CLOSED on peer close_notify/EOF. */
YAPI NET_TLS_RESULT net_tls_recv(NET_TLS_SESSION* session, void* out_data, u32 capacity, u32* out_received);

/** @brief Sends a TLS close_notify alert. */
YAPI NET_TLS_RESULT net_tls_close_notify(NET_TLS_SESSION* session);

/** @brief Returns true once the TLS handshake completed and peer verification (if enabled) passed. */
YAPI b8 net_tls_is_handshake_done(const NET_TLS_SESSION* session);

/** @brief Returns decrypted bytes already buffered inside the TLS layer ready to read without socket I/O. */
YAPI u32 net_tls_pending_bytes(const NET_TLS_SESSION* session);

/** @brief Returns verification failure bitmask from the underlying TLS library (0 when verified cleanly). */
YAPI u32 net_tls_verify_flags(const NET_TLS_SESSION* session);

/** @brief Computes SHA-1 digest (20 bytes) using the proven TLS crypto library. */
YAPI b8 net_tls_sha1(const u8* data, u32 size, u8 out_digest[20]);

/** @brief Computes SHA-256 digest (32 bytes) using the proven TLS crypto library. */
YAPI b8 net_tls_sha256(const u8* data, u32 size, u8 out_digest[32]);

/** @brief Encodes bytes to standard Base64 with NUL termination using the proven TLS library. */
YAPI b8 net_tls_base64_encode(const u8* src, u32 src_len, char* dst, u32 dst_cap, u32* out_len);
