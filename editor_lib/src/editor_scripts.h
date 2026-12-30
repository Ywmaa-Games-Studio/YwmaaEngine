#pragma once
// Reflected script schemas, file-watch hot-reload, and dynamic Inspector property override editors
// for Script components (.yscript / .wasm) in the Editor.
//
// Edit mode creates a SCRIPT_HOST with no SCENE_TREE so scripts never execute while editing: they
// only reflect their YSTRUCT_DESC property tables and reload live when their files change on disk.

#include <core/uuid.h>
#include <core/yname.h>
#include <core/yreflect.h>
#include <defines.h>
#include <io/vfs.h>
#include <scene/yworld.h>
#include <scripting/script_components.h>
#include <scripting/script_host.h>

struct EDITOR;

typedef struct EDITOR_SCRIPTS {
    SCRIPT_HOST* host;
    u64 registry_revision;
    u32 generation;

    // Buffered text edit state for STRING / YNAME / I64 / U64 reflected script properties.
    u64 text_id;
    yname text_prop;
    char text_buf[SCRIPT_PROPERTY_STR_MAX];
    b8 text_active;
    b8 text_dirty;
    b8 text_seen;
} EDITOR_SCRIPTS;

/** @brief Creates the editor's edit-mode SCRIPT_HOST for the open project (works with no game_lib). */
void editor_scripts_open(struct EDITOR* editor);
/** @brief Destroys the editor's SCRIPT_HOST and clears cached edit state. */
void editor_scripts_close(struct EDITOR* editor);
/** @brief Forwards EVENT_CODE_FILE_CHANGED to the script host and requests a redraw if reloaded or status changed. */
void editor_scripts_file_changed(struct EDITOR* editor, u32 watch);
/** @brief Refreshes watched script paths whenever the asset registry revision advances. */
void editor_scripts_update(struct EDITOR* editor);

/** @brief Returns the reflected YSTRUCT_DESC for a script asset (lazily opening the host if needed). */
const YSTRUCT_DESC* editor_scripts_schema(struct EDITOR* editor, ASSET_ID script);
/** @brief Sets a reflected property override on all selected Script entities through yundo. */
b8 editor_scripts_override_set(struct EDITOR* editor, yname prop_name, E_YPROPERTY_TYPE type, const void* value, u32 value_size, const char* label, b8 in_group);
/** @brief Removes a reflected property override on all selected Script entities through yundo. */
b8 editor_scripts_override_reset(struct EDITOR* editor, yname prop_name, const char* label);
/** @brief Reads the effective value (override if compatible, else schema default) for `prop` on `entity`. */
b8 editor_scripts_value_get(const struct EDITOR* editor, ENTITY_HANDLE entity, const YSTRUCT_DESC* schema, const YPROPERTY_DESC* prop, void* out_buf, u32 buf_size, b8* out_is_overridden);

/** @brief Builds the dynamic reflected property editors below the Script component in the Inspector. */
void editor_scripts_inspector_build(struct EDITOR* editor);
/** @brief Creates a starter `.yscript` asset file in `folder`, ensures its ID, and scans the registry. */
b8 editor_scripts_file_new(struct EDITOR* editor, const char* folder, char out_path[VFS_PATH_MAX]);
