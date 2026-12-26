#pragma once
// What asset_cook_model.c and asset_cook_texture.c share. Only for the cooker.

#include "assets/asset_cooked.h"

typedef struct COOK_PART {
    COOKED_CHUNK chunk;  // Its place, size and name are filled in when it is written.
    const char* name;
    const u8* bytes;
    u64 size;  // 0 if it is in a file of its own.
} COOK_PART;

typedef struct ASSET_COOK_FILE {
    /** @brief The target, version, ID, key, footprint, type and counts. The rest is filled in. */
    COOKED_HEADER header;
    const COOKED_SOURCE* sources;  // Their paths are places in source_texts.
    const char* source_texts;
    const char* const* outputs;
    const COOK_PART* parts;
    /** @brief A darray that begins with a 0, with what the parts refer to. It gets the other texts. */
    char** texts;
} ASSET_COOK_FILE;

/** @brief Adds the size of the file to the memory that loading it needs. False, with an error in the log, if it can't be written. */
b8 asset_cook_file_write(ASSET_COOK_FILE* file, const char* path);

/** @brief An empty list of texts, for ASSET_COOK_FILE. */
char* asset_cook_texts_create(void);
/** @returns Where it is in them. */
u32 asset_cook_text_add(char** texts, const char* text);

/** @brief Calls a function for each number below count, on several threads at once, and waits until all are done. */
void asset_cook_parallel(u32 count, void (*run)(void* user, u32 index), void* user);
