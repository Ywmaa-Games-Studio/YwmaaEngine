#include "content_hash.h"

#include <string.h>

static u64 mix(u64 value) {
    value = (value ^ (value >> 32)) * 0xd6e8feb86659fd93ULL;
    value = (value ^ (value >> 32)) * 0xd6e8feb86659fd93ULL;
    return value ^ (value >> 32);
}

CONTENT_HASH content_hash_start(void) {
    return (CONTENT_HASH){0xcbf29ce484222325ULL, 0x84222325cbf29ce4ULL};
}

// Two different ones at once, 8 bytes at a time.
CONTENT_HASH content_hash_add(CONTENT_HASH hash, const void* data, u64 size) {
    const u8* bytes = data;
    for (u64 i = 0; i < size; i += 8) {
        u64 word = 0;
        memcpy(&word, bytes + i, size - i < 8 ? size - i : 8);
        hash.lo = (hash.lo ^ word) * 0x100000001b3ULL;
        hash.lo ^= hash.lo >> 29;
        hash.hi = (hash.hi + word) * 0x9e3779b97f4a7c15ULL;
        hash.hi ^= hash.hi >> 32;
    }
    hash.lo ^= size;
    return (CONTENT_HASH){mix(hash.lo), mix(hash.hi + hash.lo)};
}

b8 content_hash_same(CONTENT_HASH a, CONTENT_HASH b) {
    return a.lo == b.lo && a.hi == b.hi;
}
