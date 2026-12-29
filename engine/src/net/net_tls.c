#if !defined(_DEFAULT_SOURCE) && (defined(__linux__) || defined(__unix__) || defined(__POSIX_VERSION))
#define _DEFAULT_SOURCE
#endif

#include "net/net_tls.h"

#if defined(YNET_DISABLED) || defined(YPLATFORM_WEB)

b8 net_tls_is_available(void) { return false; }
b8 net_tls_system_init(void) { return false; }
void net_tls_system_shutdown(void) {}

NET_TLS_SESSION* net_tls_client_create(NET_TCP_SOCKET* tcp_sock, const NET_TLS_CLIENT_CONFIG* config, NET_TLS_RESULT* out_err) {
    (void)tcp_sock;
    (void)config;
    if (out_err) *out_err = NET_TLS_ERR_UNSUPPORTED;
    return 0;
}

NET_TLS_SESSION* net_tls_server_create(NET_TCP_SOCKET* tcp_sock, const NET_TLS_SERVER_CONFIG* config, NET_TLS_RESULT* out_err) {
    (void)tcp_sock;
    (void)config;
    if (out_err) *out_err = NET_TLS_ERR_UNSUPPORTED;
    return 0;
}

void net_tls_session_destroy(NET_TLS_SESSION* session) {
    (void)session;
}

NET_TLS_RESULT net_tls_handshake_step(NET_TLS_SESSION* session) {
    (void)session;
    return NET_TLS_ERR_UNSUPPORTED;
}

NET_TLS_RESULT net_tls_send(NET_TLS_SESSION* session, const void* data, u32 size, u32* out_sent) {
    (void)session;
    (void)data;
    (void)size;
    if (out_sent) *out_sent = 0;
    return NET_TLS_ERR_UNSUPPORTED;
}

NET_TLS_RESULT net_tls_recv(NET_TLS_SESSION* session, void* out_data, u32 capacity, u32* out_received) {
    (void)session;
    (void)out_data;
    (void)capacity;
    if (out_received) *out_received = 0;
    return NET_TLS_ERR_UNSUPPORTED;
}

NET_TLS_RESULT net_tls_close_notify(NET_TLS_SESSION* session) {
    (void)session;
    return NET_TLS_ERR_UNSUPPORTED;
}

b8 net_tls_is_handshake_done(const NET_TLS_SESSION* session) {
    (void)session;
    return false;
}

u32 net_tls_pending_bytes(const NET_TLS_SESSION* session) {
    (void)session;
    return 0;
}

u32 net_tls_verify_flags(const NET_TLS_SESSION* session) {
    (void)session;
    return 0;
}

b8 net_tls_sha1(const u8* data, u32 size, u8 out_digest[20]) {
    (void)data;
    (void)size;
    (void)out_digest;
    return false;
}

b8 net_tls_sha256(const u8* data, u32 size, u8 out_digest[32]) {
    (void)data;
    (void)size;
    (void)out_digest;
    return false;
}

b8 net_tls_base64_encode(const u8* src, u32 src_len, char* dst, u32 dst_cap, u32* out_len) {
    (void)src;
    (void)src_len;
    if (dst && dst_cap > 0) dst[0] = '\0';
    if (out_len) *out_len = 0;
    return false;
}

#else  // Native mbedTLS 3.6.8 backend

#include "core/ymemory.h"
#include "core/ymutex.h"
#include "net/ynet_crypto.h"

#include <mbedtls/base64.h>
#include <mbedtls/ctr_drbg.h>
#include <mbedtls/entropy.h>
#include <mbedtls/error.h>
#include <mbedtls/pk.h>
#include <mbedtls/platform.h>
#include <mbedtls/sha1.h>
#include <mbedtls/sha256.h>
#include <mbedtls/ssl.h>
#include <mbedtls/threading.h>
#include <mbedtls/x509_crt.h>
#include <psa/crypto.h>

#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#if defined(YPLATFORM_WINDOWS)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <wincrypt.h>
#elif !defined(YMEMORY_NO_THREADS)
#include <pthread.h>
#endif

#if defined(YPLATFORM_ANDROID)
#include <dirent.h>
#endif

#define NET_TLS_MAX_CA_FILE_BYTES (8U * 1024U * 1024U)
#define NET_TLS_ANDROID_MAX_CA_FILES 512U

// ---------------------------------------------------------------------------
// Global mbedTLS allocator, entropy hook, threading callbacks, and init refcount
// ---------------------------------------------------------------------------

static void* net_tls_calloc(size_t nmemb, size_t size) {
    if (nmemb == 0 || size == 0) {
        return yallocate(1, MEMORY_TAG_NET);
    }
    if (nmemb > (SIZE_MAX / size)) {
        return 0;
    }
    size_t total = nmemb * size;
    // yallocate always returns zero-initialized memory.
    return yallocate((u64)total, MEMORY_TAG_NET);
}

static void net_tls_free(void* ptr) {
    if (ptr) {
        yfree(ptr);
    }
}

// Referenced by mbedTLS when MBEDTLS_ENTROPY_HARDWARE_ALT is defined.
int mbedtls_hardware_poll(void* data, unsigned char* output, size_t len, size_t* olen) {
    (void)data;
    if (olen) *olen = 0;
    if (!output && len > 0) return MBEDTLS_ERR_ENTROPY_SOURCE_FAILED;
    if (len == 0) return 0;

    size_t offset = 0;
    while (offset < len) {
        size_t chunk = len - offset;
        if (chunk > (size_t)UINT32_MAX) chunk = (size_t)UINT32_MAX;
        if (!ynet_crypto_random_bytes(output + offset, (u32)chunk)) {
            return MBEDTLS_ERR_ENTROPY_SOURCE_FAILED;
        }
        offset += chunk;
    }
    if (olen) *olen = len;
    return 0;
}

#if defined(MBEDTLS_THREADING_ALT)
static void net_tls_mutex_init(mbedtls_threading_mutex_t* mutex) {
    if (!mutex) return;
    mutex->internal_data = 0;
    mutex->is_valid = 0;
    YMUTEX m = {0};
    if (ymutex_create(&m)) {
        mutex->internal_data = m.internal_data;
        mutex->is_valid = 1;
    }
}

static void net_tls_mutex_free(mbedtls_threading_mutex_t* mutex) {
    if (!mutex || !mutex->is_valid) return;
    YMUTEX m = {.internal_data = mutex->internal_data};
    ymutex_destroy(&m);
    mutex->internal_data = 0;
    mutex->is_valid = 0;
}

static int net_tls_mutex_lock(mbedtls_threading_mutex_t* mutex) {
    if (!mutex || !mutex->is_valid) return MBEDTLS_ERR_THREADING_BAD_INPUT_DATA;
    YMUTEX m = {.internal_data = mutex->internal_data};
    return ymutex_lock(&m) ? 0 : MBEDTLS_ERR_THREADING_MUTEX_ERROR;
}

static int net_tls_mutex_unlock(mbedtls_threading_mutex_t* mutex) {
    if (!mutex || !mutex->is_valid) return MBEDTLS_ERR_THREADING_BAD_INPUT_DATA;
    YMUTEX m = {.internal_data = mutex->internal_data};
    return ymutex_unlock(&m) ? 0 : MBEDTLS_ERR_THREADING_MUTEX_ERROR;
}
#endif

#if defined(YPLATFORM_WINDOWS)
static SRWLOCK g_tls_init_lock = SRWLOCK_INIT;
static void tls_global_lock(void) { AcquireSRWLockExclusive(&g_tls_init_lock); }
static void tls_global_unlock(void) { ReleaseSRWLockExclusive(&g_tls_init_lock); }
#elif !defined(YMEMORY_NO_THREADS)
static pthread_mutex_t g_tls_init_lock = PTHREAD_MUTEX_INITIALIZER;
static void tls_global_lock(void) { (void)pthread_mutex_lock(&g_tls_init_lock); }
static void tls_global_unlock(void) { (void)pthread_mutex_unlock(&g_tls_init_lock); }
#else
static void tls_global_lock(void) {}
static void tls_global_unlock(void) {}
#endif

static u32 g_tls_init_refcount = 0;

b8 net_tls_is_available(void) { return true; }

b8 net_tls_system_init(void) {
    tls_global_lock();
    if (g_tls_init_refcount > 0) {
        g_tls_init_refcount++;
        tls_global_unlock();
        return true;
    }

    (void)mbedtls_platform_set_calloc_free(net_tls_calloc, net_tls_free);
#if defined(MBEDTLS_THREADING_ALT)
    mbedtls_threading_set_alt(net_tls_mutex_init, net_tls_mutex_free, net_tls_mutex_lock, net_tls_mutex_unlock);
#endif
    psa_status_t st = psa_crypto_init();
    if (st != PSA_SUCCESS) {
#if defined(MBEDTLS_THREADING_ALT)
        mbedtls_threading_free_alt();
#endif
        tls_global_unlock();
        return false;
    }
    g_tls_init_refcount = 1U;
    tls_global_unlock();
    return true;
}

void net_tls_system_shutdown(void) {
    tls_global_lock();
    if (g_tls_init_refcount == 0) {
        tls_global_unlock();
        return;
    }
    g_tls_init_refcount--;
    if (g_tls_init_refcount == 0) {
        mbedtls_psa_crypto_free();
#if defined(MBEDTLS_THREADING_ALT)
        mbedtls_threading_free_alt();
#endif
    }
    tls_global_unlock();
}

// ---------------------------------------------------------------------------
// Utility crypto/encoding helpers (backed by mbedTLS)
// ---------------------------------------------------------------------------

b8 net_tls_sha1(const u8* data, u32 size, u8 out_digest[20]) {
    if (!out_digest || (!data && size > 0)) return false;
    static const u8 empty = 0;
    return mbedtls_sha1(size > 0 ? data : &empty, (size_t)size, out_digest) == 0;
}

b8 net_tls_sha256(const u8* data, u32 size, u8 out_digest[32]) {
    if (!out_digest || (!data && size > 0)) return false;
    static const u8 empty = 0;
    return mbedtls_sha256(size > 0 ? data : &empty, (size_t)size, out_digest, 0) == 0;
}

b8 net_tls_base64_encode(const u8* src, u32 src_len, char* dst, u32 dst_cap, u32* out_len) {
    if (out_len) *out_len = 0;
    if (!dst || dst_cap == 0 || (!src && src_len > 0)) return false;
    size_t olen = 0;
    static const u8 empty = 0;
    int rc = mbedtls_base64_encode((unsigned char*)dst, (size_t)dst_cap, &olen, src_len > 0 ? src : &empty, (size_t)src_len);
    if (rc != 0) {
        dst[0] = '\0';
        return false;
    }
    if (out_len) *out_len = (u32)olen;
    return true;
}

// ---------------------------------------------------------------------------
// PEM & OS root CA loading helpers
// ---------------------------------------------------------------------------

static b8 parse_pem_cert_buffer(mbedtls_x509_crt* crt, const ALLOCATOR* alloc, const char* pem, u32 pem_size, u32* out_parsed_count) {
    if (!crt || !pem) return false;
    u32 len = pem_size > 0 ? pem_size : (u32)strlen(pem);
    if (len == 0) return false;

    b8 needs_nul = (pem[len - 1U] != '\0');
    u32 buf_len = len + (needs_nul ? 1U : 0U);
    char* copy = (char*)allocator_allocate(alloc, buf_len, 8, MEMORY_TAG_NET);
    if (!copy) return false;
    memcpy(copy, pem, len);
    if (needs_nul) copy[len] = '\0';

    int rc = mbedtls_x509_crt_parse(crt, (const unsigned char*)copy, (size_t)buf_len);
    allocator_free(alloc, copy, buf_len);
    if (rc < 0) return false;
    if (out_parsed_count) *out_parsed_count = 1U;
    return true;
}

static b8 parse_pem_cert_file(mbedtls_x509_crt* crt, const ALLOCATOR* alloc, const char* path) {
    if (!crt || !path || path[0] == '\0') return false;
    FILE* f = fopen(path, "rb");
    if (!f) return false;
    if (fseek(f, 0, SEEK_END) != 0) {
        fclose(f);
        return false;
    }
    long fsize = ftell(f);
    if (fsize <= 0 || (u64)fsize > NET_TLS_MAX_CA_FILE_BYTES) {
        fclose(f);
        return false;
    }
    if (fseek(f, 0, SEEK_SET) != 0) {
        fclose(f);
        return false;
    }
    u32 buf_len = (u32)fsize + 1U;
    char* buf = (char*)allocator_allocate(alloc, buf_len, 8, MEMORY_TAG_NET);
    if (!buf) {
        fclose(f);
        return false;
    }
    size_t read_bytes = fread(buf, 1, (size_t)fsize, f);
    fclose(f);
    if (read_bytes != (size_t)fsize) {
        allocator_free(alloc, buf, buf_len);
        return false;
    }
    buf[fsize] = '\0';
    int rc = mbedtls_x509_crt_parse(crt, (const unsigned char*)buf, (size_t)buf_len);
    allocator_free(alloc, buf, buf_len);
    return rc >= 0;
}

static b8 load_system_root_cas(mbedtls_x509_crt* crt, const ALLOCATOR* alloc) {
    b8 loaded_any = false;
#if defined(YPLATFORM_WINDOWS)
    HCERTSTORE store = CertOpenSystemStoreA(0, "ROOT");
    if (store) {
        PCCERT_CONTEXT ctx = NULL;
        while ((ctx = CertEnumCertificatesInStore(store, ctx)) != NULL) {
            if (ctx->dwCertEncodingType == X509_ASN_ENCODING && ctx->pbCertEncoded && ctx->cbCertEncoded > 0) {
                if (mbedtls_x509_crt_parse_der(crt, ctx->pbCertEncoded, (size_t)ctx->cbCertEncoded) == 0) {
                    loaded_any = true;
                }
            }
        }
        CertCloseStore(store, 0);
    }
#else
    const char* env_file = getenv("SSL_CERT_FILE");
    if (env_file && env_file[0] != '\0' && parse_pem_cert_file(crt, alloc, env_file)) {
        loaded_any = true;
    }
    static const char* const candidates[] = {
        "/etc/ssl/certs/ca-certificates.crt",
        "/etc/pki/tls/certs/ca-bundle.crt",
        "/etc/ssl/ca-bundle.pem",
        "/etc/ssl/cert.pem",
        "/etc/pki/tls/cacert.pem",
    };
    if (!loaded_any) {
        for (u32 i = 0; i < (u32)(sizeof(candidates) / sizeof(candidates[0])); ++i) {
            if (parse_pem_cert_file(crt, alloc, candidates[i])) {
                loaded_any = true;
                break;
            }
        }
    }
#if defined(YPLATFORM_ANDROID)
    if (!loaded_any) {
        DIR* dir = opendir("/system/etc/security/cacerts");
        if (dir) {
            u32 count = 0;
            struct dirent* ent = 0;
            while ((ent = readdir(dir)) != 0 && count < NET_TLS_ANDROID_MAX_CA_FILES) {
                if (ent->d_name[0] == '.') continue;
                char full[512];
                int n = snprintf(full, sizeof(full), "/system/etc/security/cacerts/%s", ent->d_name);
                if (n > 0 && (u32)n < sizeof(full)) {
                    if (parse_pem_cert_file(crt, alloc, full)) {
                        loaded_any = true;
                    }
                    count++;
                }
            }
            closedir(dir);
        }
    }
#endif
#endif
    return loaded_any;
}

// ---------------------------------------------------------------------------
// Session structure and custom non-blocking BIO callbacks
// ---------------------------------------------------------------------------

struct NET_TLS_SESSION {
    ALLOCATOR allocator;
    NET_TCP_SOCKET* tcp_sock;
    mbedtls_ssl_context ssl;
    mbedtls_ssl_config conf;
    mbedtls_entropy_context entropy;
    mbedtls_ctr_drbg_context ctr_drbg;
    mbedtls_x509_crt ca_chain;
    mbedtls_x509_crt own_cert;
    mbedtls_pk_context own_key;
    b8 is_server;
    b8 handshake_done;
    b8 verify_peer;
    b8 has_pin;
    u8 pinned_sha256[32];
    u32 verify_flags;
};

static int net_tls_bio_send(void* ctx, const unsigned char* buf, size_t len) {
    NET_TLS_SESSION* s = (NET_TLS_SESSION*)ctx;
    if (!s || !s->tcp_sock || !net_tcp_is_open(s->tcp_sock)) {
        return MBEDTLS_ERR_SSL_INTERNAL_ERROR;
    }
    u32 chunk = len > (size_t)UINT32_MAX ? UINT32_MAX : (u32)len;
    u32 sent = 0;
    NET_SOCKET_RESULT res = net_tcp_send(s->tcp_sock, buf, chunk, &sent);
    if (res == NET_SOCKET_WOULD_BLOCK || res == NET_SOCKET_IN_PROGRESS) {
        return MBEDTLS_ERR_SSL_WANT_WRITE;
    }
    if (res != NET_SOCKET_OK) {
        return MBEDTLS_ERR_SSL_CONN_EOF;
    }
    return (int)sent;
}

static int net_tls_bio_recv(void* ctx, unsigned char* buf, size_t len) {
    NET_TLS_SESSION* s = (NET_TLS_SESSION*)ctx;
    if (!s || !s->tcp_sock || !net_tcp_is_open(s->tcp_sock)) {
        return 0;
    }
    u32 chunk = len > (size_t)UINT32_MAX ? UINT32_MAX : (u32)len;
    u32 recvd = 0;
    NET_SOCKET_RESULT res = net_tcp_recv(s->tcp_sock, buf, chunk, &recvd);
    if (res == NET_SOCKET_WOULD_BLOCK || res == NET_SOCKET_IN_PROGRESS) {
        return MBEDTLS_ERR_SSL_WANT_READ;
    }
    if (res == NET_SOCKET_CLOSED) {
        return 0;
    }
    if (res != NET_SOCKET_OK) {
        return MBEDTLS_ERR_SSL_CONN_EOF;
    }
    return (int)recvd;
}

static void init_session_contexts(NET_TLS_SESSION* s) {
    mbedtls_ssl_init(&s->ssl);
    mbedtls_ssl_config_init(&s->conf);
    mbedtls_entropy_init(&s->entropy);
    mbedtls_ctr_drbg_init(&s->ctr_drbg);
    mbedtls_x509_crt_init(&s->ca_chain);
    mbedtls_x509_crt_init(&s->own_cert);
    mbedtls_pk_init(&s->own_key);
}

static void free_session_contexts(NET_TLS_SESSION* s) {
    mbedtls_ssl_free(&s->ssl);
    mbedtls_ssl_config_free(&s->conf);
    mbedtls_x509_crt_free(&s->ca_chain);
    mbedtls_x509_crt_free(&s->own_cert);
    mbedtls_pk_free(&s->own_key);
    mbedtls_ctr_drbg_free(&s->ctr_drbg);
    mbedtls_entropy_free(&s->entropy);
}

static b8 seed_session_drbg(NET_TLS_SESSION* s, const char* pers) {
    int rc = mbedtls_ctr_drbg_seed(
        &s->ctr_drbg,
        mbedtls_entropy_func,
        &s->entropy,
        (const unsigned char*)pers,
        strlen(pers));
    return rc == 0;
}

static NET_TLS_RESULT map_tls_err(int rc) {
    if (rc == 0) return NET_TLS_OK;
    if (rc == MBEDTLS_ERR_SSL_WANT_READ) return NET_TLS_WANT_READ;
    if (rc == MBEDTLS_ERR_SSL_WANT_WRITE) return NET_TLS_WANT_WRITE;
    if (rc == MBEDTLS_ERR_SSL_RECEIVED_NEW_SESSION_TICKET) return NET_TLS_WANT_READ;
    if (rc == MBEDTLS_ERR_SSL_PEER_CLOSE_NOTIFY || rc == MBEDTLS_ERR_SSL_CONN_EOF) return NET_TLS_CLOSED;
    if (rc == MBEDTLS_ERR_X509_CERT_VERIFY_FAILED) return NET_TLS_ERR_CERT_VERIFY;
    if (rc == MBEDTLS_ERR_SSL_ALLOC_FAILED) return NET_TLS_ERR_NO_MEMORY;
    return NET_TLS_ERR_HANDSHAKE;
}

NET_TLS_SESSION* net_tls_client_create(NET_TCP_SOCKET* tcp_sock, const NET_TLS_CLIENT_CONFIG* config, NET_TLS_RESULT* out_err) {
    if (out_err) *out_err = NET_TLS_OK;
    if (!tcp_sock || !net_tcp_is_open(tcp_sock)) {
        if (out_err) *out_err = NET_TLS_ERR_INVALID;
        return 0;
    }

    NET_TLS_VERIFY_MODE verify_mode = config ? config->verify_mode : NET_TLS_VERIFY_DEFAULT;
    b8 verify_peer = (verify_mode != NET_TLS_VERIFY_NONE_INSECURE);
    if (verify_peer && (!config || !config->server_name || config->server_name[0] == '\0')) {
        if (out_err) *out_err = NET_TLS_ERR_CONFIG;
        return 0;
    }

    if (!net_tls_system_init()) {
        if (out_err) *out_err = NET_TLS_ERR_CONFIG;
        return 0;
    }

    ALLOCATOR alloc = (config && config->allocator.vtable) ? config->allocator : allocator_heap(MEMORY_TAG_NET);
    if (alloc.default_tag == 0) alloc.default_tag = (u8)MEMORY_TAG_NET;

    NET_TLS_SESSION* s = (NET_TLS_SESSION*)allocator_allocate(&alloc, sizeof(NET_TLS_SESSION), 16, MEMORY_TAG_NET);
    if (!s) {
        net_tls_system_shutdown();
        if (out_err) *out_err = NET_TLS_ERR_NO_MEMORY;
        return 0;
    }
    s->allocator = alloc;
    s->tcp_sock = tcp_sock;
    s->is_server = false;
    s->verify_peer = verify_peer;
    init_session_contexts(s);

    if (config && config->pinned_cert_sha256) {
        s->has_pin = true;
        memcpy(s->pinned_sha256, config->pinned_cert_sha256, 32);
    }

    NET_TLS_RESULT err = NET_TLS_ERR_CONFIG;
    if (!seed_session_drbg(s, "ywmaa_net_tls_client")) {
        err = NET_TLS_ERR_CONFIG;
        goto fail;
    }

    if (mbedtls_ssl_config_defaults(&s->conf, MBEDTLS_SSL_IS_CLIENT, MBEDTLS_SSL_TRANSPORT_STREAM, MBEDTLS_SSL_PRESET_DEFAULT) != 0) {
        err = NET_TLS_ERR_CONFIG;
        goto fail;
    }

    mbedtls_ssl_conf_rng(&s->conf, mbedtls_ctr_drbg_random, &s->ctr_drbg);

    if (verify_peer) {
        b8 has_explicit_ca = config && ((config->ca_pem && config->ca_pem_size > 0) || (config->ca_file_path && config->ca_file_path[0] != '\0'));
        b8 loaded_ca = false;

        if (config && config->ca_pem && (config->ca_pem_size > 0 || config->ca_pem[0] != '\0')) {
            if (!parse_pem_cert_buffer(&s->ca_chain, &alloc, config->ca_pem, config->ca_pem_size, 0)) {
                err = NET_TLS_ERR_CERT_LOAD;
                goto fail;
            }
            loaded_ca = true;
        }
        if (config && config->ca_file_path && config->ca_file_path[0] != '\0') {
            if (!parse_pem_cert_file(&s->ca_chain, &alloc, config->ca_file_path)) {
                err = NET_TLS_ERR_CERT_LOAD;
                goto fail;
            }
            loaded_ca = true;
        }
        if (!has_explicit_ca || (config && config->use_system_roots)) {
            if (load_system_root_cas(&s->ca_chain, &alloc)) {
                loaded_ca = true;
            }
        }
        if (loaded_ca) {
            mbedtls_ssl_conf_ca_chain(&s->conf, &s->ca_chain, NULL);
        }
        mbedtls_ssl_conf_authmode(&s->conf, MBEDTLS_SSL_VERIFY_REQUIRED);
    } else {
        mbedtls_ssl_conf_authmode(&s->conf, MBEDTLS_SSL_VERIFY_NONE);
    }

    if (config && config->alpn_protocols) {
        if (mbedtls_ssl_conf_alpn_protocols(&s->conf, (const char**)config->alpn_protocols) != 0) {
            err = NET_TLS_ERR_CONFIG;
            goto fail;
        }
    }

    if (mbedtls_ssl_setup(&s->ssl, &s->conf) != 0) {
        err = NET_TLS_ERR_NO_MEMORY;
        goto fail;
    }

    if (config && config->server_name && config->server_name[0] != '\0') {
        if (mbedtls_ssl_set_hostname(&s->ssl, config->server_name) != 0) {
            err = NET_TLS_ERR_CONFIG;
            goto fail;
        }
    }

    mbedtls_ssl_set_bio(&s->ssl, s, net_tls_bio_send, net_tls_bio_recv, NULL);
    return s;

fail:
    free_session_contexts(s);
    allocator_free(&alloc, s, sizeof(NET_TLS_SESSION));
    net_tls_system_shutdown();
    if (out_err) *out_err = err;
    return 0;
}

NET_TLS_SESSION* net_tls_server_create(NET_TCP_SOCKET* tcp_sock, const NET_TLS_SERVER_CONFIG* config, NET_TLS_RESULT* out_err) {
    if (out_err) *out_err = NET_TLS_OK;
    if (!tcp_sock || !net_tcp_is_open(tcp_sock) || !config || !config->cert_pem || !config->key_pem) {
        if (out_err) *out_err = NET_TLS_ERR_INVALID;
        return 0;
    }

    if (!net_tls_system_init()) {
        if (out_err) *out_err = NET_TLS_ERR_CONFIG;
        return 0;
    }

    ALLOCATOR alloc = config->allocator.vtable ? config->allocator : allocator_heap(MEMORY_TAG_NET);
    if (alloc.default_tag == 0) alloc.default_tag = (u8)MEMORY_TAG_NET;

    NET_TLS_SESSION* s = (NET_TLS_SESSION*)allocator_allocate(&alloc, sizeof(NET_TLS_SESSION), 16, MEMORY_TAG_NET);
    if (!s) {
        net_tls_system_shutdown();
        if (out_err) *out_err = NET_TLS_ERR_NO_MEMORY;
        return 0;
    }
    s->allocator = alloc;
    s->tcp_sock = tcp_sock;
    s->is_server = true;
    init_session_contexts(s);

    NET_TLS_RESULT err = NET_TLS_ERR_CONFIG;
    if (!seed_session_drbg(s, "ywmaa_net_tls_server")) {
        goto fail;
    }

    if (!parse_pem_cert_buffer(&s->own_cert, &alloc, config->cert_pem, config->cert_pem_size, 0)) {
        err = NET_TLS_ERR_CERT_LOAD;
        goto fail;
    }

    u32 key_len = config->key_pem_size > 0 ? config->key_pem_size : (u32)strlen(config->key_pem);
    if (key_len == 0) {
        err = NET_TLS_ERR_CERT_LOAD;
        goto fail;
    }
    b8 key_needs_nul = (config->key_pem[key_len - 1U] != '\0');
    u32 key_buf_len = key_len + (key_needs_nul ? 1U : 0U);
    char* key_copy = (char*)allocator_allocate(&alloc, key_buf_len, 8, MEMORY_TAG_NET);
    if (!key_copy) {
        err = NET_TLS_ERR_NO_MEMORY;
        goto fail;
    }
    memcpy(key_copy, config->key_pem, key_len);
    if (key_needs_nul) key_copy[key_len] = '\0';
    int key_rc = mbedtls_pk_parse_key(&s->own_key, (const unsigned char*)key_copy, (size_t)key_buf_len, NULL, 0, mbedtls_ctr_drbg_random, &s->ctr_drbg);
    ynet_crypto_wipe(key_copy, key_buf_len);
    allocator_free(&alloc, key_copy, key_buf_len);
    if (key_rc != 0) {
        err = NET_TLS_ERR_CERT_LOAD;
        goto fail;
    }

    if (mbedtls_ssl_config_defaults(&s->conf, MBEDTLS_SSL_IS_SERVER, MBEDTLS_SSL_TRANSPORT_STREAM, MBEDTLS_SSL_PRESET_DEFAULT) != 0) {
        goto fail;
    }
    mbedtls_ssl_conf_rng(&s->conf, mbedtls_ctr_drbg_random, &s->ctr_drbg);
    if (mbedtls_ssl_conf_own_cert(&s->conf, &s->own_cert, &s->own_key) != 0) {
        err = NET_TLS_ERR_CERT_LOAD;
        goto fail;
    }
    if (config->alpn_protocols) {
        if (mbedtls_ssl_conf_alpn_protocols(&s->conf, (const char**)config->alpn_protocols) != 0) {
            goto fail;
        }
    }
    if (mbedtls_ssl_setup(&s->ssl, &s->conf) != 0) {
        err = NET_TLS_ERR_NO_MEMORY;
        goto fail;
    }

    mbedtls_ssl_set_bio(&s->ssl, s, net_tls_bio_send, net_tls_bio_recv, NULL);
    return s;

fail:
    free_session_contexts(s);
    allocator_free(&alloc, s, sizeof(NET_TLS_SESSION));
    net_tls_system_shutdown();
    if (out_err) *out_err = err;
    return 0;
}

void net_tls_session_destroy(NET_TLS_SESSION* session) {
    if (!session) return;
    ALLOCATOR alloc = session->allocator;
    free_session_contexts(session);
    allocator_free(&alloc, session, sizeof(NET_TLS_SESSION));
    net_tls_system_shutdown();
}

NET_TLS_RESULT net_tls_handshake_step(NET_TLS_SESSION* session) {
    if (!session) return NET_TLS_ERR_INVALID;
    if (session->handshake_done) return NET_TLS_OK;

    int rc = mbedtls_ssl_handshake(&session->ssl);
    if (rc == 0) {
        session->verify_flags = mbedtls_ssl_get_verify_result(&session->ssl);
        if (!session->is_server && session->verify_peer && session->verify_flags != 0) {
            return NET_TLS_ERR_CERT_VERIFY;
        }
        if (!session->is_server && session->has_pin) {
            const mbedtls_x509_crt* peer = mbedtls_ssl_get_peer_cert(&session->ssl);
            if (!peer || !peer->raw.p || peer->raw.len == 0) {
                return NET_TLS_ERR_CERT_VERIFY;
            }
            u8 digest[32];
            if (!net_tls_sha256(peer->raw.p, (u32)peer->raw.len, digest) ||
                !ynet_crypto_verify32(digest, session->pinned_sha256)) {
                return NET_TLS_ERR_CERT_VERIFY;
            }
        }
        session->handshake_done = true;
        return NET_TLS_OK;
    }

    if (rc == MBEDTLS_ERR_X509_CERT_VERIFY_FAILED) {
        session->verify_flags = mbedtls_ssl_get_verify_result(&session->ssl);
        return NET_TLS_ERR_CERT_VERIFY;
    }
    return map_tls_err(rc);
}

NET_TLS_RESULT net_tls_send(NET_TLS_SESSION* session, const void* data, u32 size, u32* out_sent) {
    if (out_sent) *out_sent = 0;
    if (!session || !session->handshake_done || (!data && size > 0)) return NET_TLS_ERR_INVALID;
    if (size == 0) return NET_TLS_OK;

    int rc = mbedtls_ssl_write(&session->ssl, (const unsigned char*)data, (size_t)size);
    if (rc > 0) {
        if (out_sent) *out_sent = (u32)rc;
        return NET_TLS_OK;
    }
    return map_tls_err(rc);
}

NET_TLS_RESULT net_tls_recv(NET_TLS_SESSION* session, void* out_data, u32 capacity, u32* out_received) {
    if (out_received) *out_received = 0;
    if (!session || !session->handshake_done || !out_data || capacity == 0) return NET_TLS_ERR_INVALID;

    int rc = mbedtls_ssl_read(&session->ssl, (unsigned char*)out_data, (size_t)capacity);
    if (rc > 0) {
        if (out_received) *out_received = (u32)rc;
        return NET_TLS_OK;
    }
    if (rc == 0) return NET_TLS_CLOSED;
    return map_tls_err(rc);
}

NET_TLS_RESULT net_tls_close_notify(NET_TLS_SESSION* session) {
    if (!session) return NET_TLS_ERR_INVALID;
    int rc = mbedtls_ssl_close_notify(&session->ssl);
    return map_tls_err(rc);
}

b8 net_tls_is_handshake_done(const NET_TLS_SESSION* session) {
    return session && session->handshake_done;
}

u32 net_tls_pending_bytes(const NET_TLS_SESSION* session) {
    if (!session) return 0;
    return (u32)mbedtls_ssl_get_bytes_avail(&session->ssl);
}

u32 net_tls_verify_flags(const NET_TLS_SESSION* session) {
    return session ? session->verify_flags : 0;
}

#endif  // Native mbedTLS 3.6.8 backend
