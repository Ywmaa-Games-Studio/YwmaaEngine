#include "apk_sign_tests.h"
#include "../expect.h"
#include "../test_manager.h"

#include <core/ymemory.h>
#include <io/filesystem.h>
#include <tools/apk_sign.h>

#include <stdio.h>
#include <string.h>

#define APK_TEST_DIR ".zig-cache/apk_sign_test"

static void hex_bytes(const u8* in, u32 len, char* out) {
    static const char* const h = "0123456789abcdef";
    for (u32 i = 0; i < len; ++i) {
        out[i * 2] = h[(in[i] >> 4) & 0xF];
        out[i * 2 + 1] = h[in[i] & 0xF];
    }
    out[len * 2] = 0;
}

static u8 sha256_and_ecdsa_p256_vectors(void) {
    // NIST FIPS 180-4 vectors: "" and "abc".
    u8 digest[32];
    char hex[65];
    apk_sha256("", 0, digest);
    hex_bytes(digest, 32, hex);
    expect_to_be_true(strcmp(hex, "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855") == 0);

    apk_sha256("abc", 3, digest);
    hex_bytes(digest, 32, hex);
    expect_to_be_true(strcmp(hex, "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad") == 0);

    // ECDSA P-256 sign/verify + tamper detection.
    u8 priv[32];
    apk_sha256("ywmaa-unit-test-private-key", 27, priv);
    priv[0] |= 1;
    priv[31] |= 1;

    u8 spki[91];
    expect_to_be_true(apk_ecdsa_p256_public_key(priv, spki));

    u8 msg_hash[32];
    apk_sha256("hello apk v2", 12, msg_hash);

    u8 sig[80];
    u32 sig_len = 0;
    expect_to_be_true(apk_ecdsa_p256_sign_der(priv, msg_hash, sig, &sig_len));
    expect_to_be_true(sig_len >= 8 && sig_len <= 72);
    expect_to_be_true(apk_ecdsa_p256_verify_der(spki, msg_hash, sig, sig_len));

    // Deterministic RFC 6979: signing again gives identical bytes.
    u8 sig2[80];
    u32 sig2_len = 0;
    expect_to_be_true(apk_ecdsa_p256_sign_der(priv, msg_hash, sig2, &sig2_len));
    expect_to_be_true(sig2_len == sig_len && memcmp(sig, sig2, sig_len) == 0);

    // Tampered message hash fails verify.
    msg_hash[0] ^= 0x01;
    expect_to_be_false(apk_ecdsa_p256_verify_der(spki, msg_hash, sig, sig_len));
    msg_hash[0] ^= 0x01;

    // Tampered signature fails verify.
    sig[sig_len - 1] ^= 0x01;
    expect_to_be_false(apk_ecdsa_p256_verify_der(spki, msg_hash, sig, sig_len));
    return true;
}

static void wr16(u8* p, u16 v) { p[0] = (u8)v; p[1] = (u8)(v >> 8); }
static void wr32(u8* p, u32 v) { p[0] = (u8)v; p[1] = (u8)(v >> 8); p[2] = (u8)(v >> 16); p[3] = (u8)(v >> 24); }

static u32 build_test_axml(b8 is_utf8, u8 out[512]) {
    const char* strs[3] = {"com.ywmaa.template", "YwmaaGame", "keep_me"};
    u8 str_data[256];
    u32 offsets[3];
    u32 pos = 0;
    for (u32 i = 0; i < 3; ++i) {
        offsets[i] = pos;
        const u32 len = (u32)strlen(strs[i]);
        if (is_utf8) {
            str_data[pos++] = (u8)len;
            str_data[pos++] = (u8)len;
            memcpy(str_data + pos, strs[i], len);
            pos += len;
            str_data[pos++] = 0;
        } else {
            wr16(str_data + pos, (u16)len);
            pos += 2;
            for (u32 c = 0; c < len; ++c) {
                wr16(str_data + pos, (u16)strs[i][c]);
                pos += 2;
            }
            wr16(str_data + pos, 0);
            pos += 2;
        }
    }
    while (pos & 3u) str_data[pos++] = 0;

    const u32 strings_start = 28u + 12u;
    const u32 sp_size = strings_start + pos;
    const u32 tail_size = 8u;
    const u32 total = 8u + sp_size + tail_size;

    memset(out, 0, total);
    wr16(out, 0x0003u); wr16(out + 2, 8u); wr32(out + 4, total);
    wr16(out + 8, 0x0001u); wr16(out + 10, 28u); wr32(out + 12, sp_size);
    wr32(out + 16, 3u); wr32(out + 20, 0u); wr32(out + 24, is_utf8 ? (1u << 8) : 0u);
    wr32(out + 28, strings_start); wr32(out + 32, 0u);
    for (u32 i = 0; i < 3; ++i) wr32(out + 36 + i * 4, offsets[i]);
    memcpy(out + 8 + strings_start, str_data, pos);
    wr16(out + 8 + sp_size, 0x0180u); wr16(out + 10 + sp_size, 8u); wr32(out + 12 + sp_size, 8u);
    return total;
}

static u8 axml_string_pool_patch_utf8_and_utf16(void) {
    const char* olds[2] = {"com.ywmaa.template", "YwmaaGame"};
    const char* news[2] = {"com.studio.supergame", "Super Game"};

    for (u32 mode = 0; mode < 2; ++mode) {
        const b8 is_utf8 = (mode == 1);
        u8 axml[512];
        const u32 axml_size = build_test_axml(is_utf8, axml);
        u8* patched = 0;
        u64 patched_size = 0;
        expect_to_be_true(apk_axml_patch_strings(axml, axml_size, olds, news, 2, &patched, &patched_size));
        expect_to_be_true(patched != 0 && patched_size > 36u);

        // Patching back restores exact original bytes!
        u8* restored = 0;
        u64 restored_size = 0;
        expect_to_be_true(apk_axml_patch_strings(patched, patched_size, news, olds, 2, &restored, &restored_size));
        expect_to_be_true(restored_size == axml_size && memcmp(restored, axml, axml_size) == 0);
        yfree(restored);
        yfree(patched);
    }
    return true;
}

static u8 zip_repackage_sign_verify_and_tamper(void) {
    filesystem_create_parent_folders(APK_TEST_DIR "/x");
    const char* manifest_path = APK_TEST_DIR "/AndroidManifest.xml";
    const char* old_sig_path = APK_TEST_DIR "/CERT.RSA";
    const char* old_asset_path = APK_TEST_DIR "/old_asset.txt";
    const char* pak_path = APK_TEST_DIR "/game.ypak";
    const char* so_path = APK_TEST_DIR "/libgame.so";
    const char* icon_path = APK_TEST_DIR "/icon.png";
    const char* tpl_apk = APK_TEST_DIR "/template.apk";
    const char* out_apk = APK_TEST_DIR "/signed.apk";
    const char* key_path = APK_TEST_DIR "/debug.key";
    const char* extract_dir = APK_TEST_DIR "/extracted";

    u8 axml[512];
    const u32 axml_size = build_test_axml(false, axml);
    expect_to_be_true(filesystem_write_file(manifest_path, axml, axml_size));
    expect_to_be_true(filesystem_write_file(old_sig_path, "stale-cert", 10));
    expect_to_be_true(filesystem_write_file(old_asset_path, "remove-me", 9));
    expect_to_be_true(filesystem_write_file(pak_path, "YPAK_PAYLOAD_1234567890", 23));
    expect_to_be_true(filesystem_write_file(so_path, "\x7f""ELF_FAKE_SO_BYTES", 18));
    expect_to_be_true(filesystem_write_file(icon_path, "PNG_ICON_DATA", 13));

    const YZIP_INPUT_FILE tpl_files[] = {
        {manifest_path, "AndroidManifest.xml", 4},
        {old_sig_path, "META-INF/CERT.RSA", 0},
        {old_asset_path, "assets/stale.txt", 0},
        {icon_path, "res/mipmap-mdpi-v4/ic_launcher.png", 4},
    };
    char err[256] = {0};
    expect_to_be_true(yzip_write_stored(tpl_apk, tpl_files, 4, err, sizeof(err)));

    const APK_EXTRA_LIB extra_lib = {.source_path = so_path, .entry_name = "libgem_run.so"};
    const APK_SIGN_CONFIG cfg = {
        .key_file_path = key_path,
        .key_seed = "test-seed",
        .cert_cn = "Ywmaa Test",
        .package_name = "com.test.gemrun",
        .app_label = "Gem Run",
        .icon_png_path = icon_path,
        .pak_path = pak_path,
        .strip_template_assets = true,
        .extra_lib_abi = "arm64-v8a",
        .extra_libs = &extra_lib,
        .extra_lib_count = 1,
    };
    expect_to_be_true(apk_repackage_and_sign(tpl_apk, out_apk, &cfg, err, sizeof(err)));

    // Verify APK v2 signature.
    APK_VERIFY_RESULT vr = {0};
    expect_to_be_true(apk_v2_verify_file(out_apk, &vr));
    expect_to_be_true(vr.ok && vr.has_sig_block && vr.digest_ok && vr.signature_ok && vr.cert_size > 100);

    // Check stale entries stripped & new entries present.
    void* entry = 0;
    u64 esize = 0;
    expect_to_be_false(yzip_read_entry(out_apk, "META-INF/CERT.RSA", &entry, &esize));
    expect_to_be_false(yzip_read_entry(out_apk, "assets/stale.txt", &entry, &esize));
    expect_to_be_true(yzip_read_entry(out_apk, "assets/game.ypak", &entry, &esize));
    expect_to_be_true(esize == 23 && memcmp(entry, "YPAK_PAYLOAD_1234567890", 23) == 0);
    yfree(entry);
    expect_to_be_true(yzip_read_entry(out_apk, "lib/arm64-v8a/libgem_run.so", &entry, &esize));
    expect_to_be_true(esize == 18);
    yfree(entry);

    // Extract ZIP round-trip check.
    expect_to_be_true(yzip_extract_to_dir(out_apk, extract_dir, err, sizeof(err)));
    expect_to_be_true(filesystem_exists(APK_TEST_DIR "/extracted/assets/game.ypak"));

    // 1-byte tamper in entry data must fail APK v2 verify!
    u64 apk_size = 0;
    u8* apk_bytes = filesystem_read_file(out_apk, &apk_size);
    expect_to_be_true(apk_bytes && apk_size > 4096);
    apk_bytes[64] ^= 0xFFu;
    const char* tampered = APK_TEST_DIR "/tampered.apk";
    expect_to_be_true(filesystem_write_file(tampered, apk_bytes, apk_size));
    yfree(apk_bytes);
    APK_VERIFY_RESULT tvr = {0};
    expect_to_be_false(apk_v2_verify_file(tampered, &tvr));
    expect_to_be_true(tvr.has_sig_block);
    expect_to_be_false(tvr.digest_ok);
    return true;
}

void apk_sign_register_tests(void) {
    test_manager_register_test(sha256_and_ecdsa_p256_vectors, "apk_sign: SHA-256 NIST vectors and RFC 6979 ECDSA P-256");
    test_manager_register_test(axml_string_pool_patch_utf8_and_utf16, "apk_sign: Android binary XML string pool patcher (UTF-8 & UTF-16LE)");
    test_manager_register_test(zip_repackage_sign_verify_and_tamper, "apk_sign: ZIP repackage, APK v2 sign/verify, and tamper detection");
}
