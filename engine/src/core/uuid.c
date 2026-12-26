#if defined(_WIN32)
#define _CRT_RAND_S  // rand_s, before any header
#endif

#include "uuid.h"

#include "core/logger.h"

#include <stdlib.h>

#if YPLATFORM_APPLE
#include <sys/random.h>
#elif !YPLATFORM_WINDOWS && !YPLATFORM_ANDROID
#include <unistd.h>
#endif

// IDs are saved in files and shared between computers, so they need the system's random numbers: those of a
// generator that begins with the time would repeat.
static b8 random_bytes(void* out, u32 size) {
#if YPLATFORM_WINDOWS
    for (u32 i = 0; i < size; ++i) {
        unsigned int value;
        if (rand_s(&value) != 0) return false;
        ((u8*)out)[i] = (u8)value;
    }
    return true;
#elif YPLATFORM_ANDROID
    arc4random_buf(out, size);
    return true;
#else
    return getentropy(out, size) == 0;
#endif
}

ASSET_ID asset_id_generate(void) {
    ASSET_ID id;
    if (!random_bytes(&id, sizeof(id))) {
        PRINT_ERROR("The system has no random numbers for a new ID.");
        return ASSET_ID_NONE;
    }
    id.hi = (id.hi & ~0xF000ULL) | 0x4000ULL;                          // Version 4: random
    id.lo = (id.lo & 0x3FFFFFFFFFFFFFFFULL) | 0x8000000000000000ULL;  // The usual variant
    return id;
}

uuid uuid_generate(void) {
    uuid text;
    asset_id_to_string(asset_id_generate(), text.value);
    return text;
}

static b8 is_dash_position(u32 i) {
    return i == 8 || i == 13 || i == 18 || i == 23;
}

b8 asset_id_from_string(const char* text, ASSET_ID* out_id) {
    *out_id = ASSET_ID_NONE;
    if (!text) return false;

    u64 halves[2] = {0, 0};
    u32 digit_count = 0;
    for (u32 i = 0; i < UUID_TEXT_SIZE - 1; ++i) {
        const char c = text[i];  // A text that ends early fails here, as its end is no digit.
        if (is_dash_position(i)) {
            if (c != '-') return false;
            continue;
        }
        u64 digit;
        if (c >= '0' && c <= '9') {
            digit = c - '0';
        } else if (c >= 'a' && c <= 'f') {
            digit = c - 'a' + 10;
        } else if (c >= 'A' && c <= 'F') {
            digit = c - 'A' + 10;
        } else {
            return false;
        }
        u64* half = &halves[digit_count++ / 16];
        *half = (*half << 4) | digit;
    }
    if (text[UUID_TEXT_SIZE - 1] != 0) return false;

    out_id->hi = halves[0];
    out_id->lo = halves[1];
    return true;
}

void asset_id_to_string(ASSET_ID id, char out_text[UUID_TEXT_SIZE]) {
    u32 digit_count = 0;
    for (u32 i = 0; i < UUID_TEXT_SIZE - 1; ++i) {
        if (is_dash_position(i)) {
            out_text[i] = '-';
            continue;
        }
        const u64 half = digit_count < 16 ? id.hi : id.lo;
        out_text[i] = "0123456789abcdef"[(half >> (60 - 4 * (digit_count % 16))) & 15];
        ++digit_count;
    }
    out_text[UUID_TEXT_SIZE - 1] = 0;
}

u64 asset_id_hash(ASSET_ID id) {
    // The end of splitmix64, so that IDs written by hand spread as well as random ones.
    u64 hash = id.hi * 0x9E3779B97F4A7C15ULL ^ id.lo;
    hash = (hash ^ (hash >> 30)) * 0xBF58476D1CE4E5B9ULL;
    hash = (hash ^ (hash >> 27)) * 0x94D049BB133111EBULL;
    return hash ^ (hash >> 31);
}

ASSET_ID asset_id_from_text(ASSET_ID base, const char* text) {
    u64 lo = asset_id_hash(base) ^ 0xCBF29CE484222325ULL, hi = base.lo + 0x84222325CBF29CE4ULL;
    for (; *text; ++text) {
        lo = (lo ^ (u8)*text) * 0x100000001B3ULL;
        hi = (hi + (u8)*text + 1) * 0x9E3779B97F4A7C15ULL;
        hi ^= hi >> 32;
    }
    const u64 high = asset_id_hash((ASSET_ID){.lo = lo, .hi = hi}), low = asset_id_hash((ASSET_ID){.lo = hi, .hi = lo + 1});
    return (ASSET_ID){.hi = (high & ~0xF000ULL) | 0x8000ULL, .lo = (low & ~(3ULL << 62)) | (2ULL << 62)};
}

i32 asset_id_compare(ASSET_ID a, ASSET_ID b) {
    if (a.hi != b.hi) return a.hi < b.hi ? -1 : 1;
    if (a.lo != b.lo) return a.lo < b.lo ? -1 : 1;
    return 0;
}
