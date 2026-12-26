#pragma once

#include "defines.h"

// The length of a UUID as text, with its end: "6f1e2c4a-9b3d-4e7f-8a1c-2d5e6f7a8b9c".
#define UUID_TEXT_SIZE 37

/**
 * @brief A universally unique identifier (UUID) as text.
 */
typedef struct uuid {
    char value[UUID_TEXT_SIZE];
} uuid;

/**
 * @brief Which asset something is. It stays the same when the file is moved or renamed. A UUID in 16 bytes.
 */
typedef struct ASSET_ID {
    u64 lo;  // The last 16 digits.
    u64 hi;  // The first 16 digits.
} ASSET_ID;

// No asset. Also what a zeroed struct has.
#define ASSET_ID_NONE ((ASSET_ID){0, 0})

/**
 * @brief Generates a universally unique identifier (UUID).
 *
 * @return a newly-generated UUID, all zeros if the system has no random numbers.
 */
YAPI uuid uuid_generate(void);

/** @brief A new ID (UUID version 4) from the system's random numbers. ASSET_ID_NONE, with an error in the log, if it has none. */
YAPI ASSET_ID asset_id_generate(void);

/**
 * @brief Reads an ID. The text has to be a whole UUID with its dashes and nothing else, in upper or lower case.
 * @returns False, and ASSET_ID_NONE, if it isn't. The UUID with only zeros is valid text, for ASSET_ID_NONE.
 */
YAPI b8 asset_id_from_string(const char* text, ASSET_ID* out_id);

/** @brief Writes an ID as a UUID in lower case. */
YAPI void asset_id_to_string(ASSET_ID id, char out_text[UUID_TEXT_SIZE]);

/**
 * @brief The same ID each time for something that has none of its own: a file, or a part of one. As UUID it is of version 8.
 * @param base What it is a part of, or ASSET_ID_NONE.
 */
YAPI ASSET_ID asset_id_from_text(ASSET_ID base, const char* text);

/** @brief A number for hash tables. */
YAPI u64 asset_id_hash(ASSET_ID id);

/** @brief Below 0, 0 or above 0, in the same order as their texts. */
YAPI i32 asset_id_compare(ASSET_ID a, ASSET_ID b);

YINLINE b8 asset_id_equal(ASSET_ID a, ASSET_ID b) {
    return a.lo == b.lo && a.hi == b.hi;
}

/** @brief Whether it is any but ASSET_ID_NONE. Doesn't look whether there is such an asset. */
YINLINE b8 asset_id_is_valid(ASSET_ID id) {
    return id.lo != 0 || id.hi != 0;
}
