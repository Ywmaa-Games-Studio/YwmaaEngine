#include "editor_scene_tabs.h"

#ifdef YUI_YWMAA
#include "editor_internal.h"

#include <core/engine.h>
#include <core/ymemory.h>
#include <core/ystring.h>
#include <data_structures/darray.h>
#include <io/filesystem.h>
#include <platform/platform.h>
#include <renderer/render_scene.h>
#include <ui/ui_core.h>
#include <ui/ui_icons.h>
#include <ui/ui_widgets.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define SESSION_KEY "open_scenes"
#define SESSION_MAX 8192
#define TABS_MAX 64

//START What is open
void editor_scene_tabs_init(EDITOR* editor) {
    EDITOR_SCENE_TABS* tabs = &editor->scene_tabs;
    *tabs = (EDITOR_SCENE_TABS){.items = darray_create(EDITOR_SCENE_TAB), .wanted = -1, .back_to = -1, .kept = -1};
    darray_push(tabs->items, (EDITOR_SCENE_TAB){0});
}

void editor_scene_tabs_destroy(EDITOR* editor) {
    EDITOR_SCENE_TABS* tabs = &editor->scene_tabs;
    if (tabs->saved) string_free(tabs->saved);
    if (tabs->items) darray_destroy(tabs->items);
    *tabs = (EDITOR_SCENE_TABS){0};
}

u32 editor_scene_tabs_count(const EDITOR* editor) { return editor->scene_tabs.items ? (u32)darray_length(editor->scene_tabs.items) : 0; }

EDITOR_SCENE_OPEN editor_scene_tab_get(EDITOR* editor, u32 index) {
    if (index == editor->scene_tabs.shown) return (EDITOR_SCENE_OPEN){&editor->scene_io, editor->edit.tree, editor->edit.root, editor->edit.journal};
    EDITOR_SCENE_TAB* tab = &editor->scene_tabs.items[index];
    return (EDITOR_SCENE_OPEN){&tab->io, tab->tree, tab->root, tab->journal};
}

i32 editor_scene_tab_find(EDITOR* editor, const char* path) {
    const u32 count = editor_scene_tabs_count(editor);
    for (u32 i = 0; path[0] && i < count; ++i) if (strings_equal(editor_scene_tab_get(editor, i).io->path, path)) return (i32)i;
    return -1;
}

b8 editor_scene_tab_is_unsaved(EDITOR* editor, u32 index) {
    if (index == editor->scene_tabs.shown) return editor_scene_is_unsaved(editor);
    const EDITOR_SCENE_TAB* tab = &editor->scene_tabs.items[index];
    return tab->tree && (tab->io.is_touched || !yundo_is_saved(tab->journal));
}

b8 editor_scene_tabs_are_unsaved(EDITOR* editor) {
    if (editor_is_unsaved(editor)) return true;
    const u32 count = editor_scene_tabs_count(editor);
    for (u32 i = 0; i < count; ++i) if (editor_scene_tab_is_unsaved(editor, i)) return true;
    return false;
}
//END What is open

//START Changing tabs
// Out of the editor into its tab.
static void put_away(EDITOR* editor) {
    EDITOR_SCENE_TAB* tab = &editor->scene_tabs.items[editor->scene_tabs.shown];
    EDIT_CONTEXT* edit = &editor->edit;
    if (edit->tree) editor_edits_finish(editor);
    editor_preview_close(editor);
    editor_animation_scene_close(editor);
    scene_surroundings_destroy(&editor->surroundings);
    panel_viewport_look_through(editor, ENTITY_HANDLE_INVALID);
    tab->camera = editor->viewport.camera;
    tab->distance = editor->viewport.distance;
    tab->fly_speed = editor->viewport.fly_speed;
    tab->has_view = editor->viewport.has_view;
    tab->is_orthographic = editor->viewport.is_orthographic;
    tab->is_from_axis = editor->viewport.is_from_axis;
    panel_viewport_scene_close(editor);
    if (edit->tree) {
        scene_tree_off_set(edit->tree, edit->root, true);
        scene_tree_update(edit->tree);  // takes its sun and its sky away
    }
    tab->tree = edit->tree;
    tab->root = edit->root;
    tab->journal = edit->journal;
    tab->undo = edit->undo;
    tab->selection = edit->selection;
    tab->io = editor->scene_io;
    tab->panel = editor->scene_tree_panel;
    tab->material_undo_type = editor->materials.undo_type;
    edit->tree = 0;
    edit->root = ENTITY_HANDLE_INVALID;
    edit->journal = 0;
    edit->undo = 0;
    edit->selection = (EDIT_SELECTION){.primary = ENTITY_HANDLE_INVALID};
    edit->is_document = false;
    edit->drag_box = 0;
    ++edit->scene_revision;
    editor->scene_io = (EDITOR_SCENE_IO){0};
    editor->materials.undo_type = 0;
    panel_scene_tree_init(&editor->scene_tree_panel);
}

static void view_take(EDITOR* editor, const EDITOR_SCENE_TAB* tab) {
    if (!tab->has_view) return;
    editor->viewport.camera = tab->camera;
    editor->viewport.distance = tab->distance;
    editor->viewport.fly_speed = tab->fly_speed;
    editor->viewport.has_view = true;
    editor->viewport.is_orthographic = tab->is_orthographic;
    editor->viewport.is_from_axis = tab->is_from_axis;
}

// The other way round. The editor has no scene now.
static b8 take(EDITOR* editor, u32 index) {
    EDITOR_SCENE_TAB* tab = &editor->scene_tabs.items[index];
    EDIT_CONTEXT* edit = &editor->edit;
    editor->scene_tabs.shown = index;
    if (!tab->tree) {
        char path[VFS_PATH_MAX];
        memcpy(path, tab->io.path, sizeof(path));
        tab->io = (EDITOR_SCENE_IO){0};
        if (!editor_scene_open(editor, path)) {
            snprintf(tab->io.path, sizeof(tab->io.path), "%s", path);
            return false;
        }
        editor_entry_view_load(editor);
        return true;
    }
    if (edit->selection.entities) yfree(edit->selection.entities);
    edit->tree = tab->tree;
    edit->root = tab->root;
    edit->journal = tab->journal;
    edit->undo = tab->undo;
    edit->selection = tab->selection;
    edit->is_document = true;
    ++edit->scene_revision;
    editor->scene_io = tab->io;
    editor->materials.undo_type = tab->material_undo_type;
    panel_scene_tree_destroy(&editor->scene_tree_panel);
    editor->scene_tree_panel = tab->panel;
    // Its own state isn't old.
    editor->scene_tree_panel.scene_revision = edit->scene_revision;
    editor->scene_tree_panel.undo_revision = edit->undo_revision;
    panel_inspector_sync(edit, &editor->inspector_panel);
    view_take(editor, tab);
    const b8 is_discarded = tab->is_discarded;
    *tab = (EDITOR_SCENE_TAB){.is_discarded = is_discarded};
    scene_tree_off_set(edit->tree, edit->root, false);
    if (editor->viewport.render_scene) render_scene_world_loaded_set(editor->viewport.render_scene);
    scene_tree_update(edit->tree);
    editor_title_update(editor);
    engine_request_redraw();
    return true;
}

static void item_remove(EDITOR* editor, u32 index) {
    EDITOR_SCENE_TABS* tabs = &editor->scene_tabs;
    EDITOR_SCENE_TAB gone;
    darray_pop_at(tabs->items, (u64)index, &gone);
    if (tabs->shown > index) --tabs->shown;
    if (tabs->back_to > (i32)index) --tabs->back_to;
    else if (tabs->back_to == (i32)index) tabs->back_to = -1;
    if (tabs->kept > (i32)index) --tabs->kept;
    else if (tabs->kept == (i32)index) tabs->kept = -1;
}

b8 editor_scene_tab_show(EDITOR* editor, u32 index) {
    EDITOR_SCENE_TABS* tabs = &editor->scene_tabs;
    if (index >= editor_scene_tabs_count(editor)) return false;
    if (index == tabs->shown) return true;
    const u32 before = tabs->shown;
    put_away(editor);
    if (take(editor, index)) return true;
    // Without its file there is nothing to show.
    tabs->shown = before;
    take(editor, before);
    item_remove(editor, index);
    return false;
}

void editor_scene_tab_move(EDITOR* editor, u32 from, u32 to) {
    EDITOR_SCENE_TABS* tabs = &editor->scene_tabs;
    const u32 count = editor_scene_tabs_count(editor);
    if (from >= count || to >= count || from == to) return;
    const EDITOR_SCENE_TAB moved = tabs->items[from];
    for (u32 i = from; i != to; i += from < to ? 1 : -1) tabs->items[i] = tabs->items[from < to ? i + 1 : i - 1];
    tabs->items[to] = moved;
    if (tabs->shown == from) tabs->shown = to;
    else if (from < tabs->shown && to >= tabs->shown) --tabs->shown;
    else if (from > tabs->shown && to <= tabs->shown) ++tabs->shown;
    tabs->back_to = tabs->kept = -1;
}

void editor_scene_tabs_each(EDITOR* editor, void (*visit)(EDITOR* editor, void* user), void* user) {
    const u32 count = editor_scene_tabs_count(editor), shown = editor->scene_tabs.shown;
    b8 has_others = false;
    for (u32 i = 0; i < count; ++i) {
        if (i == shown || !editor->scene_tabs.items[i].tree) continue;
        put_away(editor);
        take(editor, i);
        visit(editor, user);
        has_others = true;
    }
    if (has_others) {
        put_away(editor);
        take(editor, shown);
    }
    if (editor->edit.tree) visit(editor, user);
}
//END Changing tabs

//START Opening and closing
typedef enum KIND { KIND_NEW, KIND_FILE, KIND_INHERITED } KIND;

static b8 open_in_tab(EDITOR* editor, KIND kind, const char* path) {
    EDITOR_SCENE_TABS* tabs = &editor->scene_tabs;
    const b8 has_room = !editor->edit.tree || (!editor->scene_io.path[0] && !editor_scene_is_unsaved(editor));
    const u32 before = tabs->shown;
    if (!has_room) {
        if (editor_scene_tabs_count(editor) == TABS_MAX) {
            ui_toast(UI_TOAST_WARNING, "There are no more tabs. Close a scene first.", 0.0f);
            return false;
        }
        put_away(editor);
        darray_push(tabs->items, (EDITOR_SCENE_TAB){0});
        tabs->shown = editor_scene_tabs_count(editor) - 1;
    }
    const b8 ok = kind == KIND_NEW ? editor_scene_new(editor) : kind == KIND_FILE ? editor_scene_open(editor, path) : editor_scene_inherit(editor, path);
    if (ok || has_room) return ok;
    const u32 failed = tabs->shown;
    take(editor, before);
    item_remove(editor, failed);
    return false;
}

b8 editor_scene_tab_open(EDITOR* editor, const char* path) {
    const i32 index = editor_scene_tab_find(editor, path);
    return index >= 0 ? editor_scene_tab_show(editor, (u32)index) : open_in_tab(editor, KIND_FILE, path);
}

b8 editor_scene_tab_new(EDITOR* editor) { return open_in_tab(editor, KIND_NEW, 0); }
b8 editor_scene_tab_inherit(EDITOR* editor, const char* path) { return open_in_tab(editor, KIND_INHERITED, path); }

static void shown_clear(EDITOR* editor) {
    editor_scene_close(editor);
    editor_scene_io_destroy(editor);
}

void editor_scene_tab_close(EDITOR* editor) {
    EDITOR_SCENE_TABS* tabs = &editor->scene_tabs;
    while (editor_scene_tabs_count(editor) > 1) {
        const u32 closed = tabs->shown;
        shown_clear(editor);
        const u32 other = tabs->back_to >= 0 && tabs->back_to != (i32)closed ? (u32)tabs->back_to : closed + 1 < editor_scene_tabs_count(editor) ? closed + 1 : closed - 1;
        tabs->shown = other;
        item_remove(editor, closed);
        if (take(editor, tabs->shown)) return;
    }
    editor_scene_new(editor);
}

void editor_scene_tabs_close_all(EDITOR* editor) {
    EDITOR_SCENE_TABS* tabs = &editor->scene_tabs;
    // What isn't loaded only goes.
    for (u32 i = editor_scene_tabs_count(editor); i-- > 0;) if (i != tabs->shown && !tabs->items[i].tree) item_remove(editor, i);
    while (editor_scene_tabs_count(editor) > 1) {
        const u32 closed = tabs->shown;
        shown_clear(editor);
        tabs->shown = closed ? closed - 1 : 1;
        item_remove(editor, closed);
        take(editor, tabs->shown);
    }
    editor_scene_close(editor);
    tabs->wanted = tabs->back_to = tabs->kept = -1;
}
//END Opening and closing

//START The last time
// The number of the shown one, and the files, each in a line.
static void session_write(EDITOR* editor, char out[SESSION_MAX]) {
    const u32 count = editor_scene_tabs_count(editor);
    char paths[SESSION_MAX] = "";
    u64 length = 0;
    u32 shown = 0, written = 0;
    for (u32 i = 0; i < count; ++i) {
        const char* path = editor_scene_tab_get(editor, i).io->path;
        if (!path[0] || length + strlen(path) + 16 > sizeof(paths)) continue;
        if (i == editor->scene_tabs.shown) shown = written;
        length += (u64)snprintf(paths + length, sizeof(paths) - length, "\n%s", path);
        ++written;
    }
    snprintf(out, SESSION_MAX, "%u%.*s", shown, SESSION_MAX - 12, paths);
}

b8 editor_scene_tabs_restore(EDITOR* editor) {
    EDITOR_SCENE_TABS* tabs = &editor->scene_tabs;
    char text[SESSION_MAX];
    if (tabs->saved) string_free(tabs->saved);
    tabs->saved = 0;
    if (!editor_local_load(&editor->project, SESSION_KEY, text, sizeof(text))) return false;
    tabs->saved = string_duplicate(text);
    const u32 shown = (u32)strtoul(text, 0, 10);
    u32 count = 0, first = 0;
    char* line = strchr(text, '\n');
    for (u32 number = 0; line && count < TABS_MAX; ++number) {
        char* path = line + 1;
        line = strchr(path, '\n');
        if (line) *line = 0;
        if (strncmp(path, "res://", 6) != 0 || strlen(path) >= VFS_PATH_MAX || !filesystem_exists(path)) continue;
        if (count) darray_push(tabs->items, (EDITOR_SCENE_TAB){0});
        snprintf(tabs->items[count].io.path, VFS_PATH_MAX, "%s", path);
        if (number <= shown) first = count;
        ++count;
    }
    if (!count) return false;
    if (take(editor, first)) return true;
    // Another one, or none.
    while (editor_scene_tabs_count(editor) > 1) {
        const u32 failed = tabs->shown;
        tabs->shown = failed ? failed - 1 : 1;
        item_remove(editor, failed);
        if (take(editor, tabs->shown)) return true;
    }
    tabs->items[0] = (EDITOR_SCENE_TAB){0};
    return false;
}

static void session_save(EDITOR* editor) {
    EDITOR_SCENE_TABS* tabs = &editor->scene_tabs;
    char text[SESSION_MAX];
    session_write(editor, text);
    if (tabs->saved && strings_equal(tabs->saved, text)) return;
    if (tabs->saved) string_free(tabs->saved);
    tabs->saved = string_duplicate(text);
    editor_local_save(&editor->project, SESSION_KEY, text);
}
//END The last time

//START Building
void editor_scene_tabs_step(EDITOR* editor, i32 step) {
    const i32 count = (i32)editor_scene_tabs_count(editor);
    if (count > 1) editor->scene_tabs.wanted = ((i32)editor->scene_tabs.shown + step + count) % count;
}

static void close_want(EDITOR* editor, u32 index) {
    editor->scene_tabs.wanted = (i32)index;
    editor->scene_tabs.wants_close = true;
}

static void tab_menu_build(EDITOR* editor, u32 index, UI_BOX* box) {
    if (!ui_context_menu_begin("##scene_tab_menu", box)) return;
    const char* path = editor_scene_tab_get(editor, index).io->path;
    if (ui_menu_item_ex("Close", &(UI_MENU_ITEM_CONFIG){.icon = UI_ICON_X, .shortcut = index == editor->scene_tabs.shown ? "Ctrl+W" : 0})) close_want(editor, index);
    if (ui_menu_item_ex("Close Others", &(UI_MENU_ITEM_CONFIG){.is_disabled = editor_scene_tabs_count(editor) < 2})) editor->scene_tabs.kept = (i32)index;
    ui_separator(0);
    if (ui_menu_item_ex("Show in the Asset Browser", &(UI_MENU_ITEM_CONFIG){.icon = UI_ICON_FOLDER_SEARCH, .is_disabled = !path[0]})) panel_asset_browser_show(editor, path);
    if (ui_menu_item_ex("Copy Path", &(UI_MENU_ITEM_CONFIG){.icon = UI_ICON_COPY, .is_disabled = !path[0]})) platform_clipboard_set_text(path, (u32)strlen(path));
    ui_menu_end();
}

static void tab_build(EDITOR* editor, u32 index) {
    const UI_THEME *theme = ui_theme_get(), *sizes = editor_sizes();
    const char* path = editor_scene_tab_get(editor, index).io->path;
    const b8 is_shown = index == editor->scene_tabs.shown;
    const char* slash = strrchr(path, '/');
    char name[160];
    snprintf(name, sizeof(name), "%.150s%s", !path[0] ? "New Scene" : slash ? slash + 1 : path, editor_scene_tab_is_unsaved(editor, index) ? "*" : "");
    // Without the ending: all of them have the same.
    char* ending = strstr(name, EDIT_SCENE_ENDING);
    if (ending) memmove(ending, ending + sizeof(EDIT_SCENE_ENDING) - 1, strlen(ending + sizeof(EDIT_SCENE_ENDING) - 1) + 1);
    ui_push_id_u64(index);
    UI_BOX* tab = ui_box_begin("##scene_tab", UI_BOX_FLAG_CLICKABLE | UI_BOX_FLAG_FOCUSABLE);
    if (tab) {
        const UI_SIGNAL signal = ui_box_signal(tab);
        tab->aria = UI_ARIA_TAB;
        tab->aria_state = UI_ARIA_CAN_SELECT | (is_shown ? UI_ARIA_SELECTED : 0);
        tab->aria_label = name;
        tab->layout.axis = UI_AXIS_X;
        tab->layout.cross_align = UI_ALIGN_CENTER;
        tab->layout.gap = sizes->gap_small;
        tab->layout.padding = (UI_EDGES){sizes->gap, 0, sizes->gap_small * 0.5f, 0};
        tab->size[UI_AXIS_X] = UI_FIT();
        tab->size[UI_AXIS_Y] = UI_FIXED(sizes->control_height);
        tab->style.corner_radius = theme->corner_radius;
        const b8 is_plain = editor_theme_arrangement_get(editor->settings.theme)->tab_strip.a > 0.0f;
        tab->style.background = is_shown ? is_plain ? theme->panel_background : ui_selected_background() : signal.hovered ? theme->button_hot : (Color){{{0, 0, 0, 0}}};
        const Color color = is_shown ? theme->button_text : is_plain ? theme->text_muted : theme->text;
        UI_BOX* label = ui_label(name);
        label->style.text_color = color;
        label->style.text_max_lines = 1;
        const b8 closes = editor_row_button("##close", UI_ICON_X, is_shown ? color : theme->text_muted);
        ui_accessible_name("Close");
        ui_last_box_set(tab);
        if (path[0]) ui_tooltip(path);
        if (closes || signal.middle_clicked) close_want(editor, index);
        else if (signal.clicked) editor->scene_tabs.wanted = (i32)index;
        ui_drag_source(tab, EDITOR_DRAG_SCENE_TAB, index, name);
        u64 dragged = 0;
        if (ui_drop_target_is_over(tab, EDITOR_DRAG_SCENE_TAB)) {
            tab->style.border_color = theme->accent;
            tab->style.border_width = 2.0f;
        }
        if (ui_drop_target(tab, EDITOR_DRAG_SCENE_TAB, &dragged)) editor_scene_tab_move(editor, (u32)dragged, index);
        tab_menu_build(editor, index, tab);
    }
    ui_box_end();
    ui_pop_id();
}

void editor_scene_tabs_build(EDITOR* editor) {
    if (editor->is_embedded || !editor->has_project) return;
    const UI_THEME* sizes = editor_sizes();
    UI_BOX* row = ui_row_begin("##scene_tabs");
    row->size[UI_AXIS_X] = UI_GROW(1);
    row->flags |= UI_BOX_FLAG_SCROLL_X;
    row->layout.gap = sizes->gap_small * 0.5f;
    row->layout.cross_align = UI_ALIGN_CENTER;
    const EDITOR_ARRANGEMENT* arrangement = editor_theme_arrangement_get(editor->settings.theme);
    if (arrangement->tab_strip.a > 0.0f) {
        row->style.background = arrangement->tab_strip;
        row->style.corner_radius = ui_theme_get()->corner_radius;
    }
    const u32 count = editor_scene_tabs_count(editor);
    for (u32 i = 0; i < count; ++i) tab_build(editor, i);
    if (editor_row_button("##scene_new", UI_ICON_PLUS, ui_theme_get()->text)) editor_request(editor, EDITOR_REQUEST_SCENE_NEW, 0);
    ui_tooltip("New Scene (Ctrl+N)");
    ui_accessible_name("New Scene");
    ui_row_end();
}

void editor_scene_tabs_update(EDITOR* editor) {
    EDITOR_SCENE_TABS* tabs = &editor->scene_tabs;
    const EDITOR_SCENE_IO* io = &editor->scene_io;
    if (!editor->has_project || io->request || io->is_asking || io->is_asking_disk || io->waits_for_dialog) return;
    const u32 count = editor_scene_tabs_count(editor);
    if (tabs->kept >= 0) {
        if (count > 1) close_want(editor, tabs->kept ? 0 : 1);
        else tabs->kept = -1;
    }
    if (tabs->wanted >= 0 && tabs->wanted < (i32)count) {
        const u32 before = tabs->shown, wanted = (u32)tabs->wanted;
        const b8 closes = tabs->wants_close, is_loaded = wanted == before || tabs->items[wanted].tree != 0;
        tabs->wanted = -1;
        tabs->wants_close = false;
        if (closes && !is_loaded) {
            item_remove(editor, wanted);
        } else if (editor_scene_tab_show(editor, wanted) && closes) {
            if (wanted != before) tabs->back_to = (i32)before;
            editor_request(editor, EDITOR_REQUEST_SCENE_CLOSE, 0);
        }
        engine_request_redraw();
        if (closes) return;
    }
    tabs->wanted = -1;
    session_save(editor);
}
//END Building
#endif  // YUI_YWMAA
