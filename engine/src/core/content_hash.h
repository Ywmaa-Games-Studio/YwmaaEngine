#pragma once
#include "defines.h"

// Tells contents apart, for caches: what is the same has the same hash, and two different ones never have in practice.
// Not for secrets. The numbers are the same on every platform, and may be kept in files.

typedef struct CONTENT_HASH {
    u64 lo, hi;
} CONTENT_HASH;

/** @brief What to begin with. */
YAPI CONTENT_HASH content_hash_start(void);

/** @brief The hash with more behind it. Where one part ends counts too: "ab" and "c" isn't the same as "a" and "bc". */
YAPI CONTENT_HASH content_hash_add(CONTENT_HASH hash, const void* data, u64 size);

YAPI b8 content_hash_same(CONTENT_HASH a, CONTENT_HASH b);
