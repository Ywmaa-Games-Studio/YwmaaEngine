#include "editor_keys.h"

#ifdef YUI_YWMAA
#include "editor_internal.h"

#include <input/input.h>
#include <ui/ui_core.h>

static b8 is_over(const UI_BOX* pane) {
    if (!pane) return false;
    const Vector2 at = ui_box_local_pointer(pane);
    return at.x >= 0.0f && at.y >= 0.0f && at.x < pane->rect.w && at.y < pane->rect.h;
}

E_PANE_KEY editor_pane_key_pressed(const EDITOR* editor) {
    if (editor->is_embedded || editor->key_control || editor_is_typing() || ui_popup_top() != UI_ID_NONE || ui_modal_is_active()) return PANE_KEY_NONE;
    static const struct { E_KEYS key; b8 shift, alt; E_PANE_KEY means; } keys[] = {
        {KEY_F, false, false, PANE_KEY_FOCUS}, {KEY_DECIMAL, false, false, PANE_KEY_FOCUS}, {KEY_A, false, false, PANE_KEY_SELECT_ALL}, {KEY_A, false, true, PANE_KEY_SELECT_NONE},
        {KEY_A, true, false, PANE_KEY_ADD}, {KEY_G, false, false, PANE_KEY_MOVE}, {KEY_D, true, false, PANE_KEY_DUPLICATE}, {KEY_X, false, false, PANE_KEY_DELETE},
        {KEY_H, false, false, PANE_KEY_HIDE}, {KEY_H, false, true, PANE_KEY_SHOW_ALL},
        {KEY_LEFT, false, true, PANE_KEY_BACK}, {KEY_RIGHT, false, true, PANE_KEY_FORWARD}, {KEY_UP, false, true, PANE_KEY_UP}};
    for (u32 i = 0; i < sizeof(keys) / sizeof(keys[0]); ++i) {
        if (keys[i].shift == editor->key_shift && keys[i].alt == editor->key_alt && input_is_key_just_pressed(keys[i].key)) return keys[i].means;
    }
    return PANE_KEY_NONE;
}

E_PANE_KEY editor_pane_key_get(EDITOR* editor, const UI_BOX* pane, u32 place) {
    if (place < EDITOR_KEY_PLACES) editor->key_panes[place] = pane ? pane->id : UI_ID_NONE;
    return is_over(pane) && !editor->viewport.drag && !editor_gizmo_is_dragging(&editor->gizmo) ? editor_pane_key_pressed(editor) : PANE_KEY_NONE;
}

b8 editor_pane_key_is_elsewhere(const EDITOR* editor) {
    // Without one, a pane is behind another tab or closed: its box isn't there.
    for (u32 i = 0; i < EDITOR_KEY_PLACES; ++i) if (editor->key_panes[i] != UI_ID_NONE && is_over(ui_box_from_id(editor->key_panes[i]))) return true;
    return false;
}
#endif  // YUI_YWMAA
