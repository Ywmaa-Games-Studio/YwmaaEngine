#include "game_system.h"
#include "game_state.h"

#include <core/event.h>
#include <core/language.h>
#include <core/logger.h>
#include <core/ymemory.h>
#include <core/ystring.h>
#include <io/filesystem.h>
#include <platform/platform.h>
#include <stdlib.h>
#include <string.h>
#include <ui/ui_host.h>
#ifdef YUI_YWMAA
#include <ywmaa_ui_plugin_main.h>
#include "game_ui.h"
#endif

#define PURPOSE_FIRST 1  // PLATFORM_FILE_DIALOG_CONFIG.purpose, with the kind of dialog added

typedef enum E_TRAY_ITEM { TRAY_DARK = 1, TRAY_NOTIFY, TRAY_QUIT, TRAY_NOTHING } E_TRAY_ITEM;

static TESTBED_GAME_STATE* game = 0;

//START Tray
#define ICON_SIZE 32

// A round button, blue in the dark theme and orange in the light one.
static void icon_draw(u8* pixels, b8 is_dark) {
    for (i32 i = 0; i < ICON_SIZE * ICON_SIZE; ++i) {
        const i32 x = i % ICON_SIZE * 2 + 1 - ICON_SIZE, y = i / ICON_SIZE * 2 + 1 - ICON_SIZE;
        const i32 distance = x * x + y * y;
        const b8 is_inside = distance < 30 * 30, is_dot = distance < 13 * 13;
        pixels[i * 4 + 0] = is_dot ? 255 : is_dark ? 60 : 240;
        pixels[i * 4 + 1] = is_dot ? 255 : is_dark ? 130 : 140;
        pixels[i * 4 + 2] = is_dot ? 255 : is_dark ? 240 : 40;
        pixels[i * 4 + 3] = is_inside ? 255 : 0;
    }
}

static void tray_update(TESTBED_GAME_STATE* state) {
    GAME_SYSTEM_STATE* system = &state->system;
    u8 icon[ICON_SIZE * ICON_SIZE * 4];
    icon_draw(icon, state->ui_dark_theme);
    const PLATFORM_TRAY_ITEM items[] = {
        {text_get("general.dark"), TRAY_DARK, .is_checked = state->ui_dark_theme},
        {text_get("system.notify"), TRAY_NOTIFY},
        {0},
        {text_get("system.disabled"), TRAY_NOTHING, .is_disabled = true},
        {text_get("system.quit"), TRAY_QUIT},
    };
    const PLATFORM_TRAY_CONFIG config = {text_get("system.tooltip"), icon, ICON_SIZE, ICON_SIZE, items, sizeof(items) / sizeof(items[0])};
    if (platform_tray_set(&config) != PLATFORM_ERROR_SUCCESS) {
        system->has_tray = false;
        system->message = TEXT_ID("system.unsupported");
        return;
    }
    system->tray_is_dark = state->ui_dark_theme;
    system->tray_language = language_current();
}

void game_system_update(TESTBED_GAME_STATE* state) {
    const GAME_SYSTEM_STATE* system = &state->system;
    if (system->has_tray && (system->tray_is_dark != state->ui_dark_theme || system->tray_language != language_current())) tray_update(state);
}
//END Tray

static void notify(GAME_SYSTEM_STATE* system, b8 replaces) {
    char text[256];
    system->notification_count++;
    const PLATFORM_NOTIFICATION notification = {
        .title = text_get("system.note_title"),
        .text = TEXT_FORMAT(text, "system.note_text", TEXT_COUNT("count", system->notification_count)),
        .replaces = replaces ? system->notification : 0,
    };
    const E_PLATFORM_ERROR_CODE error = platform_notification_show(&notification, &system->notification);
    system->message = error == PLATFORM_ERROR_SUCCESS ? 0 : TEXT_ID("system.unsupported");
}

#ifdef YUI_YWMAA
static void dialog_open(TESTBED_GAME_STATE* state, E_PLATFORM_FILE_DIALOG kind, b8 is_multiple) {
    GAME_SYSTEM_STATE* system = &state->system;
    const PLATFORM_FILE_FILTER open_filters[] = {{text_get("system.pictures"), "*.png;*.jpg;*.jpeg"}, {text_get("system.all_files"), "*"}};
    const PLATFORM_FILE_FILTER save_filters[] = {{text_get("system.text_files"), "*.txt"}, {text_get("system.all_files"), "*"}};
    const b8 is_save = kind == PLATFORM_FILE_DIALOG_SAVE;
    const PLATFORM_FILE_DIALOG_CONFIG config = {
        .kind = kind,
        .window = system->for_second_window ? state->second_window : PLATFORM_WINDOW_NONE,
        .title = is_save ? text_get("system.save") : kind == PLATFORM_FILE_DIALOG_FOLDER ? text_get("system.folder") : text_get("system.open"),
        .file_name = is_save ? text_get("system.file_name") : 0,
        .filters = is_save ? save_filters : open_filters,
#if defined(YPLATFORM_ANDROID)  // its dialog has no list of filters: with "all files" among them it would show them all
        .filter_count = kind == PLATFORM_FILE_DIALOG_FOLDER ? 0 : 1,
#else
        .filter_count = kind == PLATFORM_FILE_DIALOG_FOLDER ? 0 : 2,
#endif
        .is_multiple = is_multiple,
        .is_own = system->wants_own,
        .purpose = PURPOSE_FIRST + kind,
    };
    u32 request;
    const E_PLATFORM_ERROR_CODE error = platform_file_dialog_open(&config, &request);
    system->message = error == PLATFORM_ERROR_SUCCESS ? 0 : error == PLATFORM_ERROR_UNSUPPORTED ? TEXT_ID("system.unsupported") : TEXT_ID("system.failed");
    if (error != PLATFORM_ERROR_SUCCESS) return;  // perhaps one is open already
    system->dialog = request;
    system->kind = kind;
    system->has_answer = false;
}
#endif

//START What was chosen
#define READ_PART (4u * 1024 * 1024)

static void read_stop(GAME_SYSTEM_STATE* system) {
    filesystem_read_cancel(system->read_request);
    if (system->read_path) yfree(system->read_path);
    if (system->read_buffer) yfree(system->read_buffer);
    system->read_path = 0;
    system->read_buffer = 0;
    system->read_request = 0;
}

static void read_next(GAME_SYSTEM_STATE* system) {
    const u64 left = system->read_size - system->read_done;
    system->read_failed = !filesystem_read_async(system->read_path, system->read_done, left < READ_PART ? left : READ_PART, system->read_buffer, &system->read_request);
}

static u64 sum_add(u64 sum, const u8* bytes, u64 count) {
    for (u64 i = 0; i < count; ++i) sum = (sum ^ bytes[i]) * 1099511628211ull;  // FNV-1a
    return sum;
}

// Part after part, so that a big file needs little memory and stops no frame.
static void read_begin(GAME_SYSTEM_STATE* system, const char* path) {
    const u64 length = strlen(path) + 1;
    system->read_path = yallocate_aligned(length, 16, MEMORY_TAG_GAME);
    system->read_buffer = yallocate_aligned(READ_PART, 16, MEMORY_TAG_GAME);
    memcpy(system->read_path, path, length);
    system->read_done = 0;
    system->read_sum = 14695981039346656037ull;
    system->read_start = platform_get_absolute_time();
    system->read_failed = !filesystem_file_size(path, &system->read_size);
    if (!system->read_failed) read_next(system);
}

static void read_go_on(GAME_SYSTEM_STATE* system, b8 is_read, u64 count) {
    system->read_request = 0;
    system->read_sum = sum_add(system->read_sum, system->read_buffer, count);
    system->read_done += count;
    system->read_failed = !is_read;
    if (is_read && count && system->read_done < system->read_size) {
        read_next(system);
        return;
    }
    PRINT_INFO("%s %llu of %llu bytes in %.2f s, sum %016llx: %s", is_read ? "Read" : "Couldn't read all:", (unsigned long long)system->read_done,
               (unsigned long long)system->read_size, platform_get_absolute_time() - system->read_start, (unsigned long long)system->read_sum, system->read_path);
}

static b8 folder_count(const FILESYSTEM_ENTRY* entry, void* user) {
    GAME_SYSTEM_STATE* system = user;
    if (entry->is_folder) system->folder_folders++;
    else system->folder_files++;
    if (system->folder_files + system->folder_folders <= 20) PRINT_INFO("  %s%s, %llu bytes", entry->name, entry->is_folder ? "/" : "", (unsigned long long)entry->size);
    return true;
}

static void folder_look(GAME_SYSTEM_STATE* system, const char* path) {
    system->folder_files = system->folder_folders = 0;
    system->folder_is_writable = filesystem_is_writable(path);
    system->read_failed = !filesystem_visit(path, folder_count, system);
    PRINT_INFO("The folder has %u files and %u folders, and can%s be written.", system->folder_files, system->folder_folders, system->folder_is_writable ? "" : "'t");
}

static void save(GAME_SYSTEM_STATE* system, const char* path) {
    static const char content[] = "Saved by the testbed.\n";
    const b8 is_taken = filesystem_write_file(path, content, sizeof(content) - 1);
    // Where the user's files have no paths, it is only saved when the event says so.
    system->save = !is_taken ? GAME_SYSTEM_SAVE_FAILED : filesystem_is_picked(path) ? GAME_SYSTEM_SAVE_WAITING : GAME_SYSTEM_SAVE_DONE;
}

static void chosen_use(GAME_SYSTEM_STATE* system) {
    const char* path = platform_file_dialog_path_get(0);
    if (system->kind == PLATFORM_FILE_DIALOG_SAVE) save(system, path);
    else if (system->kind == PLATFORM_FILE_DIALOG_FOLDER) folder_look(system, path);
    else read_begin(system, path);
}
//END What was chosen

static const char* const colors_names[] = {"no theme", "light", "dark"};
static const char* const motion_names[] = {"no word on motion", "full motion", "reduced motion"};

static b8 on_event(u16 code, void* sender, void* listener, EVENT_CONTEXT context) {
    TESTBED_GAME_STATE* state = game;
    if (!state) return false;
    GAME_SYSTEM_STATE* system = &state->system;
    const u32 id = context.data.u32[0], what = context.data.u32[1];
    const u32 purpose = context.data.u32[3];
    // Android may have ended the program while the dialog was open. Then only the purpose is known.
    if (code == EVENT_CODE_FILE_DIALOG && purpose >= PURPOSE_FIRST && purpose <= PURPOSE_FIRST + PLATFORM_FILE_DIALOG_FOLDER) {
        if (id != system->dialog) PRINT_INFO("This dialog was opened before the program was started again.");
        read_stop(system);
        for (u32 i = 0; i < system->path_count && i < GAME_SYSTEM_PATHS_SHOWN; ++i) filesystem_release(system->paths[i]);
        system->kind = (E_PLATFORM_FILE_DIALOG)(purpose - PURPOSE_FIRST);
        system->save = GAME_SYSTEM_SAVE_NONE;
        system->read_failed = false;
        system->dialog = 0;
        system->has_answer = true;
        system->result = (E_PLATFORM_FILE_DIALOG_RESULT)what;
        system->path_count = context.data.u32[2];
        PRINT_INFO("File dialog: %s, %u paths.", what == PLATFORM_FILE_DIALOG_CHOSEN ? "chosen" : what == PLATFORM_FILE_DIALOG_CANCELLED ? "cancelled" : "failed", system->path_count);
        for (u32 i = 0; i < system->path_count; ++i) {
            const char* path = platform_file_dialog_path_get(i);
            PRINT_INFO("  %s", path);
            if (i < GAME_SYSTEM_PATHS_SHOWN) string_format(system->paths[i], "%.500s", path);
        }
        if (system->path_count) chosen_use(system);
    } else if (code == EVENT_CODE_FILE_READ && id == system->read_request) {
        read_go_on(system, what != 0, context.data.u64[1]);
    } else if (code == EVENT_CODE_FILE_SAVED) {
        static const char* const names[] = {"saved", "handed to the browser", "failed"};
        PRINT_INFO("File %s: %s", names[id], filesystem_saved_path_get());
        system->save = id == FILE_SAVE_DONE ? GAME_SYSTEM_SAVE_DONE : id == FILE_SAVE_HANDED_OVER ? GAME_SYSTEM_SAVE_HANDED_OVER : GAME_SYSTEM_SAVE_FAILED;
    } else if (code == EVENT_CODE_NOTIFICATION && id == system->notification) {
        static const char* const names[] = {"clicked", "closed", "failed"};
        PRINT_INFO("Notification: %s.", names[what]);
        if (what == PLATFORM_NOTIFICATION_CLICKED) system->notification_clicks++;
        if (what == PLATFORM_NOTIFICATION_FAILED) system->message = TEXT_ID("system.unsupported");
        if (what != PLATFORM_NOTIFICATION_CLICKED) system->notification = 0;
    } else if (code == EVENT_CODE_TRAY) {
        PRINT_INFO("Tray: %u.", id);
        if (id == 0) system->message = TEXT_ID("system.tray_clicked");
        if (id == TRAY_NOTIFY) notify(system, false);
        if (id == TRAY_QUIT) event_fire(EVENT_CODE_APPLICATION_QUIT, 0, (EVENT_CONTEXT){0});
#ifdef YUI_YWMAA
        if (id == TRAY_DARK) game_ui_theme_choose(state, !state->ui_dark_theme);
#endif
    } else if (code == EVENT_CODE_APPEARANCE) {
        const PLATFORM_APPEARANCE now = platform_appearance_get();
        PRINT_INFO("The system: %s, %s.", colors_names[now.colors], motion_names[now.motion]);
    }
    return false;
}

static const u16 codes[] = {EVENT_CODE_FILE_DIALOG, EVENT_CODE_NOTIFICATION, EVENT_CODE_TRAY, EVENT_CODE_APPEARANCE, EVENT_CODE_FILE_SAVED, EVENT_CODE_FILE_READ};

void game_system_setup(APPLICATION* game_instance) {
    game = (TESTBED_GAME_STATE*)game_instance->state;
    for (u32 i = 0; i < sizeof(codes) / sizeof(codes[0]); ++i) event_register(codes[i], 0, on_event);
    game->system.message = game->system.drag_message = 0;  // they were texts of the library before
}

void game_system_remove(APPLICATION* game_instance) {
    for (u32 i = 0; i < sizeof(codes) / sizeof(codes[0]); ++i) event_unregister(codes[i], 0, on_event);
    if (game) read_stop(&game->system);
    game = 0;
}

#ifdef YUI_YWMAA
static void appearance_build(void) {
    b8 follows = ui_theme_follows_system();
    if (ui_switch_key(TEXT_KEY("system.follow"), &follows)) {
        const UI_THEME light = game_ui_theme_get(false), dark = game_ui_theme_get(true);
        if (follows) ui_theme_follow_system(&light, &dark);
        else ui_theme_follow_stop();
    }
    if (!follows) return;
    static const char* const colors[] = {TEXT_ID("system.colors_unknown"), TEXT_ID("system.colors_light"), TEXT_ID("system.colors_dark")};
    static const char* const motion[] = {TEXT_ID("system.motion_unknown"), TEXT_ID("system.motion_full"), TEXT_ID("system.motion_reduced")};
    const PLATFORM_APPEARANCE now = platform_appearance_get();
    char text[256];
    ui_paragraph(now.is_checking ? text_get("system.asking") : TEXT_FORMAT(text, "system.says", TEXT_STRING("theme", text_get(colors[now.colors])), TEXT_STRING("motion", text_get(motion[now.motion]))));
    ui_progress("##moves", -1.0f);
}

//START Dragging out
#define DRAG_TYPE_TEXT 0x54455854u

static const char* temporary_folder(void) {
    static const char* const names[] = {"TMPDIR", "TEMP", "TMP"};
    for (u32 i = 0; i < 3; ++i) if (getenv(names[i])) return getenv(names[i]);
    return "/tmp";
}

static void drag_files_name(GAME_SYSTEM_STATE* system) {
    static const char* const names[2] = {"YwmaaEngine a file.txt", "YwmaaEngine \xD9\x85\xD9\x84\xD9\x81 \xD9\x84\xD9\x84\xD8\xAA\xD8\xAC\xD8\xB1\xD8\xA8\xD8\xA9.txt"};
    for (u32 i = 0; i < 2; ++i) string_format(system->drag_files[i], "%.400s/%s", temporary_folder(), names[i]);
}

static void drag_ended(GAME_SYSTEM_STATE* system, u32 result) {
    if (!result) return;
    system->is_dragging = (result & UI_DRAG_OUT_ACTIVE) != 0;
    system->drag_message = (result & UI_DRAG_OUT_ACTIVE) ? TEXT_ID("system.drag_active") : (result & UI_DRAG_OUT_COPIED) ? TEXT_ID("system.drag_copied")
                         : (result & UI_DRAG_OUT_DROPPED) ? TEXT_ID("system.drag_dropped") : TEXT_ID("system.drag_cancelled");
    if (!(result & UI_DRAG_OUT_ACTIVE)) PRINT_INFO("Dragged out: %s.", (result & UI_DRAG_OUT_COPIED) ? "copied" : (result & UI_DRAG_OUT_DROPPED) ? "dropped" : "cancelled");
}

void game_system_drag_build(void) {
    if (!game) return;
    GAME_SYSTEM_STATE* system = &game->system;
    if (!system->drag_files[0][0]) drag_files_name(system);
    UI_SIZE column = UI_GROW(1);
    column.min = 170.0f;
    ui_grid_begin("##drag_out", &column, 1)->layout.columns_repeat = true;
    ui_button_key(TEXT_KEY("system.drag_files"));
    const char* const files[2] = {system->drag_files[0], system->drag_files[1]};
    const u32 result = ui_drag_out(ui_last_box(), &(UI_DRAG_OUT_CONTENT){.files = files, .file_count = 2});
    if ((result & UI_DRAG_OUT_ACTIVE) && !system->is_dragging) {
        // They have to be there when they are dropped, not before.
        static const char content[] = "Dragged out of the testbed.\n";
        for (u32 i = 0; i < 2; ++i) filesystem_write_file(files[i], content, sizeof(content) - 1);
    }
    drag_ended(system, result);
    ui_button_key(TEXT_KEY("system.drag_text"));
    drag_ended(system, ui_drag_out(ui_last_box(), &(UI_DRAG_OUT_CONTENT){.text = text_get("system.drag_content"), .payload_type = DRAG_TYPE_TEXT, .item_id = 1}));
    ui_grid_end();

    const UI_THEME* theme = ui_theme_get();
    UI_BOX* target = ui_column_begin("##drag_target");
    target->size[UI_AXIS_X] = UI_GROW(1);
    target->layout.padding = UI_EDGES_ALL(10);
    target->style.background = theme->button;
    target->style.corner_radius = theme->corner_radius;
    const b8 is_over = ui_drop_target_is_over(target, DRAG_TYPE_TEXT);
    u64 item = 0;
    if (ui_drop_target(target, DRAG_TYPE_TEXT, &item)) system->own_drops++;
    char text[256];
    ui_paragraph(is_over ? text_get("system.drag_over") : TEXT_FORMAT(text, "system.drag_here", TEXT_COUNT("count", system->own_drops)));
    ui_column_end();
    ui_paragraph(text_get(system->drag_message ? system->drag_message : TEXT_ID("system.drag_none")));
}
//END Dragging out

static const char* const save_texts[] = {0, TEXT_ID("system.saving"), TEXT_ID("system.saved"), TEXT_ID("system.handed_over"), TEXT_ID("system.save_failed")};

static void chosen_build(GAME_SYSTEM_STATE* system) {
    char text[256];
    if (system->save) ui_paragraph(text_get(save_texts[system->save]));
    if (system->kind != PLATFORM_FILE_DIALOG_SAVE) ui_paragraph(TEXT_FORMAT(text, "system.chosen", TEXT_COUNT("count", system->path_count)));
    for (u32 i = 0; i < system->path_count && i < GAME_SYSTEM_PATHS_SHOWN; ++i) {
        ui_push_id_u64(i);
        ui_paragraph(system->paths[i]);
        ui_pop_id();
    }
    if (system->read_failed) {
        ui_paragraph(text_get("system.read_failed"));
    } else if (system->kind == PLATFORM_FILE_DIALOG_OPEN && system->read_path) {
        ui_paragraph(TEXT_FORMAT(text, "system.read", TEXT_NUMBER("done", system->read_done), TEXT_NUMBER("size", system->read_size)));
        if (system->read_done < system->read_size) ui_progress("##read", (f32)((f64)system->read_done / (f64)system->read_size));
    } else if (system->kind == PLATFORM_FILE_DIALOG_FOLDER) {
        ui_paragraph(TEXT_FORMAT(text, "system.in_folder", TEXT_COUNT("count", system->folder_files + system->folder_folders)));
        if (!system->folder_is_writable) {
            ui_paragraph(text_get("system.read_only"));
        } else if (ui_button_key(TEXT_KEY("system.save_in_folder"))) {
            char path[1024];
            string_format(path, "%.500s/%.200s", system->paths[0], text_get("system.file_name"));
            save(system, path);
        }
    }
}

// Whether a button makes sense. Nothing here asks the system before one is pressed, not even what it has, because that
// starts the connection to it on Linux. Web and Android know it without asking.
#if defined(YPLATFORM_WEB) || defined(YPLATFORM_ANDROID)
static b8 system_has(E_PLATFORM_SHELL_FEATURE feature) { return platform_shell_support_get(feature) != PLATFORM_SHELL_UNSUPPORTED; }
static b8 dialog_has(E_PLATFORM_FILE_DIALOG kind) { return platform_file_dialog_has(kind); }
#define HAS_OWN_DIALOG false
#else
static b8 system_has(E_PLATFORM_SHELL_FEATURE feature) { return true; }
static b8 dialog_has(E_PLATFORM_FILE_DIALOG kind) { return true; }
#define HAS_OWN_DIALOG true
#endif

void game_system_build(TESTBED_GAME_STATE* state) {
    GAME_SYSTEM_STATE* system = &state->system;
    appearance_build();
    UI_SIZE column = UI_GROW(1);
    column.min = 170.0f;
    ui_grid_begin("system_buttons", &column, 1)->layout.columns_repeat = true;
    if (dialog_has(PLATFORM_FILE_DIALOG_OPEN) && ui_button_key(TEXT_KEY("system.open"))) dialog_open(state, PLATFORM_FILE_DIALOG_OPEN, false);
    if (dialog_has(PLATFORM_FILE_DIALOG_OPEN) && ui_button_key(TEXT_KEY("system.open_several"))) dialog_open(state, PLATFORM_FILE_DIALOG_OPEN, true);
    if (dialog_has(PLATFORM_FILE_DIALOG_SAVE) && ui_button_key(TEXT_KEY("system.save"))) dialog_open(state, PLATFORM_FILE_DIALOG_SAVE, false);
    if (dialog_has(PLATFORM_FILE_DIALOG_FOLDER) && ui_button_key(TEXT_KEY("system.folder"))) dialog_open(state, PLATFORM_FILE_DIALOG_FOLDER, false);
    if (system_has(PLATFORM_SHELL_NOTIFICATION) && ui_button_key(TEXT_KEY("system.notify"))) notify(system, false);
    if (system->notification) {
        if (ui_button_key(TEXT_KEY("system.notify_replace"))) notify(system, true);
        if (ui_button_key(TEXT_KEY("system.notify_remove"))) {
            platform_notification_remove(system->notification);
            system->notification = 0;
        }
    }
    if (system_has(PLATFORM_SHELL_TRAY) && ui_switch_key(TEXT_KEY("system.tray"), &system->has_tray)) {
        if (system->has_tray) tray_update(state);
        else platform_tray_remove();
    }
    if (platform_window_is_open(state->second_window)) ui_switch_key(TEXT_KEY("system.second_window"), &system->for_second_window);
    else system->for_second_window = false;
    if (HAS_OWN_DIALOG) ui_switch_key(TEXT_KEY("system.own_dialog"), &system->wants_own);
    if (system->dialog && ui_button_key(TEXT_KEY("system.cancel"))) platform_file_dialog_cancel(system->dialog);
    ui_grid_end();
    game_system_drag_build();

    char text[256];
    if (system->message) ui_paragraph(text_get(system->message));
    if (system->dialog) ui_paragraph(text_get("system.dialog_open"));
    if (system->notification_clicks) ui_paragraph(TEXT_FORMAT(text, "system.clicks", TEXT_COUNT("count", system->notification_clicks)));
    if (!system->has_answer) return;
    if (system->result == PLATFORM_FILE_DIALOG_CANCELLED) ui_paragraph(text_get("system.cancelled"));
    if (system->result == PLATFORM_FILE_DIALOG_FAILED) ui_paragraph(text_get("system.failed"));
    if (system->result == PLATFORM_FILE_DIALOG_CHOSEN) chosen_build(system);
}
#endif
