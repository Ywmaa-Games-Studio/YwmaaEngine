#include "../expect.h"
#include "../test_manager.h"

#include <net/ynet_crypto.h>

#include <string.h>

#ifndef YNET_DISABLED

typedef struct TEST_ENTROPY_STATE {
    u64 state;
} TEST_ENTROPY_STATE;

static b8 deterministic_entropy_cb(void* user_data, u8* out_buf, u32 size) {
    TEST_ENTROPY_STATE* s = (TEST_ENTROPY_STATE*)user_data;
    for (u32 i = 0; i < size; ++i) {
        s->state += 0x9E3779B97F4A7C15ULL;
        u64 z = s->state;
        z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ULL;
        z = (z ^ (z >> 27)) * 0x94D049BB133111EBULL;
        out_buf[i] = (u8)((z ^ (z >> 31)) & 0xFFU);
    }
    return true;
}

static u8 should_provide_csprng_and_test_entropy_hook(void) {
    expect_to_be_true(ynet_crypto_is_available());

    u8 a[32] = {0};
    u8 b[32] = {0};
    expect_to_be_true(ynet_crypto_random_bytes(a, sizeof(a)));
    expect_to_be_true(ynet_crypto_random_bytes(b, sizeof(b)));
    expect_to_be_false(ynet_crypto_verify32(a, b));

    TEST_ENTROPY_STATE s1 = {.state = 0x12345678ULL};
    TEST_ENTROPY_STATE s2 = {.state = 0x12345678ULL};
    u8 d1[32] = {0}, d2[32] = {0};
    ynet_crypto_set_test_entropy(deterministic_entropy_cb, &s1);
    expect_to_be_true(ynet_crypto_random_bytes(d1, sizeof(d1)));
    ynet_crypto_set_test_entropy(deterministic_entropy_cb, &s2);
    expect_to_be_true(ynet_crypto_random_bytes(d2, sizeof(d2)));
    ynet_crypto_set_test_entropy(0, 0);

    expect_to_be_true(ynet_crypto_verify32(d1, d2));

    // Ensure wipe clears sensitive buffer.
    ynet_crypto_wipe(d1, sizeof(d1));
    u8 zeroes[32] = {0};
    expect_to_be_true(ynet_crypto_verify32(d1, zeroes));
    return true;
}

static u8 should_perform_x25519_and_directional_kdf(void) {
    u8 c_sk[32], c_pk[32], s_sk[32], s_pk[32];
    expect_to_be_true(ynet_crypto_x25519_keypair(c_sk, c_pk));
    expect_to_be_true(ynet_crypto_x25519_keypair(s_sk, s_pk));

    u8 c_shared[32], s_shared[32];
    expect_to_be_true(ynet_crypto_x25519_shared(c_shared, c_sk, s_pk));
    expect_to_be_true(ynet_crypto_x25519_shared(s_shared, s_sk, c_pk));
    expect_to_be_true(ynet_crypto_verify32(c_shared, s_shared));

    // Low-order all-zero public key must be rejected.
    u8 zero_pk[32] = {0};
    u8 bad_shared[32] = {0};
    expect_to_be_false(ynet_crypto_x25519_shared(bad_shared, c_sk, zero_pk));

    const u8 psk[] = "secret-game-psk";
    const u8 wrong_psk[] = "wrong-game-psk!";
    YNET_SESSION_KEYS ck, sk, wk;
    expect_to_be_true(ynet_crypto_derive_session_keys(c_shared, c_pk, s_pk, psk, sizeof(psk) - 1U, 111ULL, 222ULL, false, &ck));
    expect_to_be_true(ynet_crypto_derive_session_keys(s_shared, c_pk, s_pk, psk, sizeof(psk) - 1U, 111ULL, 222ULL, true, &sk));
    expect_to_be_true(ynet_crypto_derive_session_keys(s_shared, c_pk, s_pk, wrong_psk, sizeof(wrong_psk) - 1U, 111ULL, 222ULL, true, &wk));

    expect_to_be_true(ynet_crypto_verify32(ck.tx_key, sk.rx_key));
    expect_to_be_true(ynet_crypto_verify32(ck.rx_key, sk.tx_key));
    expect_to_be_false(ynet_crypto_verify32(ck.tx_key, ck.rx_key));
    expect_should_be(0, (i64)memcmp(ck.tx_nonce_prefix, sk.rx_nonce_prefix, 4));
    expect_should_be(0, (i64)memcmp(ck.rx_nonce_prefix, sk.tx_nonce_prefix, 4));
    expect_to_be_false(ynet_crypto_verify32(ck.tx_key, wk.rx_key));
    return true;
}

static u8 should_encrypt_decrypt_aead_and_reject_tampering(void) {
    u8 key[32];
    u8 prefix[4] = {0xAA, 0xBB, 0xCC, 0xDD};
    u8 nonce[12];
    expect_to_be_true(ynet_crypto_random_bytes(key, sizeof(key)));
    ynet_crypto_make_nonce(prefix, 42ULL, nonce);

    const u8 aad[] = "header-aad-16byt";
    // Test empty plaintext (0 bytes).
    u8 tag0[16] = {0};
    expect_to_be_true(ynet_crypto_aead_encrypt(key, nonce, aad, sizeof(aad) - 1U, 0, 0, 0, tag0));
    expect_to_be_true(ynet_crypto_aead_decrypt(key, nonce, aad, sizeof(aad) - 1U, 0, 0, tag0, 0));
    u8 bad_aad[16];
    memcpy(bad_aad, aad, 16);
    bad_aad[0] ^= 0x01U;
    expect_to_be_false(ynet_crypto_aead_decrypt(key, nonce, bad_aad, 16U, 0, 0, tag0, 0));

    // Test 1200-byte payload round-trip + in-place encrypt/decrypt.
    u8 pt[1200];
    u8 buf[1200];
    u8 out[1200];
    u8 tag[16];
    for (u32 i = 0; i < sizeof(pt); ++i) pt[i] = (u8)((i * 37U + 13U) & 0xFFU);
    memcpy(buf, pt, sizeof(pt));

    expect_to_be_true(ynet_crypto_aead_encrypt(key, nonce, aad, 16U, buf, sizeof(buf), buf, tag));
    expect_to_be_true(memcmp(buf, pt, sizeof(pt)) != 0);

    // Valid decrypt.
    expect_to_be_true(ynet_crypto_aead_decrypt(key, nonce, aad, 16U, buf, sizeof(buf), tag, out));
    expect_should_be(0, (i64)memcmp(out, pt, sizeof(pt)));

    // Tampered ciphertext -> rejected and out zeroed.
    u8 tampered[1200];
    memcpy(tampered, buf, sizeof(buf));
    tampered[500] ^= 0x80U;
    memset(out, 0xCC, sizeof(out));
    expect_to_be_false(ynet_crypto_aead_decrypt(key, nonce, aad, 16U, tampered, sizeof(tampered), tag, out));
    for (u32 i = 0; i < sizeof(out); ++i) expect_should_be(0, (i64)out[i]);

    // Tampered tag -> rejected.
    u8 bad_tag[16];
    memcpy(bad_tag, tag, 16);
    bad_tag[15] ^= 0x01U;
    expect_to_be_false(ynet_crypto_aead_decrypt(key, nonce, aad, 16U, buf, sizeof(buf), bad_tag, out));

    // Tampered AAD -> rejected.
    expect_to_be_false(ynet_crypto_aead_decrypt(key, nonce, bad_aad, 16U, buf, sizeof(buf), tag, out));

    // Wrong nonce -> rejected.
    u8 bad_nonce[12];
    ynet_crypto_make_nonce(prefix, 43ULL, bad_nonce);
    expect_to_be_false(ynet_crypto_aead_decrypt(key, bad_nonce, aad, 16U, buf, sizeof(buf), tag, out));

    // Wrong key -> rejected.
    u8 bad_key[32];
    memcpy(bad_key, key, 32);
    bad_key[0] ^= 0xFFU;
    expect_to_be_false(ynet_crypto_aead_decrypt(bad_key, nonce, aad, 16U, buf, sizeof(buf), tag, out));
    return true;
}

static u8 should_enforce_64bit_sliding_replay_window(void) {
    YNET_REPLAY_WINDOW win;
    ynet_replay_window_reset(&win);

    // check() must not mutate state.
    expect_to_be_true(ynet_replay_window_check(&win, 10));
    expect_to_be_true(ynet_replay_window_check(&win, 10));
    expect_to_be_false(win.initialized);

    ynet_replay_window_accept(&win, 10);
    expect_to_be_false(ynet_replay_window_check(&win, 10));

    // Out-of-order within window.
    expect_to_be_true(ynet_replay_window_check(&win, 5));
    ynet_replay_window_accept(&win, 5);
    expect_to_be_false(ynet_replay_window_check(&win, 5));
    expect_to_be_true(ynet_replay_window_check(&win, 0));

    // Advance to 100 -> boundary check: 100 - 63 = 37 (allowed), 100 - 64 = 36 (rejected).
    expect_to_be_true(ynet_replay_window_check(&win, 100));
    ynet_replay_window_accept(&win, 100);
    expect_to_be_true(ynet_replay_window_check(&win, 37));
    expect_to_be_false(ynet_replay_window_check(&win, 36));
    expect_to_be_false(ynet_replay_window_check(&win, 10));
    ynet_replay_window_accept(&win, 37);
    expect_to_be_false(ynet_replay_window_check(&win, 37));

    // Large forward jump > 64.
    expect_to_be_true(ynet_replay_window_check(&win, 500));
    ynet_replay_window_accept(&win, 500);
    expect_to_be_false(ynet_replay_window_check(&win, 500));
    expect_to_be_false(ynet_replay_window_check(&win, 436));
    expect_to_be_true(ynet_replay_window_check(&win, 437));
    expect_to_be_false(ynet_replay_window_check(&win, 100));
    return true;
}

static u8 should_validate_rotate_and_expire_stateless_cookies(void) {
    YNET_COOKIE_SECRETS secrets;
    expect_to_be_true(ynet_cookie_secrets_init(&secrets, 100.0, 30.0));

    u8 c_pub[32];
    expect_to_be_true(ynet_crypto_random_bytes(c_pub, sizeof(c_pub)));
    u64 peer_tag = 0x0000000100000007ULL;
    u64 c_salt = 0x1122334455667788ULL;
    u64 s_salt = 0x8877665544332211ULL;
    u32 ts = 100U;
    u8 mac[16];
    expect_to_be_true(ynet_cookie_compute(secrets.current_secret, peer_tag, c_salt, s_salt, c_pub, ts, mac));

    // Valid cookie.
    expect_to_be_true(ynet_cookie_verify(&secrets, 105.0, 10.0, peer_tag, c_salt, s_salt, c_pub, ts, mac));
    // Tampered MAC / peer / salt / pub rejected.
    u8 bad_mac[16];
    memcpy(bad_mac, mac, 16);
    bad_mac[3] ^= 0x01U;
    expect_to_be_false(ynet_cookie_verify(&secrets, 105.0, 10.0, peer_tag, c_salt, s_salt, c_pub, ts, bad_mac));
    expect_to_be_false(ynet_cookie_verify(&secrets, 105.0, 10.0, peer_tag + 1ULL, c_salt, s_salt, c_pub, ts, mac));
    expect_to_be_false(ynet_cookie_verify(&secrets, 105.0, 10.0, peer_tag, c_salt + 1ULL, s_salt, c_pub, ts, mac));
    u8 bad_pub[32];
    memcpy(bad_pub, c_pub, 32);
    bad_pub[0] ^= 0x01U;
    expect_to_be_false(ynet_cookie_verify(&secrets, 105.0, 10.0, peer_tag, c_salt, s_salt, bad_pub, ts, mac));

    // Expired cookie rejected.
    expect_to_be_false(ynet_cookie_verify(&secrets, 120.0, 10.0, peer_tag, c_salt, s_salt, c_pub, ts, mac));

    // Secret rotation keeps previous_secret valid within max_age_s, then invalidates after double rotation.
    u8 mac2[16];
    expect_to_be_true(ynet_cookie_compute(secrets.current_secret, peer_tag, c_salt, s_salt, c_pub, 130U, mac2));
    expect_to_be_true(ynet_cookie_secrets_maybe_rotate(&secrets, 131.0));
    expect_to_be_true(ynet_cookie_verify(&secrets, 132.0, 10.0, peer_tag, c_salt, s_salt, c_pub, 130U, mac2));
    expect_to_be_true(ynet_cookie_secrets_maybe_rotate(&secrets, 165.0));
    expect_to_be_false(ynet_cookie_verify(&secrets, 166.0, 60.0, peer_tag, c_salt, s_salt, c_pub, 130U, mac2));

    ynet_cookie_secrets_wipe(&secrets);
    return true;
}

void ynet_crypto_register_tests(void) {
    test_manager_register_test(should_provide_csprng_and_test_entropy_hook, "Net: ynet_crypto CSPRNG and deterministic test entropy hook");
    test_manager_register_test(should_perform_x25519_and_directional_kdf, "Net: ynet_crypto X25519 key exchange and directional KDF");
    test_manager_register_test(should_encrypt_decrypt_aead_and_reject_tampering, "Net: ynet_crypto ChaCha20-Poly1305 AEAD and tamper rejection");
    test_manager_register_test(should_enforce_64bit_sliding_replay_window, "Net: ynet_crypto 64-bit sliding replay window");
    test_manager_register_test(should_validate_rotate_and_expire_stateless_cookies, "Net: ynet_crypto stateless cookie verify, rotation, and expiry");
}

#endif
