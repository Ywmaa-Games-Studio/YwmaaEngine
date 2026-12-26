#pragma once
// Writes the files of a model. Only for asset_cooker.c.

#include "assets/asset_cooked.h"
#include "assets/asset_doc.h"
#include "core/ytext.h"

typedef struct ASSET_COOK_MODEL {
    const ASSET_DOC* doc;  // Normalized.
    const char* source_name;
    ASSET_ID id;
    E_ASSET_TARGET target;
    u32 importer_version;
    b8 has_separate_parts;
    COOKED_HASH key;
    const COOKED_SOURCE* sources;  // Their paths are places in source_texts.
    const char* source_texts;
    u32 source_count;
    YTEXT* import;  // The .import file, for its [sub_asset_overrides], or 0.
    ASSET_ID (*part_id)(void* user, const char* key);
    void* user;
} ASSET_COOK_MODEL;

/** @brief Writes everything, the model's own file last. False, with an error in the log, if something can't be written. */
b8 asset_cook_model_write(const ASSET_COOK_MODEL* model, const char* path);
