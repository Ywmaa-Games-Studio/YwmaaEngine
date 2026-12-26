#pragma once

#include "assets/asset_doc.h"
#include "core/ytext.h"
#include "defines.h"

/**
 * How file formats are added: an importer makes an ASSET_DOC of a file, an exporter writes one. Both are plain C tables, so
 * that they can come from other libraries. See asset_cooker_importer_add().
 */

/** @brief Raise it when something here or in ASSET_DOC changes. */
#define ASSET_PLUGIN_API_VERSION 1

typedef struct ASSET_IMPORT_REQUEST {
    /** @brief "res://models/fox.glb". Read it with io/filesystem.h. */
    const char* path;
    /** @brief [settings] of the .import file, or 0. */
    const YTEXT_TABLE* settings;
    /**
     * @brief Call it for each other file that was read or looked for, also if it is missing: the model is cooked again when one
     * changes.
     * @param is_read Whether what is in it matters, and not only that it is there.
     */
    void (*source_add)(void* user, const char* path, b8 is_read);
    void* user;
} ASSET_IMPORT_REQUEST;

typedef struct ASSET_IMPORTER_PLUGIN {
    u32 api_version;
    /** @brief `importer` in .import files, see ASSET_FILE_TYPE. */
    const char* name;
    /** @brief Raise it when it makes something else of the same file. */
    u32 version;
    /**
     * @brief Fills an empty document. Can be called by several threads at once, for different files.
     * @returns False, with an error in the log. The caller destroys the document in both cases.
     */
    b8 (*import)(const ASSET_IMPORT_REQUEST* request, ASSET_DOC* out_doc);
} ASSET_IMPORTER_PLUGIN;

/** @brief None yet: see the steps of docs/roadmap-assets.md. */
typedef struct ASSET_EXPORTER_PLUGIN {
    u32 api_version;
    const char* name;
    /** @brief ".glb" */
    const char* extension;
    b8 (*export_doc)(const ASSET_DOC* doc, const char* path);
} ASSET_EXPORTER_PLUGIN;

/** @brief The ones that are built in: .glb and .gltf, and .obj with its .mtl. */
YAPI const ASSET_IMPORTER_PLUGIN* asset_importer_gltf(void);
YAPI const ASSET_IMPORTER_PLUGIN* asset_importer_obj(void);

/**
 * @brief For importers: finds the picture that a model names. First beside the model, then by its name alone in
 * res://textures/, also with another extension.
 * @param out_path At least VFS_PATH_MAX bytes. If there is none, the name without folder and extension.
 * @returns False if there is none.
 */
YAPI b8 asset_import_texture_find(const ASSET_IMPORT_REQUEST* request, const char* name, char* out_path);
