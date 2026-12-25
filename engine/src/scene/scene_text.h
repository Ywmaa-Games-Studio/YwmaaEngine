#pragma once
// Working with the documents of scene files: IDs, the numbers of assets, and values that go from one document to another.
// Only for the files in this folder.

#include "core/uuid.h"
#include "core/ytext.h"
#include "defines.h"

// ---- Tools ----

// From numbers above 0 to numbers above 0. In the engine's heap.
typedef struct MAP {
    u64* pairs;
    u32 capacity;  // A power of two.
    u32 count;
} MAP;

u64 mix(u64 value);
u64 map_get(const MAP* map, u64 key);  // 0: not there.
void map_put(MAP* map, u64 key, u64 value);
void map_destroy(MAP* map);

// IDs are written as hexadecimal numbers. Another text, such as one that somebody wrote by hand, becomes a number too.
u32 id_from_text(const char* text);
void id_to_text(u32 id, char out_text[16]);

// How deep scenes can be in each other, and room for the IDs on the way as a text: "e5/7/3".
#define SCENE_MAX_DEPTH 32
#define SCENE_PATH_SIZE (SCENE_MAX_DEPTH * 9 + 1)

// Tells everything only once: a plugin that isn't there can have thousands of components in a file.
#define WARNED_MAX 64
typedef struct WARNINGS {
    u64 told[WARNED_MAX];
    u32 count;
} WARNINGS;

b8 is_first_time(WARNINGS* warnings, const char* a, const char* b, const char* c);

// ---- The assets of a document that is written ----

typedef struct ASSET_LINE {
    ASSET_ID id;
    const char* path;
    const char* key;  // Its number.
    b8 is_used;
} ASSET_LINE;

typedef struct ASSETS {
    YTEXT* text;
    ASSET_LINE* lines;
    u32 count;
    u32 capacity;
    u64 next_number;
    MAP by_id;  // From hashes to indices + 1.
    // While an entity is written: the IDs in what it kept are those of its own file. From level << 32 | ID to the one here.
    const MAP* own_ids;
    u32 level;
} ASSETS;

// Starts with what the document has in [ext_resource].
ASSETS* assets_create(YTEXT* text);
void assets_destroy(ASSETS* assets, b8 remove_unused);
// The number of an asset. `path` is only used if nobody knows where the asset is now.
const char* asset_number(ASSETS* assets, ASSET_ID id, const char* path);
// The same for a file that was there just now.
const char* asset_file_number(ASSETS* assets, ASSET_ID id, const char* path);
void assets_mark_used(ASSETS* assets, const YTEXT_VALUE* value);
const char* assets_path(const ASSETS* assets, YTEXT* text, const char* path);

// Into another document, where assets have other numbers.
void value_copy(YTEXT* to, YTEXT* from, ASSETS* assets, const YTEXT_VALUE* value, YTEXT_VALUE* out_value);
void table_copy(YTEXT* to, YTEXT* from, ASSETS* assets, const YTEXT_TABLE* table, YTEXT_TABLE* out_table);
