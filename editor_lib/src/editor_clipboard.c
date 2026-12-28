#include "editor_clipboard.h"

#ifdef YUI_YWMAA
#include "editor_internal.h"

#include <assets/asset_files.h>
#include <assets/asset_import.h>
#include <core/engine.h>
#include <core/ystring.h>
#include <data_structures/darray.h>
#include <io/filesystem.h>
#include <systems/resource_system.h>
#include <ui/ui_core.h>
#include <ui/ui_icons.h>
#include <ui/ui_widgets.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

//START Clipboard
static void files_clear(EDITOR* editor) {
    for (u32 i = 0; editor->copied_files && i < darray_length(editor->copied_files); ++i) string_free(editor->copied_files[i]);
    if (editor->copied_files) darray_clear(editor->copied_files);
}

static void question_clear(EDITOR_COPY_QUESTION* question) {
    for (u32 i = 0; question->from && i < darray_length(question->from); ++i) {
        string_free(question->from[i]);
        string_free(question->to[i]);
    }
    for (u32 i = 0; question->needs && i < darray_length(question->needs); ++i) {
        string_free(question->needs[i].path);
        string_free(question->needs[i].to);
        string_free(question->needs[i].user_path);
    }
    if (question->from) darray_destroy(question->from);
    if (question->to) darray_destroy(question->to);
    if (question->needs) darray_destroy(question->needs);
    *question = (EDITOR_COPY_QUESTION){0};
}

void editor_clipboard_destroy(EDITOR* editor) {
    question_clear(&editor->copy_question);
    files_clear(editor);
    if (editor->copied_files) darray_destroy(editor->copied_files);
    editor->copied_files = 0;
}

void editor_clipboard_moved(EDITOR* editor, const char* from, const char* to) {
    char** files = editor->copied_files;
    for (u32 i = 0; files && i < darray_length(files); ++i) {
        char path[VFS_PATH_MAX];
        if (!editor_assets_is_inside(files[i], from) || snprintf(path, sizeof(path), "%s%s", to, files[i] + strlen(from)) >= (int)sizeof(path)) continue;
        string_free(files[i]);
        files[i] = string_duplicate(path);
    }
}
//END Clipboard

//START Files
static b8 is_free(const char* path, char** taken) {
    char import_path[VFS_PATH_MAX];
    if (filesystem_exists(path) || (asset_file_type(path) && asset_import_path(path, import_path) && filesystem_exists(import_path))) return false;
    for (u32 i = 0; i < darray_length(taken); ++i) if (strcmp(taken[i], path) == 0) return false;
    return true;
}

// "fox.glb", or "fox 2.glb" if that is there already.
static b8 path_find(const char* path, const char* folder, char** taken, char out_path[VFS_PATH_MAX]) {
    const char* name = editor_assets_name(path);
    if (!editor_assets_path_join(folder, name, out_path)) return false;
    if (is_free(out_path, taken)) return true;
    const char* ending = asset_file_type(path) ? strrchr(name, '.') : 0;
    if (!ending) ending = name + strlen(name);
    char start[EDIT_NAME_SIZE], next[EDIT_NAME_SIZE * 2];
    for (u32 number = edit_name_split(name, (u64)(ending - name), start), end = number + 10000; number < end; ++number) {
        snprintf(next, sizeof(next), "%s %u%s", start, number, ending);
        if (!editor_assets_path_join(folder, next, out_path)) return false;
        if (is_free(out_path, taken)) return true;
    }
    return false;
}

#define NEEDS_WITHOUT_SCROLL 10

typedef struct MISSES {
    char text[512];
    u32 count;
} MISSES;

static void miss_add(const char* model, const char* path, void* user) {
    MISSES* misses = user;
    if (!misses->count++) snprintf(misses->text, sizeof(misses->text), "%.120s doesn't find %.120s from there, which stayed where it was. Copy both together, or put it into textures.", editor_assets_name(model), editor_assets_name(path));
}

static void need_add(const ASSET_COPY_NEED* need, void* user) {
    EDITOR_COPY_QUESTION* question = user;
    const EDITOR_COPY_NEED kept = {string_duplicate(need->path), string_duplicate(need->to), string_duplicate(need->user_path), need->is_there, true};
    darray_push(question->needs, kept);
}

// Copies what is in the question, with what was chosen there.
static b8 copies_make(EDITOR* editor) {
    EDITOR_COPY_QUESTION* question = &editor->copy_question;
    ASSET_REGISTRY* registry = resource_system_registry();
    const u32 count = (u32)darray_length(question->from), need_count = (u32)darray_length(question->needs);
    editor_edits_finish(editor);
    ASSET_MOVE* copies = darray_create(ASSET_MOVE);
    ASSET_MOVE* links = darray_create(ASSET_MOVE);
    b8 is_engine = false;
    for (u32 i = 0; i < count; ++i) {
        const ASSET_MOVE copy = {question->from[i], question->to[i]};
        darray_push(copies, copy);
        is_engine |= strncmp(copy.from, "res://", 6) != 0;
    }
    for (u32 i = 0; i < need_count; ++i) {
        const EDITOR_COPY_NEED* need = &question->needs[i];
        const ASSET_MOVE move = {need->path, need->to};
        if (need->is_there) {
            darray_push(links, move);
        } else if (need->is_chosen) {
            darray_push(copies, move);
        }
    }
    char reason[ASSET_FILES_REASON_MAX] = "";
    MISSES misses = {0};
    const u32 all = (u32)darray_length(copies);
    asset_files_copy_breaks(registry, copies, all, miss_add, &misses);
    const b8 ok = is_engine ? asset_files_copy_linked(registry, copies, all, links, (u32)darray_length(links), reason) : asset_files_copy(registry, copies, all, reason);
    if (ok) {
        editor_assets_select_clear(editor);
        // Those that another one of them has in it have no copy of their own.
        for (u32 i = 0; i < count; ++i) if (filesystem_exists(question->to[i])) editor_assets_select_add(editor, question->to[i]);
        panel_asset_browser_seen(editor);
        if (misses.count) ui_toast(UI_TOAST_WARNING, misses.text, 12.0f);
    } else {
        ui_toast(UI_TOAST_ERROR, reason, 10.0f);
    }
    darray_destroy(links);
    darray_destroy(copies);
    question_clear(question);
    engine_request_redraw();
    return ok;
}

// Copies them, or asks first. @param folder 0: each beside the first one.
static b8 files_copy(EDITOR* editor, char** files, const char* folder) {
    EDITOR_COPY_QUESTION* question = &editor->copy_question;
    ASSET_REGISTRY* registry = resource_system_registry();
    const u32 count = files ? (u32)darray_length(files) : 0;
    if (!registry || !count || !editor->assets.can_change || (folder && strncmp(folder, "res://", 6) != 0)) return false;
    question_clear(question);
    question->from = darray_create(char*);
    question->to = darray_create(char*);
    question->needs = darray_create(EDITOR_COPY_NEED);
    ASSET_MOVE* copies = darray_create(ASSET_MOVE);
    for (u32 i = 0; i < count; ++i) {
        char own[VFS_PATH_MAX], to[VFS_PATH_MAX];
        editor_assets_folder_of(files[i], own);
        if (!path_find(files[i], folder ? folder : own, question->to, to)) {
            ui_toast(UI_TOAST_ERROR, "The path would be too long.", 10.0f);
            darray_destroy(copies);
            question_clear(question);
            return false;
        }
        char* kept_from = string_duplicate(files[i]);
        char* kept_to = string_duplicate(to);
        darray_push(question->from, kept_from);
        darray_push(question->to, kept_to);
        const ASSET_MOVE copy = {kept_from, kept_to};
        darray_push(copies, copy);
    }
    asset_files_copy_needs(registry, copies, count, need_add, question);
    darray_destroy(copies);
    for (u32 i = 0; i < darray_length(question->needs); ++i) question->is_asking |= !question->needs[i].is_there;
    engine_request_redraw();
    return question->is_asking || copies_make(editor);
}

b8 editor_file_copy_to(EDITOR* editor, const char* path, const char* folder) {
    char** files = darray_create(char*);
    char* file = string_duplicate(path);
    darray_push(files, file);
    const b8 ok = files_copy(editor, files, folder);
    string_free(file);
    darray_destroy(files);
    return ok;
}

b8 editor_copy_question_answer(EDITOR* editor, b8 copies) {
    if (!editor->copy_question.is_asking) return false;
    editor->copy_question.is_asking = false;
    if (copies) return copies_make(editor);
    question_clear(&editor->copy_question);
    return true;
}

void editor_copy_question_build(EDITOR* editor) {
    EDITOR_COPY_QUESTION* question = &editor->copy_question;
    if (!question->is_asking) return;
    b8 is_open = true;
    char text[VFS_PATH_MAX * 2 + 64];
    if (!ui_modal_begin_key("##asset_copy", "Copy what is needed too?", &is_open)) return;
    if (darray_length(question->from) == 1) snprintf(text, sizeof(text), "'%s' uses other files of the engine. Those with a check get a copy in your project, which it uses then.", editor_assets_name(question->from[0]));
    else snprintf(text, sizeof(text), "These files use others of the engine. Those with a check get a copy in your project, which they use then.");
    ui_paragraph(text);
    u32 asked = 0, chosen = 0;
    for (u32 i = 0; i < darray_length(question->needs); ++i) {
        asked += !question->needs[i].is_there;
        chosen += !question->needs[i].is_there && question->needs[i].is_chosen;
    }
    if (asked > 1) {
        b8 all = chosen == asked;
        snprintf(text, sizeof(text), "All (%u of %u)", chosen, asked);
        if (ui_checkbox_key("##all", text, &all)) for (u32 i = 0; i < darray_length(question->needs); ++i) question->needs[i].is_chosen = all;
    }
    UI_BOX* list = asked > NEEDS_WITHOUT_SCROLL ? ui_scroll_begin("needs", editor_sizes()->font_size * 20.0f) : ui_column_begin("needs");
    list->size[UI_AXIS_X] = UI_GROW(1);
    list->layout.gap = editor_sizes()->gap_small;
    for (u32 i = 0; i < darray_length(question->needs); ++i) {
        EDITOR_COPY_NEED* need = &question->needs[i];
        if (need->is_there) continue;
        ui_push_id_u64(i);
        ui_checkbox_key("##need", need->to + 6, &need->is_chosen);
        snprintf(text, sizeof(text), "For %s. From %s", editor_assets_name(need->user_path), need->path);
        ui_tooltip(text);
        ui_pop_id();
    }
    if (asked > NEEDS_WITHOUT_SCROLL) ui_scroll_end();
    else ui_column_end();
    editor_choices_begin();
    const b8 cancels = ui_button("Cancel"), copies = ui_button_key("copy", UI_ICON_COPY " Copy");
    ui_row_end();
    if ((cancels || copies) && is_open) ui_popup_close();
    ui_modal_end();
    if (copies || cancels || !is_open) editor_copy_question_answer(editor, copies);
}
//END Files

//START What the menus and Ctrl+C, X, V and D do
b8 editor_can_copy(const EDITOR* editor) {
    if (!editor->assets.is_active) return edit_can_copy(&editor->edit);
    const u32 count = editor_assets_selected_count(editor);
    b8 ok = count > 0;
    for (u32 i = 0; i < count && ok; ++i) ok = !editor_code_is_path(editor->assets.selected[i]);  // only assets have copies with IDs
    return ok;
}

b8 editor_can_cut(const EDITOR* editor) {
    return !editor->assets.is_active && edit_can_cut(&editor->edit);
}

// What was copied last counts: copying files forgets the entities.
static b8 has_entities(const EDITOR* editor) {
    return editor->edit.copied && darray_length(editor->edit.copied);
}

b8 editor_can_paste_files(const EDITOR* editor, const char* folder) {
    return !has_entities(editor) && editor->copied_files && darray_length(editor->copied_files) && editor->assets.can_change && strncmp(folder, "res://", 6) == 0;
}

b8 editor_can_paste(const EDITOR* editor) {
    return edit_can_paste(&editor->edit) || editor_can_paste_files(editor, editor->asset_browser.folder);
}

b8 editor_can_duplicate(const EDITOR* editor) {
    if (!editor->assets.is_active) return edit_can_duplicate(&editor->edit);
    const u32 count = editor_assets_selected_count(editor);
    b8 ok = count > 0 && editor->assets.can_change;
    for (u32 i = 0; i < count && ok; ++i) ok = strncmp(editor->assets.selected[i], "res://", 6) == 0;
    return ok;
}

b8 editor_copy(EDITOR* editor) {
    if (!editor->assets.is_active) return edit_copy(&editor->edit);
    if (!editor_can_copy(editor)) return false;
    files_clear(editor);
    edit_copied_clear(&editor->edit);
    if (!editor->copied_files) editor->copied_files = darray_create(char*);
    for (u32 i = 0; i < editor_assets_selected_count(editor); ++i) {
        char* path = string_duplicate(editor->assets.selected[i]);
        darray_push(editor->copied_files, path);
    }
    return true;
}

b8 editor_cut(EDITOR* editor) {
    return editor_can_cut(editor) && edit_cut(&editor->edit);
}

b8 editor_paste(EDITOR* editor) {
    if (!editor_can_paste(editor)) return false;
    return has_entities(editor) ? edit_paste(&editor->edit) : files_copy(editor, editor->copied_files, editor->asset_browser.folder);
}

b8 editor_duplicate(EDITOR* editor) {
    if (!editor_can_duplicate(editor)) return false;
    return editor->assets.is_active ? files_copy(editor, editor->assets.selected, 0) : edit_duplicate(&editor->edit);
}
//END What the menus and Ctrl+C, X, V and D do
#endif  // YUI_YWMAA
