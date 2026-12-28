#pragma once

#include "defines.h"

/**
 * Pure-C ZIP archive utilities, Android binary XML (AXML) string-pool patcher,
 * and APK Signature Scheme v2 signer/verifier (SHA-256 + NIST P-256 ECDSA + X.509 v3 DER).
 * Zero external tools required (no JDK, jarsigner, apksigner, zip, or Android SDK).
 */

typedef struct APK_EXTRA_LIB {
    const char* source_path;  // OS path to .so file on disk.
    const char* entry_name;   // Optional filename override (defaults to basename of source_path).
} APK_EXTRA_LIB;

typedef struct APK_SIGN_CONFIG {
    /** @brief Optional path to a raw 32-byte P-256 private key file (created on first use if missing). */
    const char* key_file_path;
    /** @brief Deterministic seed used if key_file_path is NULL/empty (e.g. project UUID string). */
    const char* key_seed;
    /** @brief Certificate Common Name (CN). Defaults to "YwmaaEngine". */
    const char* cert_cn;
    /** @brief Optional Android package/applicationId replacement in AndroidManifest.xml. */
    const char* package_name;
    /** @brief Optional Android app label replacement in AndroidManifest.xml. */
    const char* app_label;
    /** @brief Optional PNG file replacing res/mipmap launcher icon entries. */
    const char* icon_png_path;
    /** @brief Optional game.ypak file injected as assets/game.ypak (Stored, 4-byte aligned). */
    const char* pak_path;
    /** @brief Strip existing entries under assets/ from template APK before injecting pak_path. */
    b8 strip_template_assets;
    /** @brief Optional ABI name for extra_libs (defaults to "arm64-v8a"). */
    const char* extra_lib_abi;
    const APK_EXTRA_LIB* extra_libs;
    u32 extra_lib_count;
} APK_SIGN_CONFIG;

typedef struct APK_VERIFY_RESULT {
    b8 ok;
    b8 has_sig_block;
    b8 digest_ok;
    b8 signature_ok;
    u32 algorithm_id;
    u32 cert_size;
    char message[256];
} APK_VERIFY_RESULT;

typedef struct YZIP_INPUT_FILE {
    const char* source_path;  // OS path to file on disk.
    const char* entry_name;   // Archive path with forward slashes (e.g. "index.html").
    u32 align;                // 0/1 = unaligned, 4 or 16384 for APK alignment.
} YZIP_INPUT_FILE;

//START Pure-C Crypto (SHA-256 & NIST P-256 ECDSA)
YAPI void apk_sha256(const void* data, u64 size, u8 out_digest[32]);
YAPI b8 apk_ecdsa_p256_public_key(const u8 priv_key[32], u8 out_spki_der[91]);
YAPI b8 apk_ecdsa_p256_sign_der(const u8 priv_key[32], const u8 digest[32], u8 out_der[80], u32* out_der_len);
YAPI b8 apk_ecdsa_p256_verify_der(const u8 spki_der[91], const u8 digest[32], const u8* sig_der, u32 sig_der_len);
//END Pure-C Crypto

//START Pure-C ZIP Utilities
YAPI b8 yzip_write_stored(const char* output_path, const YZIP_INPUT_FILE* files, u32 file_count, char* out_error, u64 error_size);
YAPI b8 yzip_extract_to_dir(const char* zip_path, const char* out_dir, char* out_error, u64 error_size);
YAPI b8 yzip_read_entry(const char* zip_path, const char* entry_name, void** out_bytes, u64* out_size);
//END Pure-C ZIP Utilities

//START Android Binary XML (AXML) Patcher
/**
 * @brief Patches exact string matches inside the RES_STRING_POOL_TYPE chunk of an Android binary XML buffer.
 *        Supports both UTF-8 and UTF-16LE string pools. Caller frees `*out_data` with `yfree`.
 */
YAPI b8 apk_axml_patch_strings(
    const u8* in_data,
    u64 in_size,
    const char* const* old_strings,
    const char* const* new_strings,
    u32 pair_count,
    u8** out_data,
    u64* out_size);
//END Android Binary XML Patcher

//START APK Signature Scheme v2
/** @brief Repackages a template APK (patching manifest/icon, injecting game.ypak & .so libs) and signs it with APK v2. */
YAPI b8 apk_repackage_and_sign(
    const char* template_apk_path,
    const char* output_apk_path,
    const APK_SIGN_CONFIG* config,
    char* out_error,
    u64 error_size);

/** @brief Signs an existing APK/ZIP file in-place (or to output_apk_path) with APK Signature Scheme v2. */
YAPI b8 apk_v2_sign_file(
    const char* input_apk_path,
    const char* output_apk_path,
    const APK_SIGN_CONFIG* config,
    char* out_error,
    u64 error_size);

/** @brief Verifies an APK's v2 Signing Block, 1 MiB chunked SHA-256 digests, and ECDSA P-256 signature. */
YAPI b8 apk_v2_verify_file(const char* apk_path, APK_VERIFY_RESULT* out_result);
//END APK Signature Scheme v2
