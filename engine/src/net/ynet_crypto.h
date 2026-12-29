#pragma once

#include "defines.h"

#if defined(YPLATFORM_NONE) && !defined(YNET_DISABLED)
#define YNET_DISABLED 1
#endif

#define YNET_CRYPTO_KEY_SIZE 32U
#define YNET_CRYPTO_NONCE_SIZE 12U
#define YNET_CRYPTO_NONCE_PREFIX_SIZE 4U
#define YNET_CRYPTO_TAG_SIZE 16U
#define YNET_CRYPTO_PUBLIC_KEY_SIZE 32U
#define YNET_CRYPTO_SECRET_KEY_SIZE 32U
#define YNET_CRYPTO_COOKIE_MAC_SIZE 16U
#define YNET_CRYPTO_COOKIE_SECRET_SIZE 32U
#define YNET_CRYPTO_REPLAY_WINDOW_SIZE 64U

/** @brief Optional deterministic entropy callback strictly for unit tests. */
typedef b8 (*YNET_CRYPTO_ENTROPY_FN)(void* user_data, u8* out_buf, u32 size);

/** @brief Directional ChaCha20-Poly1305 session keys and 32-bit nonce prefixes. */
typedef struct YNET_SESSION_KEYS {
    u8 tx_key[YNET_CRYPTO_KEY_SIZE];
    u8 rx_key[YNET_CRYPTO_KEY_SIZE];
    u8 tx_nonce_prefix[YNET_CRYPTO_NONCE_PREFIX_SIZE];
    u8 rx_nonce_prefix[YNET_CRYPTO_NONCE_PREFIX_SIZE];
} YNET_SESSION_KEYS;

/** @brief 64-bit sliding anti-replay window for AEAD packet nonces. */
typedef struct YNET_REPLAY_WINDOW {
    u64 max_nonce;
    u64 bitmap;
    b8 initialized;
} YNET_REPLAY_WINDOW;

/** @brief Rotating server secrets for stateless anti-spoof handshake cookies. */
typedef struct YNET_COOKIE_SECRETS {
    u8 current_secret[YNET_CRYPTO_COOKIE_SECRET_SIZE];
    u8 previous_secret[YNET_CRYPTO_COOKIE_SECRET_SIZE];
    f64 last_rotate_s;
    f64 rotate_interval_s;
    b8 initialized;
} YNET_COOKIE_SECRETS;

/** @brief Returns true when ynet cryptography is compiled in (false under -Dnet=false / YPLATFORM_NONE). */
YAPI b8 ynet_crypto_is_available(void);

/** @brief Fills out_buf with cryptographically secure random bytes (or test entropy if installed). */
YAPI b8 ynet_crypto_random_bytes(u8* out_buf, u32 size);

/** @brief Installs or clears (NULL) a deterministic entropy hook strictly for unit testing. */
YAPI void ynet_crypto_set_test_entropy(YNET_CRYPTO_ENTROPY_FN fn, void* user_data);

/** @brief Securely wipes sensitive memory (prevents dead-store elimination). */
YAPI void ynet_crypto_wipe(void* data, u32 size);

/** @brief Constant-time equality checks. */
YAPI b8 ynet_crypto_verify16(const u8 a[16], const u8 b[16]);
YAPI b8 ynet_crypto_verify32(const u8 a[32], const u8 b[32]);

/** @brief Generates an ephemeral X25519 keypair. */
YAPI b8 ynet_crypto_x25519_keypair(u8 out_secret[YNET_CRYPTO_SECRET_KEY_SIZE], u8 out_public[YNET_CRYPTO_PUBLIC_KEY_SIZE]);

/** @brief Computes X25519 shared secret; rejects low-order points producing an all-zero secret. */
YAPI b8 ynet_crypto_x25519_shared(u8 out_shared[YNET_CRYPTO_KEY_SIZE], const u8 my_secret[YNET_CRYPTO_SECRET_KEY_SIZE], const u8 their_public[YNET_CRYPTO_PUBLIC_KEY_SIZE]);

/** @brief Computes keyed BLAKE2b hash (hash_size in [1, 64], key_size <= 64). */
YAPI b8 ynet_crypto_blake2b_keyed(u8* out_hash, u32 hash_size, const u8* key, u32 key_size, const u8* msg, u32 msg_size);

/** @brief Derives directional tx/rx AEAD keys and nonce prefixes from X25519 shared secret and handshake transcript. */
YAPI b8 ynet_crypto_derive_session_keys(
    const u8 shared_secret[YNET_CRYPTO_KEY_SIZE],
    const u8 client_pub[YNET_CRYPTO_PUBLIC_KEY_SIZE],
    const u8 server_pub[YNET_CRYPTO_PUBLIC_KEY_SIZE],
    const u8* psk,
    u32 psk_size,
    u64 client_salt,
    u64 server_salt,
    b8 is_server,
    YNET_SESSION_KEYS* out_keys);

/** @brief Constructs a 12-byte IETF ChaCha20-Poly1305 nonce from a 4-byte direction prefix and LE64 packet nonce. */
YAPI void ynet_crypto_make_nonce(const u8 prefix[YNET_CRYPTO_NONCE_PREFIX_SIZE], u64 packet_nonce, u8 out_nonce[YNET_CRYPTO_NONCE_SIZE]);

/** @brief Encrypts plaintext with IETF ChaCha20-Poly1305 AEAD, authenticating aad. Supports in-place encryption. */
YAPI b8 ynet_crypto_aead_encrypt(
    const u8 key[YNET_CRYPTO_KEY_SIZE],
    const u8 nonce[YNET_CRYPTO_NONCE_SIZE],
    const u8* aad,
    u32 aad_size,
    const u8* plaintext,
    u32 plaintext_size,
    u8* out_ciphertext,
    u8 out_tag[YNET_CRYPTO_TAG_SIZE]);

/** @brief Decrypts and authenticates ciphertext with IETF ChaCha20-Poly1305 AEAD. Zeroes out_plaintext on failure. */
YAPI b8 ynet_crypto_aead_decrypt(
    const u8 key[YNET_CRYPTO_KEY_SIZE],
    const u8 nonce[YNET_CRYPTO_NONCE_SIZE],
    const u8* aad,
    u32 aad_size,
    const u8* ciphertext,
    u32 ciphertext_size,
    const u8 tag[YNET_CRYPTO_TAG_SIZE],
    u8* out_plaintext);

/** @brief Resets a 64-bit sliding anti-replay window. */
YAPI void ynet_replay_window_reset(YNET_REPLAY_WINDOW* win);

/** @brief Checks without mutating state whether nonce is fresh (not duplicate and not too old). */
YAPI b8 ynet_replay_window_check(const YNET_REPLAY_WINDOW* win, u64 nonce);

/** @brief Marks nonce as accepted. Call ONLY after AEAD decryption/authentication succeeds. */
YAPI void ynet_replay_window_accept(YNET_REPLAY_WINDOW* win, u64 nonce);

/** @brief Initializes rotating server cookie secrets using CSPRNG. */
YAPI b8 ynet_cookie_secrets_init(YNET_COOKIE_SECRETS* state, f64 now_s, f64 rotate_interval_s);

/** @brief Rotates cookie secret if rotate_interval_s has elapsed since last rotation. */
YAPI b8 ynet_cookie_secrets_maybe_rotate(YNET_COOKIE_SECRETS* state, f64 now_s);

/** @brief Securely wipes cookie secrets. */
YAPI void ynet_cookie_secrets_wipe(YNET_COOKIE_SECRETS* state);

/** @brief Computes a 16-byte stateless anti-spoof cookie MAC using keyed BLAKE2b. */
YAPI b8 ynet_cookie_compute(
    const u8 secret[YNET_CRYPTO_COOKIE_SECRET_SIZE],
    u64 transport_peer_tag,
    u64 client_salt,
    u64 server_salt,
    const u8 client_pub[YNET_CRYPTO_PUBLIC_KEY_SIZE],
    u32 timestamp_bucket,
    u8 out_mac[YNET_CRYPTO_COOKIE_MAC_SIZE]);

/** @brief Verifies a cookie MAC against current or previous secret and checks age <= max_age_s. */
YAPI b8 ynet_cookie_verify(
    const YNET_COOKIE_SECRETS* state,
    f64 now_s,
    f64 max_age_s,
    u64 transport_peer_tag,
    u64 client_salt,
    u64 server_salt,
    const u8 client_pub[YNET_CRYPTO_PUBLIC_KEY_SIZE],
    u32 cookie_ts_bucket,
    const u8 cookie_mac[YNET_CRYPTO_COOKIE_MAC_SIZE]);
