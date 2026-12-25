#pragma once

#include "core/uuid.h"
#include "defines.h"

/**
 * The text format of materials, scenes, prefabs, projects and .import files.
 *
 *     !version = 1
 *     id = "a1b2c3d4-e5f6-4789-9abc-def012345678"
 *     name = "Fox"
 *
 *     [ext_resource]
 *     1 = { id = "1b2c3d4e-5f60-4781-92a3-b4c5d6e7e8f9", path = "res://models/fox.glb" }
 *
 *     [entity id="e101" name="Player"]
 *     Mesh = { cast_shadow = false, mesh = @ext(1) }  # a comment
 *     Transform = { position = [0.0, 1.0, 0.0] }
 *
 * - Values are true, false, numbers, "text", [lists], { key = value } tables and @kind(name) references.
 * - Keys are letters, digits, '_', '-', '.' and ':'. Others are written in quotes. In @kind(name) there can be '/' too.
 * - The same data is always written as the same bytes: keys are sorted (id first, numbers by size), numbers have their
 *   shortest exact form, and lines end with "\n". Sections keep their order, with [ext_resource] and [sub_resource] first.
 * - What a program doesn't know stays in the document and is written again. Comments don't: they are lost when a program
 *   saves the file.
 *
 * A document owns everything in it, and is freed in one call. Texts given to it are copied.
 * One thread at a time may change a document. Several may read it.
 */

#define YTEXT_VERSION 1

typedef enum E_YTEXT_TYPE {
    YTEXT_TYPE_NONE,
    YTEXT_TYPE_BOOL,
    YTEXT_TYPE_INT,
    YTEXT_TYPE_FLOAT,
    YTEXT_TYPE_STRING,
    YTEXT_TYPE_ARRAY,
    YTEXT_TYPE_TABLE,
    YTEXT_TYPE_REFERENCE
} E_YTEXT_TYPE;

struct YTEXT_TABLE;

typedef struct YTEXT_VALUE {
    E_YTEXT_TYPE type;
    /** @brief Items of a list. */
    u32 count;
    /** @brief The number is above the largest i64, and `integer` has the bits of a u64. */
    b8 is_large;
    union {
        b8 boolean;
        i64 integer;
        f64 real;
        const char* string;
        struct YTEXT_VALUE* items;
        struct YTEXT_TABLE* table;
        /** @brief @kind(name) */
        struct {
            const char* kind;
            const char* name;
        } reference;
    };
} YTEXT_VALUE;

typedef struct YTEXT_ENTRY {
    const char* key;
    YTEXT_VALUE value;
} YTEXT_ENTRY;

/** @brief Always sorted by key. */
typedef struct YTEXT_TABLE {
    YTEXT_ENTRY* entries;
    u32 count;
    u32 capacity;
} YTEXT_TABLE;

typedef struct YTEXT_SECTION {
    const char* name;
    /** @brief What stands behind the name: [entity id="e101"]. */
    YTEXT_TABLE attributes;
    YTEXT_TABLE values;
    struct YTEXT_SECTION* next;
} YTEXT_SECTION;

typedef struct YTEXT YTEXT;

//START Documents
/** @brief An empty document. */
YAPI YTEXT* ytext_create(void);
YAPI void ytext_destroy(YTEXT* text);

/** @brief Whether something looks like this format, which begins with "!version" after comments. Doesn't log anything. */
YAPI b8 ytext_is(const char* text, u64 length);

/**
 * @brief Reads a document.
 * @param text Doesn't need an end.
 * @param source_name Named in errors, with the line.
 * @param header_only Stops at the first section besides [ext_resource] and [sub_resource], for finding what a file needs.
 * @returns 0, with an error in the log, if there is a mistake anywhere in what was read.
 */
YAPI YTEXT* ytext_parse(const char* text, u64 length, const char* source_name, b8 header_only);

/** @brief Reads a file (io/filesystem.h). */
YAPI YTEXT* ytext_load(const char* path, b8 header_only);

/** @brief The document in its one form. Free it with yfree. */
YAPI char* ytext_write(const YTEXT* text, u64* out_length);

/**
 * @brief Writes a file, in one step so that others never see a half. A file that has the same bytes already isn't touched.
 * @param out_changed Whether it was written. Can be 0.
 */
YAPI b8 ytext_save(const YTEXT* text, const char* path, b8* out_changed);
//END Documents

//START Reading
/** @brief The values before the first section. */
YAPI YTEXT_TABLE* ytext_root(YTEXT* text);
YAPI YTEXT_SECTION* ytext_sections(YTEXT* text);
/** @brief The first section with this name, or 0. */
YAPI YTEXT_SECTION* ytext_section(YTEXT* text, const char* name);

/** @brief The value of a key, or 0. The table can be 0 too, here and below. */
YAPI const YTEXT_VALUE* ytext_get(const YTEXT_TABLE* table, const char* key);

// These return the default if the key is missing or has another type.
YAPI b8 ytext_get_b8(const YTEXT_TABLE* table, const char* key, b8 default_value);
YAPI i64 ytext_get_i64(const YTEXT_TABLE* table, const char* key, i64 default_value);
YAPI u64 ytext_get_u64(const YTEXT_TABLE* table, const char* key, u64 default_value);
/** @brief Whole numbers work as well, here and in ytext_get_f32s. */
YAPI f64 ytext_get_f64(const YTEXT_TABLE* table, const char* key, f64 default_value);
YAPI const char* ytext_get_string(const YTEXT_TABLE* table, const char* key, const char* default_value);
YAPI const YTEXT_TABLE* ytext_get_table(const YTEXT_TABLE* table, const char* key);
/** @brief A list of exactly this many numbers. Otherwise out_values stays as it is, and the result is false. */
YAPI b8 ytext_get_f32s(const YTEXT_TABLE* table, const char* key, f32* out_values, u32 count);
/** @brief A UUID as text. ASSET_ID_NONE if it is missing or none. */
YAPI ASSET_ID ytext_get_id(const YTEXT_TABLE* table, const char* key);
//END Reading

//START Changing
/** @brief The section with this name, which is added at the end if there is none. */
YAPI YTEXT_SECTION* ytext_section_ensure(YTEXT* text, const char* name);
/** @brief Another section at the end, also if there are some with this name. */
YAPI YTEXT_SECTION* ytext_section_add(YTEXT* text, const char* name);
YAPI void ytext_section_remove(YTEXT* text, YTEXT_SECTION* section);

/** @brief Adds or replaces a value. What it points to has to belong to the document already. */
YAPI void ytext_set(YTEXT* text, YTEXT_TABLE* table, const char* key, YTEXT_VALUE value);
YAPI void ytext_set_b8(YTEXT* text, YTEXT_TABLE* table, const char* key, b8 value);
YAPI void ytext_set_i64(YTEXT* text, YTEXT_TABLE* table, const char* key, i64 value);
YAPI void ytext_set_u64(YTEXT* text, YTEXT_TABLE* table, const char* key, u64 value);
YAPI void ytext_set_f64(YTEXT* text, YTEXT_TABLE* table, const char* key, f64 value);
/** @brief Written with as many digits as an f32 needs: 0.1, not 0.10000000149011612. */
YAPI void ytext_set_f32(YTEXT* text, YTEXT_TABLE* table, const char* key, f32 value);
YAPI void ytext_set_f32s(YTEXT* text, YTEXT_TABLE* table, const char* key, const f32* values, u32 count);
YAPI void ytext_set_string(YTEXT* text, YTEXT_TABLE* table, const char* key, const char* value);
YAPI void ytext_set_id(YTEXT* text, YTEXT_TABLE* table, const char* key, ASSET_ID id);
YAPI void ytext_set_reference(YTEXT* text, YTEXT_TABLE* table, const char* key, const char* kind, const char* name);
/** @brief An empty table under this key, in place of what was there. */
YAPI YTEXT_TABLE* ytext_set_table(YTEXT* text, YTEXT_TABLE* table, const char* key);
/** @brief A list whose items are to be filled in, in place of what was there. */
YAPI YTEXT_VALUE* ytext_set_array(YTEXT* text, YTEXT_TABLE* table, const char* key, u32 count);
YAPI b8 ytext_remove(YTEXT_TABLE* table, const char* key);

/** @brief Copies a text into the document, for values that are put together by hand. */
YAPI const char* ytext_keep(YTEXT* text, const char* string);
//END Changing

//START Assets outside the file
typedef struct YTEXT_ASSET {
    ASSET_ID id;       // ASSET_ID_NONE if only the path is known.
    const char* path;  // Where the asset was when the file was written. "" if unknown.
} YTEXT_ASSET;

/** @brief Refers to an asset with @ext(n), and adds it to [ext_resource] unless it is there. */
YAPI void ytext_set_asset(YTEXT* text, YTEXT_TABLE* table, const char* key, ASSET_ID id, const char* path);

/** @brief What a @ext(n) refers to. False if the value isn't one, or [ext_resource] has no such line. */
YAPI b8 ytext_value_asset(YTEXT* text, const YTEXT_VALUE* value, YTEXT_ASSET* out_asset);
//END Assets outside the file
