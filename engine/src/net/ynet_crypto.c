#if !defined(_DEFAULT_SOURCE) && (defined(__linux__) || defined(__unix__) || defined(__POSIX_VERSION))
#define _DEFAULT_SOURCE
#endif

#include "net/ynet_crypto.h"

#ifdef YNET_DISABLED

b8 ynet_crypto_is_available(void) { return false; }

b8 ynet_crypto_random_bytes(u8* out_buf, u32 size) {
    (void)out_buf;
    (void)size;
    return false;
}

void ynet_crypto_set_test_entropy(YNET_CRYPTO_ENTROPY_FN fn, void* user_data) {
    (void)fn;
    (void)user_data;
}

void ynet_crypto_wipe(void* data, u32 size) {
    (void)data;
    (void)size;
}

b8 ynet_crypto_verify16(const u8 a[16], const u8 b[16]) {
    (void)a;
    (void)b;
    return false;
}

b8 ynet_crypto_verify32(const u8 a[32], const u8 b[32]) {
    (void)a;
    (void)b;
    return false;
}

b8 ynet_crypto_x25519_keypair(u8 out_secret[YNET_CRYPTO_SECRET_KEY_SIZE], u8 out_public[YNET_CRYPTO_PUBLIC_KEY_SIZE]) {
    (void)out_secret;
    (void)out_public;
    return false;
}

b8 ynet_crypto_x25519_shared(u8 out_shared[YNET_CRYPTO_KEY_SIZE], const u8 my_secret[YNET_CRYPTO_SECRET_KEY_SIZE], const u8 their_public[YNET_CRYPTO_PUBLIC_KEY_SIZE]) {
    (void)out_shared;
    (void)my_secret;
    (void)their_public;
    return false;
}

b8 ynet_crypto_blake2b_keyed(u8* out_hash, u32 hash_size, const u8* key, u32 key_size, const u8* msg, u32 msg_size) {
    (void)out_hash;
    (void)hash_size;
    (void)key;
    (void)key_size;
    (void)msg;
    (void)msg_size;
    return false;
}

b8 ynet_crypto_derive_session_keys(
    const u8 shared_secret[YNET_CRYPTO_KEY_SIZE],
    const u8 client_pub[YNET_CRYPTO_PUBLIC_KEY_SIZE],
    const u8 server_pub[YNET_CRYPTO_PUBLIC_KEY_SIZE],
    const u8* psk,
    u32 psk_size,
    u64 client_salt,
    u64 server_salt,
    b8 is_server,
    YNET_SESSION_KEYS* out_keys) {
    (void)shared_secret;
    (void)client_pub;
    (void)server_pub;
    (void)psk;
    (void)psk_size;
    (void)client_salt;
    (void)server_salt;
    (void)is_server;
    (void)out_keys;
    return false;
}

void ynet_crypto_make_nonce(const u8 prefix[YNET_CRYPTO_NONCE_PREFIX_SIZE], u64 packet_nonce, u8 out_nonce[YNET_CRYPTO_NONCE_SIZE]) {
    (void)prefix;
    (void)packet_nonce;
    (void)out_nonce;
}

b8 ynet_crypto_aead_encrypt(
    const u8 key[YNET_CRYPTO_KEY_SIZE],
    const u8 nonce[YNET_CRYPTO_NONCE_SIZE],
    const u8* aad,
    u32 aad_size,
    const u8* plaintext,
    u32 plaintext_size,
    u8* out_ciphertext,
    u8 out_tag[YNET_CRYPTO_TAG_SIZE]) {
    (void)key;
    (void)nonce;
    (void)aad;
    (void)aad_size;
    (void)plaintext;
    (void)plaintext_size;
    (void)out_ciphertext;
    (void)out_tag;
    return false;
}

b8 ynet_crypto_aead_decrypt(
    const u8 key[YNET_CRYPTO_KEY_SIZE],
    const u8 nonce[YNET_CRYPTO_NONCE_SIZE],
    const u8* aad,
    u32 aad_size,
    const u8* ciphertext,
    u32 ciphertext_size,
    const u8 tag[YNET_CRYPTO_TAG_SIZE],
    u8* out_plaintext) {
    (void)key;
    (void)nonce;
    (void)aad;
    (void)aad_size;
    (void)ciphertext;
    (void)ciphertext_size;
    (void)tag;
    (void)out_plaintext;
    return false;
}

void ynet_replay_window_reset(YNET_REPLAY_WINDOW* win) {
    if (win) *win = (YNET_REPLAY_WINDOW){0};
}

b8 ynet_replay_window_check(const YNET_REPLAY_WINDOW* win, u64 nonce) {
    (void)win;
    (void)nonce;
    return false;
}

void ynet_replay_window_accept(YNET_REPLAY_WINDOW* win, u64 nonce) {
    (void)win;
    (void)nonce;
}

b8 ynet_cookie_secrets_init(YNET_COOKIE_SECRETS* state, f64 now_s, f64 rotate_interval_s) {
    (void)state;
    (void)now_s;
    (void)rotate_interval_s;
    return false;
}

b8 ynet_cookie_secrets_maybe_rotate(YNET_COOKIE_SECRETS* state, f64 now_s) {
    (void)state;
    (void)now_s;
    return false;
}

void ynet_cookie_secrets_wipe(YNET_COOKIE_SECRETS* state) {
    (void)state;
}

b8 ynet_cookie_compute(
    const u8 secret[YNET_CRYPTO_COOKIE_SECRET_SIZE],
    u64 transport_peer_tag,
    u64 client_salt,
    u64 server_salt,
    const u8 client_pub[YNET_CRYPTO_PUBLIC_KEY_SIZE],
    u32 timestamp_bucket,
    u8 out_mac[YNET_CRYPTO_COOKIE_MAC_SIZE]) {
    (void)secret;
    (void)transport_peer_tag;
    (void)client_salt;
    (void)server_salt;
    (void)client_pub;
    (void)timestamp_bucket;
    (void)out_mac;
    return false;
}

b8 ynet_cookie_verify(
    const YNET_COOKIE_SECRETS* state,
    f64 now_s,
    f64 max_age_s,
    u64 transport_peer_tag,
    u64 client_salt,
    u64 server_salt,
    const u8 client_pub[YNET_CRYPTO_PUBLIC_KEY_SIZE],
    u32 cookie_ts_bucket,
    const u8 cookie_mac[YNET_CRYPTO_COOKIE_MAC_SIZE]) {
    (void)state;
    (void)now_s;
    (void)max_age_s;
    (void)transport_peer_tag;
    (void)client_salt;
    (void)server_salt;
    (void)client_pub;
    (void)cookie_ts_bucket;
    (void)cookie_mac;
    return false;
}

#else  // !YNET_DISABLED

#include "net/vendor/monocypher.h"

#include <string.h>

#if defined(YPLATFORM_WINDOWS)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <bcrypt.h>
#elif defined(YPLATFORM_APPLE) || defined(YPLATFORM_ANDROID)
#include <stdlib.h>
#elif defined(YPLATFORM_WEB)
#include <unistd.h>
#elif defined(YPLATFORM_LINUX) || defined(YPLATFORM_UNIX) || defined(YPLATFORM_POSIX)
#include <errno.h>
#include <fcntl.h>
#include <sys/random.h>
#include <unistd.h>
#endif

static YNET_CRYPTO_ENTROPY_FN g_test_entropy_fn = 0;
static void* g_test_entropy_user_data = 0;

static void store_le32(u8 out[4], u32 v) {
    out[0] = (u8)(v & 0xFFU);
    out[1] = (u8)((v >> 8) & 0xFFU);
    out[2] = (u8)((v >> 16) & 0xFFU);
    out[3] = (u8)((v >> 24) & 0xFFU);
}

static void store_le64(u8 out[8], u64 v) {
    out[0] = (u8)(v & 0xFFU);
    out[1] = (u8)((v >> 8) & 0xFFU);
    out[2] = (u8)((v >> 16) & 0xFFU);
    out[3] = (u8)((v >> 24) & 0xFFU);
    out[4] = (u8)((v >> 32) & 0xFFU);
    out[5] = (u8)((v >> 40) & 0xFFU);
    out[6] = (u8)((v >> 48) & 0xFFU);
    out[7] = (u8)((v >> 56) & 0xFFU);
}

b8 ynet_crypto_is_available(void) { return true; }

void ynet_crypto_set_test_entropy(YNET_CRYPTO_ENTROPY_FN fn, void* user_data) {
    g_test_entropy_fn = fn;
    g_test_entropy_user_data = fn ? user_data : 0;
}

static b8 os_random_bytes(u8* out_buf, u32 size) {
    if (size == 0) return true;
#if defined(YPLATFORM_WINDOWS)
    NTSTATUS st = BCryptGenRandom(NULL, out_buf, (ULONG)size, BCRYPT_USE_SYSTEM_PREFERRED_RNG);
    return st == 0;
#elif defined(YPLATFORM_APPLE) || defined(YPLATFORM_ANDROID)
    arc4random_buf(out_buf, (size_t)size);
    return true;
#elif defined(YPLATFORM_WEB)
    u32 offset = 0;
    while (offset < size) {
        u32 chunk = size - offset;
        if (chunk > 256U) chunk = 256U;
        if (getentropy(out_buf + offset, (size_t)chunk) != 0) {
            return false;
        }
        offset += chunk;
    }
    return true;
#elif defined(YPLATFORM_LINUX) || defined(YPLATFORM_UNIX) || defined(YPLATFORM_POSIX)
    u32 offset = 0;
    b8 use_urandom = false;
    while (offset < size) {
        if (use_urandom) break;
        ssize_t n = getrandom(out_buf + offset, (size_t)(size - offset), 0);
        if (n < 0) {
            if (errno == EINTR) continue;
            if (errno == ENOSYS) {
                use_urandom = true;
                break;
            }
            return false;
        }
        offset += (u32)n;
    }
    if (use_urandom) {
        int fd = open("/dev/urandom", O_RDONLY | O_CLOEXEC);
        if (fd < 0) return false;
        while (offset < size) {
            ssize_t n = read(fd, out_buf + offset, (size_t)(size - offset));
            if (n < 0) {
                if (errno == EINTR) continue;
                close(fd);
                return false;
            }
            if (n == 0) {
                close(fd);
                return false;
            }
            offset += (u32)n;
        }
        close(fd);
    }
    return true;
#else
    (void)out_buf;
    (void)size;
    return false;
#endif
}

b8 ynet_crypto_random_bytes(u8* out_buf, u32 size) {
    if (!out_buf && size > 0) return false;
    if (size == 0) return true;
    if (g_test_entropy_fn) {
        return g_test_entropy_fn(g_test_entropy_user_data, out_buf, size);
    }
    return os_random_bytes(out_buf, size);
}

void ynet_crypto_wipe(void* data, u32 size) {
    if (!data || size == 0) return;
    crypto_wipe(data, (size_t)size);
}

b8 ynet_crypto_verify16(const u8 a[16], const u8 b[16]) {
    if (!a || !b) return false;
    return crypto_verify16(a, b) == 0;
}

b8 ynet_crypto_verify32(const u8 a[32], const u8 b[32]) {
    if (!a || !b) return false;
    return crypto_verify32(a, b) == 0;
}

b8 ynet_crypto_x25519_keypair(u8 out_secret[YNET_CRYPTO_SECRET_KEY_SIZE], u8 out_public[YNET_CRYPTO_PUBLIC_KEY_SIZE]) {
    if (!out_secret || !out_public) return false;
    if (!ynet_crypto_random_bytes(out_secret, YNET_CRYPTO_SECRET_KEY_SIZE)) {
        crypto_wipe(out_secret, YNET_CRYPTO_SECRET_KEY_SIZE);
        return false;
    }
    crypto_x25519_public_key(out_public, out_secret);
    return true;
}

b8 ynet_crypto_x25519_shared(u8 out_shared[YNET_CRYPTO_KEY_SIZE], const u8 my_secret[YNET_CRYPTO_SECRET_KEY_SIZE], const u8 their_public[YNET_CRYPTO_PUBLIC_KEY_SIZE]) {
    if (!out_shared || !my_secret || !their_public) return false;
    crypto_x25519(out_shared, my_secret, their_public);
    // Constant-time check rejecting all-zero low-order Curve25519 outputs.
    u8 acc = 0;
    for (u32 i = 0; i < YNET_CRYPTO_KEY_SIZE; ++i) {
        acc |= out_shared[i];
    }
    if (acc == 0) {
        crypto_wipe(out_shared, YNET_CRYPTO_KEY_SIZE);
        return false;
    }
    return true;
}

b8 ynet_crypto_blake2b_keyed(u8* out_hash, u32 hash_size, const u8* key, u32 key_size, const u8* msg, u32 msg_size) {
    if (!out_hash || hash_size == 0 || hash_size > 64U) return false;
    if (key_size > 64U || (!key && key_size > 0)) return false;
    if (!msg && msg_size > 0) return false;
    crypto_blake2b_keyed(out_hash, (size_t)hash_size, key, (size_t)key_size, msg, (size_t)msg_size);
    return true;
}

b8 ynet_crypto_derive_session_keys(
    const u8 shared_secret[YNET_CRYPTO_KEY_SIZE],
    const u8 client_pub[YNET_CRYPTO_PUBLIC_KEY_SIZE],
    const u8 server_pub[YNET_CRYPTO_PUBLIC_KEY_SIZE],
    const u8* psk,
    u32 psk_size,
    u64 client_salt,
    u64 server_salt,
    b8 is_server,
    YNET_SESSION_KEYS* out_keys) {
    if (!shared_secret || !client_pub || !server_pub || !out_keys) return false;
    if (!psk && psk_size > 0) return false;

    static const u8 kdf_domain[11] = "ynet-v1-kdf";
    static const u8 c2s_domain[11] = "ynet-v1-c2s";
    static const u8 s2c_domain[11] = "ynet-v1-s2c";

    u8 cs_le[8];
    u8 ss_le[8];
    u8 psk_len_le[4];
    store_le64(cs_le, client_salt);
    store_le64(ss_le, server_salt);
    store_le32(psk_len_le, psk_size);

    crypto_blake2b_ctx ctx;
    u8 prk[64];
    crypto_blake2b_keyed_init(&ctx, sizeof(prk), shared_secret, YNET_CRYPTO_KEY_SIZE);
    crypto_blake2b_update(&ctx, kdf_domain, sizeof(kdf_domain));
    crypto_blake2b_update(&ctx, client_pub, YNET_CRYPTO_PUBLIC_KEY_SIZE);
    crypto_blake2b_update(&ctx, server_pub, YNET_CRYPTO_PUBLIC_KEY_SIZE);
    crypto_blake2b_update(&ctx, cs_le, sizeof(cs_le));
    crypto_blake2b_update(&ctx, ss_le, sizeof(ss_le));
    crypto_blake2b_update(&ctx, psk_len_le, sizeof(psk_len_le));
    if (psk && psk_size > 0) {
        crypto_blake2b_update(&ctx, psk, (size_t)psk_size);
    }
    crypto_blake2b_final(&ctx, prk);

    u8 c2s[YNET_CRYPTO_KEY_SIZE + YNET_CRYPTO_NONCE_PREFIX_SIZE];
    u8 s2c[YNET_CRYPTO_KEY_SIZE + YNET_CRYPTO_NONCE_PREFIX_SIZE];
    crypto_blake2b_keyed(c2s, sizeof(c2s), prk, 32U, c2s_domain, sizeof(c2s_domain));
    crypto_blake2b_keyed(s2c, sizeof(s2c), prk + 32U, 32U, s2c_domain, sizeof(s2c_domain));

    if (is_server) {
        memcpy(out_keys->tx_key, s2c, YNET_CRYPTO_KEY_SIZE);
        memcpy(out_keys->tx_nonce_prefix, s2c + YNET_CRYPTO_KEY_SIZE, YNET_CRYPTO_NONCE_PREFIX_SIZE);
        memcpy(out_keys->rx_key, c2s, YNET_CRYPTO_KEY_SIZE);
        memcpy(out_keys->rx_nonce_prefix, c2s + YNET_CRYPTO_KEY_SIZE, YNET_CRYPTO_NONCE_PREFIX_SIZE);
    } else {
        memcpy(out_keys->tx_key, c2s, YNET_CRYPTO_KEY_SIZE);
        memcpy(out_keys->tx_nonce_prefix, c2s + YNET_CRYPTO_KEY_SIZE, YNET_CRYPTO_NONCE_PREFIX_SIZE);
        memcpy(out_keys->rx_key, s2c, YNET_CRYPTO_KEY_SIZE);
        memcpy(out_keys->rx_nonce_prefix, s2c + YNET_CRYPTO_KEY_SIZE, YNET_CRYPTO_NONCE_PREFIX_SIZE);
    }

    crypto_wipe(&ctx, sizeof(ctx));
    crypto_wipe(prk, sizeof(prk));
    crypto_wipe(c2s, sizeof(c2s));
    crypto_wipe(s2c, sizeof(s2c));
    return true;
}

void ynet_crypto_make_nonce(const u8 prefix[YNET_CRYPTO_NONCE_PREFIX_SIZE], u64 packet_nonce, u8 out_nonce[YNET_CRYPTO_NONCE_SIZE]) {
    if (!prefix || !out_nonce) return;
    memcpy(out_nonce, prefix, YNET_CRYPTO_NONCE_PREFIX_SIZE);
    store_le64(out_nonce + YNET_CRYPTO_NONCE_PREFIX_SIZE, packet_nonce);
}

b8 ynet_crypto_aead_encrypt(
    const u8 key[YNET_CRYPTO_KEY_SIZE],
    const u8 nonce[YNET_CRYPTO_NONCE_SIZE],
    const u8* aad,
    u32 aad_size,
    const u8* plaintext,
    u32 plaintext_size,
    u8* out_ciphertext,
    u8 out_tag[YNET_CRYPTO_TAG_SIZE]) {
    if (!key || !nonce || !out_tag) return false;
    if (aad_size > 0 && !aad) return false;
    if (plaintext_size > 0 && (!plaintext || !out_ciphertext)) return false;

    crypto_aead_ctx ctx;
    crypto_aead_init_ietf(&ctx, key, nonce);
    crypto_aead_write(
        &ctx,
        plaintext_size > 0 ? out_ciphertext : 0,
        out_tag,
        aad_size > 0 ? aad : 0,
        (size_t)aad_size,
        plaintext_size > 0 ? plaintext : 0,
        (size_t)plaintext_size);
    crypto_wipe(&ctx, sizeof(ctx));
    return true;
}

b8 ynet_crypto_aead_decrypt(
    const u8 key[YNET_CRYPTO_KEY_SIZE],
    const u8 nonce[YNET_CRYPTO_NONCE_SIZE],
    const u8* aad,
    u32 aad_size,
    const u8* ciphertext,
    u32 ciphertext_size,
    const u8 tag[YNET_CRYPTO_TAG_SIZE],
    u8* out_plaintext) {
    if (!key || !nonce || !tag) return false;
    if (aad_size > 0 && !aad) return false;
    if (ciphertext_size > 0 && (!ciphertext || !out_plaintext)) return false;

    crypto_aead_ctx ctx;
    crypto_aead_init_ietf(&ctx, key, nonce);
    int rc = crypto_aead_read(
        &ctx,
        ciphertext_size > 0 ? out_plaintext : 0,
        tag,
        aad_size > 0 ? aad : 0,
        (size_t)aad_size,
        ciphertext_size > 0 ? ciphertext : 0,
        (size_t)ciphertext_size);
    crypto_wipe(&ctx, sizeof(ctx));

    if (rc != 0) {
        if (out_plaintext && ciphertext_size > 0) {
            memset(out_plaintext, 0, (size_t)ciphertext_size);
        }
        return false;
    }
    return true;
}

void ynet_replay_window_reset(YNET_REPLAY_WINDOW* win) {
    if (!win) return;
    win->max_nonce = 0;
    win->bitmap = 0;
    win->initialized = false;
}

b8 ynet_replay_window_check(const YNET_REPLAY_WINDOW* win, u64 nonce) {
    if (!win) return false;
    if (!win->initialized) return true;
    if (nonce > win->max_nonce) return true;
    u64 diff = win->max_nonce - nonce;
    if (diff >= YNET_CRYPTO_REPLAY_WINDOW_SIZE) return false;
    return (win->bitmap & (1ULL << diff)) == 0ULL;
}

void ynet_replay_window_accept(YNET_REPLAY_WINDOW* win, u64 nonce) {
    if (!win) return;
    if (!win->initialized) {
        win->initialized = true;
        win->max_nonce = nonce;
        win->bitmap = 1ULL;
        return;
    }
    if (nonce > win->max_nonce) {
        u64 shift = nonce - win->max_nonce;
        if (shift >= YNET_CRYPTO_REPLAY_WINDOW_SIZE) {
            win->bitmap = 1ULL;
        } else {
            win->bitmap = (win->bitmap << shift) | 1ULL;
        }
        win->max_nonce = nonce;
        return;
    }
    u64 diff = win->max_nonce - nonce;
    if (diff < YNET_CRYPTO_REPLAY_WINDOW_SIZE) {
        win->bitmap |= (1ULL << diff);
    }
}

b8 ynet_cookie_secrets_init(YNET_COOKIE_SECRETS* state, f64 now_s, f64 rotate_interval_s) {
    if (!state) return false;
    memset(state, 0, sizeof(*state));
    if (!ynet_crypto_random_bytes(state->current_secret, YNET_CRYPTO_COOKIE_SECRET_SIZE)) {
        return false;
    }
    memcpy(state->previous_secret, state->current_secret, YNET_CRYPTO_COOKIE_SECRET_SIZE);
    state->last_rotate_s = now_s;
    state->rotate_interval_s = rotate_interval_s > 0.0 ? rotate_interval_s : 60.0;
    state->initialized = true;
    return true;
}

b8 ynet_cookie_secrets_maybe_rotate(YNET_COOKIE_SECRETS* state, f64 now_s) {
    if (!state || !state->initialized) return false;
    if (now_s - state->last_rotate_s < state->rotate_interval_s) return true;
    u8 next[YNET_CRYPTO_COOKIE_SECRET_SIZE];
    if (!ynet_crypto_random_bytes(next, sizeof(next))) {
        crypto_wipe(next, sizeof(next));
        return false;
    }
    memcpy(state->previous_secret, state->current_secret, YNET_CRYPTO_COOKIE_SECRET_SIZE);
    memcpy(state->current_secret, next, YNET_CRYPTO_COOKIE_SECRET_SIZE);
    crypto_wipe(next, sizeof(next));
    state->last_rotate_s = now_s;
    return true;
}

void ynet_cookie_secrets_wipe(YNET_COOKIE_SECRETS* state) {
    if (!state) return;
    crypto_wipe(state, sizeof(*state));
}

b8 ynet_cookie_compute(
    const u8 secret[YNET_CRYPTO_COOKIE_SECRET_SIZE],
    u64 transport_peer_tag,
    u64 client_salt,
    u64 server_salt,
    const u8 client_pub[YNET_CRYPTO_PUBLIC_KEY_SIZE],
    u32 timestamp_bucket,
    u8 out_mac[YNET_CRYPTO_COOKIE_MAC_SIZE]) {
    if (!secret || !client_pub || !out_mac) return false;

    static const u8 domain[14] = "ynet-v1-cookie";
    u8 peer_le[8];
    u8 cs_le[8];
    u8 ss_le[8];
    u8 ts_le[4];
    store_le64(peer_le, transport_peer_tag);
    store_le64(cs_le, client_salt);
    store_le64(ss_le, server_salt);
    store_le32(ts_le, timestamp_bucket);

    crypto_blake2b_ctx ctx;
    crypto_blake2b_keyed_init(&ctx, YNET_CRYPTO_COOKIE_MAC_SIZE, secret, YNET_CRYPTO_COOKIE_SECRET_SIZE);
    crypto_blake2b_update(&ctx, domain, sizeof(domain));
    crypto_blake2b_update(&ctx, peer_le, sizeof(peer_le));
    crypto_blake2b_update(&ctx, cs_le, sizeof(cs_le));
    crypto_blake2b_update(&ctx, ss_le, sizeof(ss_le));
    crypto_blake2b_update(&ctx, client_pub, YNET_CRYPTO_PUBLIC_KEY_SIZE);
    crypto_blake2b_update(&ctx, ts_le, sizeof(ts_le));
    crypto_blake2b_final(&ctx, out_mac);
    crypto_wipe(&ctx, sizeof(ctx));
    return true;
}

b8 ynet_cookie_verify(
    const YNET_COOKIE_SECRETS* state,
    f64 now_s,
    f64 max_age_s,
    u64 transport_peer_tag,
    u64 client_salt,
    u64 server_salt,
    const u8 client_pub[YNET_CRYPTO_PUBLIC_KEY_SIZE],
    u32 cookie_ts_bucket,
    const u8 cookie_mac[YNET_CRYPTO_COOKIE_MAC_SIZE]) {
    if (!state || !state->initialized || !client_pub || !cookie_mac) return false;

    u32 cur_bucket = (u32)(now_s >= 0.0 ? (u64)now_s : 0ULL);
    if (cookie_ts_bucket > cur_bucket + 1U) return false;
    f64 eff_max_age = max_age_s > 0.0 ? max_age_s : 10.0;
    u32 max_buckets = (u32)(eff_max_age + 1.0);
    if (cur_bucket > cookie_ts_bucket && (cur_bucket - cookie_ts_bucket) > max_buckets) {
        return false;
    }

    u8 expected[YNET_CRYPTO_COOKIE_MAC_SIZE];
    if (!ynet_cookie_compute(state->current_secret, transport_peer_tag, client_salt, server_salt, client_pub, cookie_ts_bucket, expected)) {
        return false;
    }
    b8 ok = ynet_crypto_verify16(expected, cookie_mac);
    if (!ok) {
        if (ynet_cookie_compute(state->previous_secret, transport_peer_tag, client_salt, server_salt, client_pub, cookie_ts_bucket, expected)) {
            ok = ynet_crypto_verify16(expected, cookie_mac);
        }
    }
    crypto_wipe(expected, sizeof(expected));
    return ok;
}

#endif  // !YNET_DISABLED
