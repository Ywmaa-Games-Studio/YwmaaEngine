#pragma once
// Reflected Property Inspector panel: auto-generates UI controls from YPROPERTY_DESC tables,
// supports multi-select mixed values, reset-to-default, Add/Remove components, and undo/redo.

#include <defines.h>
#include <core/yreflect.h>
#include <scene/scene_tree.h>

#ifdef YUI_YWMAA
#include <ui/ui_color_picker.h>
#include <ui/ui_types.h>
#endif

struct EDITOR;
struct YUNDO;

typedef struct INSPECTOR_FOLD_ENTRY {
    u64 key;
    b8 open;
} INSPECTOR_FOLD_ENTRY;

typedef struct PANEL_INSPECTOR_STATE {
    u64 active_edit_box;  // UI_ID that opened a continuous undo group, or 0
    b8 active_edit_is_color;
    b8 euler_valid;

    // Text editing buffer for STRING / YNAME / I64 / U64 (commit on Enter or blur).
    u64 text_edit_id;
    COMPONENT_ID text_edit_comp;
    yname text_edit_top_prop;
    u32 text_edit_sub_offset;
    u32 text_edit_sub_size;
    E_YPROPERTY_TYPE text_edit_type;
    char text_edit_buf[512];
    b8 text_edit_dirty;
    b8 text_edit_active;
    b8 text_edit_seen;

    // Grow-only 64-byte-aligned scratch buffer for copying/mutating top-level properties.
    u8* prop_scratch;
    u64 prop_scratch_size;

    // Cached Euler angles (degrees) for Quaternion editing without gimbal flip while dragging.
    ENTITY_HANDLE euler_entity;
    COMPONENT_ID euler_comp;
    yname euler_prop;
    u32 euler_offset;
    Quaternion euler_quat;
    Vector3 euler_deg;

    // Floating color picker state.
    b8 color_open;
    b8 color_was_dragging;
    Vector2 color_pos;
    COMPONENT_ID color_comp;
    yname color_top_prop;
    u32 color_sub_offset;
    char color_title[96];
    Color color_current;
#ifdef YUI_YWMAA
    UI_COLOR_PICKER_STATE color_picker;
#endif

    // Which of a component's properties aren't as in the scene that the entity comes from. Grows only.
    b8* overrides;
    u32 override_capacity;

    // Collapsible section open states.
    INSPECTOR_FOLD_ENTRY* folds;
    u32 fold_count;
    u32 fold_capacity;

    b8 is_narrow;  // names of properties are above their fields

    // Add-component popup anchor.
    Vector2 add_popup_anchor;
    char add_filter[32];
} PANEL_INSPECTOR_STATE;

void panel_inspector_init(PANEL_INSPECTOR_STATE* state);
void panel_inspector_reset(PANEL_INSPECTOR_STATE* state);
void panel_inspector_destroy(PANEL_INSPECTOR_STATE* state);
void panel_inspector_edit_finish(PANEL_INSPECTOR_STATE* state, struct YUNDO* journal);
void panel_inspector_on_undo(PANEL_INSPECTOR_STATE* state);

// Euler <-> Quaternion helpers matching Matrice4_euler_xyz (Rx * Ry * Rz) convention.
Quaternion editor_euler_deg_to_quat(Vector3 deg);
Vector3 editor_quat_to_euler_deg(Quaternion q);

void panel_inspector_build(struct EDITOR* editor);
void panel_inspector_popups_build(struct EDITOR* editor);
