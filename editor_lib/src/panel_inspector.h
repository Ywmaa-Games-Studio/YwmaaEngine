#pragma once
// The values of the entities that are selected in an EDIT_CONTEXT (edit_context.h), with a field for each property that a component
// describes (YPROPERTY_DESC): several entities at once, back to the default, adding and removing components, and undo. The
// editor's pane, and one for any other program, which can say in a config what is shown and add things of its own.

#include <core/yreflect.h>
#include <defines.h>
#include <scene/scene_tree.h>

#include "edit_context.h"

#ifdef YUI_YWMAA
#include <ui/ui_color_picker.h>
#include <ui/ui_types.h>
#endif

typedef struct INSPECTOR_FOLD_ENTRY {
    u64 key;
    b8 open;
} INSPECTOR_FOLD_ENTRY;

/** @brief Each pane has its own. */
typedef struct PANEL_INSPECTOR_STATE {
    u32 scene_revision, undo_revision, finish_revision;  // of the EDIT_CONTEXT, when it was looked at last
    u64 color_box;  // EDIT_CONTEXT.drag_box while the color window is dragged in
    b8 euler_valid;
    COMPONENT_ID added;  // is scrolled to when it is built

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
    f32 width;

    // Add-component popup anchor.
    Vector2 add_popup_anchor;
    char add_filter[32];
} PANEL_INSPECTOR_STATE;

typedef struct INSPECTOR_EDIT INSPECTOR_EDIT;
/** @brief One property, for a program that draws it itself. */
typedef struct INSPECTOR_FIELD {
    COMPONENT_ID component;
    const YPROPERTY_DESC* property;
    const char* label;
    const void* value;  // of the first selected entity, with the property's type. Until something is set
    b8 is_mixed;        // the others have different ones
    b8 is_readonly;
    const INSPECTOR_EDIT* edit;  // for panel_inspector_field_set
} INSPECTOR_FIELD;

/** @brief How components and their properties are arranged. The sizes come from the theme. */
typedef enum E_INSPECTOR_LAYOUT {
    INSPECTOR_LAYOUT_CARDS = 0,  // a frame for each component, X, Y and Z beside each other
    INSPECTOR_LAYOUT_STACKED,    // as in Blender: X, Y and Z below each other, names end at their field
    INSPECTOR_LAYOUT_BARS,       // as in Godot: a bar with the name in its middle for each component, vectors below their name
    INSPECTOR_LAYOUT_TABLE       // as in Unreal: a bar for each component, lines between the properties, the axes as colors
} E_INSPECTOR_LAYOUT;

/** @brief 0, for all of it or for a part, is as in the editor. */
typedef struct PANEL_INSPECTOR_CONFIG {
    E_INSPECTOR_LAYOUT layout;
    b8 has_axis_letters;  // in a table: X, Y and Z in their colors, in place of only the colors
    const char* key;         // another one for each, if there are several in one box of the UI
    const char* empty_text;  // when nothing is selected
    /** @brief False: neither shown nor in the list of Add Component. */
    b8 (*shows_component)(EDIT_CONTEXT* context, COMPONENT_ID component, void* user);
    /** @brief Also asked for what is inside of structures and lists. Undo still changes what isn't shown. */
    b8 (*shows_property)(EDIT_CONTEXT* context, COMPONENT_ID component, const YPROPERTY_DESC* property, void* user);
    /** @brief Draws a property in its own way, with its name. False: it is drawn as always. */
    b8 (*property_build)(EDIT_CONTEXT* context, const INSPECTOR_FIELD* field, void* user);
    /** @brief Above and below all components, while something is selected. Changes of the scene go through context->undo. */
    void (*above_build)(EDIT_CONTEXT* context, void* user);
    void (*below_build)(EDIT_CONTEXT* context, void* user);
    /** @brief Below the properties of a component, while it is unfolded. */
    void (*component_below_build)(EDIT_CONTEXT* context, COMPONENT_ID component, void* user);
    b8 has_no_add, has_no_remove, has_no_help;
    b8 is_readonly;  // only looking
    void* user;
} PANEL_INSPECTOR_CONFIG;

void panel_inspector_init(PANEL_INSPECTOR_STATE* state);
void panel_inspector_destroy(PANEL_INSPECTOR_STATE* state);
/** @brief Every frame. It fills the box that it is in. @param config Can be 0. */
void panel_inspector_build(EDIT_CONTEXT* context, PANEL_INSPECTOR_STATE* state, const PANEL_INSPECTOR_CONFIG* config);
/** @brief Every frame, after all panels, with the same config: the window for a color. It also ends the undo step of what was dragged. */
void panel_inspector_popups_build(EDIT_CONTEXT* context, PANEL_INSPECTOR_STATE* state, const PANEL_INSPECTOR_CONFIG* config);

/**
 * @brief In property_build: gives all selected entities a value, with undo. While a slider of the UI is dragged, all of it is one step.
 * @param value With the property's type and size. A string: its text.
 */
b8 panel_inspector_field_set(const INSPECTOR_FIELD* field, const void* value);

/** @brief Ends what is being dragged or typed in this pane. edit_finish does it for all. */
void panel_inspector_edit_finish(EDIT_CONTEXT* context, PANEL_INSPECTOR_STATE* state);
/** @brief Notices another scene and undo. panel_inspector_build does it, too. */
void panel_inspector_sync(const EDIT_CONTEXT* context, PANEL_INSPECTOR_STATE* state);

//START Euler angles as in Matrice4_euler_xyz
Quaternion editor_euler_deg_to_quat(Vector3 deg);
Vector3 editor_quat_to_euler_deg(Quaternion q);
//END Euler angles
