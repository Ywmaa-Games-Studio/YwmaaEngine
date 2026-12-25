#include "ywmaa_ui_file_dialog.h"

#if UI_SYSTEM_HAS_FILE_DIALOG

#include "core/engine.h"
#include "core/ymemory.h"
#include "input/input.h"
#include "platform/platform_shell.h"
#include "systems/ui_host_system.h"
#include "ui/ui_file_picker.h"
#include "ui/ui_widgets_internal.h"

#include <stdio.h>
#include <string.h>

#define WINDOW_KEY 0xF11ED1A106000000ull  // + the request

_Static_assert((u32)UI_FILE_PICKER_OPEN == PLATFORM_FILE_DIALOG_OPEN && (u32)UI_FILE_PICKER_SAVE == PLATFORM_FILE_DIALOG_SAVE &&
                   (u32)UI_FILE_PICKER_FOLDER == PLATFORM_FILE_DIALOG_FOLDER, "The kinds are the same.");

typedef struct DIALOG {
    struct DIALOG* next;
    u32 request;
    const PLATFORM_FILE_DIALOG_CONFIG* config;
    FOLDER_VIEW* view;
    UI_FILE_PICKER picker;
    UI_FILE_PICKER_FILTER filters[PLATFORM_FILE_FILTERS_MAX];
    b8 is_inside;  // there is no window for it
    // Told by update, because a listener may do anything, such as closing windows.
    E_UI_FILE_PICKER result;
    char* paths;
    u32 path_count;
} DIALOG;

static DIALOG* dialogs = 0;  // the first one asked for is first
static char last_folder[FOLDER_PATH_MAX];

static void slashes_turn(char* text, u64 size, char from, char to) {
#ifdef YPLATFORM_WINDOWS
    for (u64 i = 0; i < size; ++i) {
        if (text[i] == from) text[i] = to;
    }
#else
    (void)text, (void)size, (void)from, (void)to;
#endif
}

static void dialog_free(DIALOG* dialog) {
    folder_view_destroy(dialog->view);
    if (dialog->paths) yfree(dialog->paths);
    yfree(dialog);
}

static DIALOG* dialog_take(u32 request) {
    for (DIALOG** at = &dialogs; *at; at = &(*at)->next) {
        DIALOG* dialog = *at;
        if (dialog->request != request) continue;
        *at = dialog->next;
        return dialog;
    }
    return 0;
}

//START For platform_shell.h
static b8 dialog_open(u32 request, const PLATFORM_FILE_DIALOG_CONFIG* config) {
    DIALOG* dialog = yallocate(sizeof(DIALOG), MEMORY_TAG_UI);
    if (!dialog) return false;
    yzero_memory(dialog, sizeof(DIALOG));
    dialog->request = request;
    dialog->config = config;
    dialog->view = folder_view_create();
    if (!dialog->view) {
        yfree(dialog);
        return false;
    }
    char* folder = dialog->picker.folder;
    snprintf(folder, FOLDER_PATH_MAX, "%s", config->folder && *config->folder ? config->folder : last_folder);
    slashes_turn(folder, strlen(folder), '\\', '/');
    if (!folder[0]) folder_home_get(folder);
    if (!folder[0]) snprintf(folder, FOLDER_PATH_MAX, "/");
    if (config->file_name) snprintf(dialog->picker.name, sizeof(dialog->picker.name), "%s", config->file_name);
    for (u32 i = 0; i < config->filter_count; ++i) dialog->filters[i] = (UI_FILE_PICKER_FILTER){config->filters[i].name, config->filters[i].patterns};
    DIALOG** last = &dialogs;
    while (*last) last = &(*last)->next;
    *last = dialog;
    engine_request_frame();
    return true;
}

static void dialog_close(u32 request) {
    DIALOG* dialog = dialog_take(request);
    if (dialog) dialog_free(dialog);
    engine_request_frame();  // its window goes when it isn't built any more
}

static void dialogs_update(void) {
    for (DIALOG* dialog = dialogs; dialog;) {
        if (dialog->result == UI_FILE_PICKER_NONE) {
            dialog = dialog->next;
            continue;
        }
        dialog_take(dialog->request);
        const b8 is_chosen = dialog->result == UI_FILE_PICKER_CHOSEN;
        if (is_chosen) memcpy(last_folder, dialog->picker.folder, sizeof(last_folder));
        platform_shell_dialog_answered(dialog->request, is_chosen ? PLATFORM_FILE_DIALOG_CHOSEN : PLATFORM_FILE_DIALOG_CANCELLED, dialog->paths, dialog->path_count);
        dialog_free(dialog);
        dialog = dialogs;  // the listener may have opened or cancelled others
    }
}

static const PLATFORM_OWN_DIALOG own_dialog = {dialog_open, dialog_close, dialogs_update};

void ui_file_dialogs_start(void) {
    platform_shell_own_dialog_set(&own_dialog);
}

void ui_file_dialogs_stop(void) {
    platform_shell_own_dialog_set(0);
}
//END For platform_shell.h

//START Building
static const char* title_get(const DIALOG* dialog) {
    if (dialog->config->title && *dialog->config->title) return dialog->config->title;
    switch (dialog->config->kind) {
        case PLATFORM_FILE_DIALOG_SAVE: return ui_word("ui.save_file", "Save a file");
        case PLATFORM_FILE_DIALOG_FOLDER: return ui_word("ui.choose_folder", "Choose a folder");
        default: return ui_word("ui.open_file", "Open a file");
    }
}

static void result_take(DIALOG* dialog, E_UI_FILE_PICKER result) {
    if (result == UI_FILE_PICKER_NONE || dialog->result != UI_FILE_PICKER_NONE) return;
    if (result == UI_FILE_PICKER_CHOSEN) {
        const u64 size = ui_file_picker_paths(&dialog->picker, 0, 0, 0);
        dialog->paths = size ? yallocate(size, MEMORY_TAG_UI) : 0;
        if (dialog->paths) {
            ui_file_picker_paths(&dialog->picker, dialog->paths, size, &dialog->path_count);
            slashes_turn(dialog->paths, size, '/', '\\');
        }
    }
    dialog->result = result;
    engine_request_frame();
}

static void picker_build(DIALOG* dialog) {
    const UI_FILE_PICKER_CONFIG config = {
        .kind = (E_UI_FILE_PICKER_KIND)dialog->config->kind, .is_multiple = dialog->config->is_multiple, .filters = dialog->filters, .filter_count = dialog->config->filter_count, .is_alone = true};
    const UI_FILE_SOURCE source = {dialog->view, folder_view_get, folder_view_places_get, folder_view_folder_create, folder_view_create_state};
    result_take(dialog, ui_file_picker("##picker", &dialog->picker, &config, &source));
}

// False: there can't be a window.
static b8 window_build(DIALOG* dialog, const UI_WINDOWS* windows) {
    const char* title = title_get(dialog);
    const UI_SYSTEM_WINDOW_CONFIG config = {.title = title, .size = {{{820.0f, 540.0f}}}, .min_size = {{{360.0f, 320.0f}}}, .owner = ui_host_window_owner(dialog->config->window)};
    UI_SYSTEM_WINDOW_INFO info;
    if (!windows->begin(windows->user_data, WINDOW_KEY + dialog->request, &config, &info)) return false;
    const UI_THEME* theme = ui_theme_get();
    UI_BOX* root = ui_box_begin("##file_dialog", 0);
    root->layout.axis = UI_AXIS_Y;
    root->size[UI_AXIS_X] = root->size[UI_AXIS_Y] = UI_GROW(1);
    root->style.background = theme->panel_background;
    if (info.close_requested) result_take(dialog, UI_FILE_PICKER_CANCELLED);
    if (info.needs_title_bar && ui_system_title_bar(windows, title, ui_direction_get() == UI_DIRECTION_RTL)) result_take(dialog, UI_FILE_PICKER_CANCELLED);
    UI_BOX* body = ui_box_begin("##body", 0);
    body->layout.axis = UI_AXIS_Y;
    body->layout.padding = UI_EDGES_ALL(theme->padding);
    body->size[UI_AXIS_X] = body->size[UI_AXIS_Y] = UI_GROW(1);
    picker_build(dialog);
    ui_box_end();
    ui_box_end();
    if (info.needs_title_bar && !info.is_maximized) ui_system_edges(windows, info.size);
    windows->end(windows->user_data);
    return true;
}

void ui_file_dialogs_windows_build(const UI_WINDOWS* windows) {
    for (DIALOG* dialog = dialogs; dialog; dialog = dialog->next) {
        if (dialog->is_inside || dialog->result != UI_FILE_PICKER_NONE) continue;
        if (!windows || input_xr_active() || !window_build(dialog, windows)) dialog->is_inside = true;
    }
}

void ui_file_dialogs_inside_build(void) {
    // One after another.
    DIALOG* dialog = dialogs;
    while (dialog && (!dialog->is_inside || dialog->result != UI_FILE_PICKER_NONE)) dialog = dialog->next;
    if (!dialog) return;
    b8 is_open = true;
    if (!ui_modal_begin_key("##own_file_dialog", title_get(dialog), &is_open)) return;
    UI_BOX* box = ui_box_parent();
    box->size[UI_AXIS_X].max = 860.0f;
    box->size[UI_AXIS_Y] = UI_GROW(1);
    box->size[UI_AXIS_Y].max = 580.0f;
    ui_push_id_u64(dialog->request);
    picker_build(dialog);
    ui_pop_id();
    if (!is_open) result_take(dialog, UI_FILE_PICKER_CANCELLED);
    if (dialog->result != UI_FILE_PICKER_NONE && is_open) ui_popup_close();
    ui_modal_end();
}
//END Building
#endif
