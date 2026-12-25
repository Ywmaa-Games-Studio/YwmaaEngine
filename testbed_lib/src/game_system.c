#include "game_system.h"
#include "game_state.h"

#include <core/event.h>
#include <core/language.h>
#include <core/logger.h>
#include <core/ystring.h>
#include <io/filesystem.h>
#include <stdlib.h>
#include <ui/ui_host.h>
#ifdef YUI_YWMAA
#include <ywmaa_ui_plugin_main.h>
#include "game_ui.h"
#endif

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
        .filter_count = kind == PLATFORM_FILE_DIALOG_FOLDER ? 0 : 2,
        .is_multiple = is_multiple,
        .is_own = system->wants_own,
    };
    u32 request;
    const E_PLATFORM_ERROR_CODE error = platform_file_dialog_open(&config, &request);
    system->message = error == PLATFORM_ERROR_SUCCESS ? 0 : error == PLATFORM_ERROR_UNSUPPORTED ? TEXT_ID("system.unsupported") : TEXT_ID("system.failed");
    if (error != PLATFORM_ERROR_SUCCESS) return;  // perhaps one is open already
    system->dialog = request;
    system->is_saving = is_save;
    system->has_answer = system->save_failed = false;
}
#endif

static const char* const colors_names[] = {"no theme", "light", "dark"};
static const char* const motion_names[] = {"no word on motion", "full motion", "reduced motion"};

static b8 on_event(u16 code, void* sender, void* listener, EVENT_CONTEXT context) {
    TESTBED_GAME_STATE* state = game;
    if (!state) return false;
    GAME_SYSTEM_STATE* system = &state->system;
    const u32 id = context.data.u32[0], what = context.data.u32[1];
    if (code == EVENT_CODE_FILE_DIALOG && id == system->dialog) {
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
        if (system->is_saving && system->path_count) {
            static const char content[] = "Saved by the testbed.\n";
            system->save_failed = !filesystem_write_file(platform_file_dialog_path_get(0), content, sizeof(content) - 1);
        }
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

static const u16 codes[] = {EVENT_CODE_FILE_DIALOG, EVENT_CODE_NOTIFICATION, EVENT_CODE_TRAY, EVENT_CODE_APPEARANCE};

void game_system_setup(APPLICATION* game_instance) {
    game = (TESTBED_GAME_STATE*)game_instance->state;
    for (u32 i = 0; i < sizeof(codes) / sizeof(codes[0]); ++i) event_register(codes[i], 0, on_event);
    game->system.message = game->system.drag_message = 0;  // they were texts of the library before
}

void game_system_remove(APPLICATION* game_instance) {
    for (u32 i = 0; i < sizeof(codes) / sizeof(codes[0]); ++i) event_unregister(codes[i], 0, on_event);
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

// Nothing here asks the system before a button is pressed, not even what it has.
void game_system_build(TESTBED_GAME_STATE* state) {
    GAME_SYSTEM_STATE* system = &state->system;
    appearance_build();
    UI_SIZE column = UI_GROW(1);
    column.min = 170.0f;
    ui_grid_begin("system_buttons", &column, 1)->layout.columns_repeat = true;
    if (ui_button_key(TEXT_KEY("system.open"))) dialog_open(state, PLATFORM_FILE_DIALOG_OPEN, false);
    if (ui_button_key(TEXT_KEY("system.open_several"))) dialog_open(state, PLATFORM_FILE_DIALOG_OPEN, true);
    if (ui_button_key(TEXT_KEY("system.save"))) dialog_open(state, PLATFORM_FILE_DIALOG_SAVE, false);
    if (ui_button_key(TEXT_KEY("system.folder"))) dialog_open(state, PLATFORM_FILE_DIALOG_FOLDER, false);
    if (ui_button_key(TEXT_KEY("system.notify"))) notify(system, false);
    if (system->notification) {
        if (ui_button_key(TEXT_KEY("system.notify_replace"))) notify(system, true);
        if (ui_button_key(TEXT_KEY("system.notify_remove"))) {
            platform_notification_remove(system->notification);
            system->notification = 0;
        }
    }
    if (ui_switch_key(TEXT_KEY("system.tray"), &system->has_tray)) {
        if (system->has_tray) tray_update(state);
        else platform_tray_remove();
    }
    if (platform_window_is_open(state->second_window)) ui_switch_key(TEXT_KEY("system.second_window"), &system->for_second_window);
    else system->for_second_window = false;
    ui_switch_key(TEXT_KEY("system.own_dialog"), &system->wants_own);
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
    if (system->result != PLATFORM_FILE_DIALOG_CHOSEN) return;
    if (system->is_saving) ui_paragraph(system->save_failed ? text_get("system.save_failed") : text_get("system.saved"));
    else ui_paragraph(TEXT_FORMAT(text, "system.chosen", TEXT_COUNT("count", system->path_count)));
    for (u32 i = 0; i < system->path_count && i < GAME_SYSTEM_PATHS_SHOWN; ++i) {
        ui_push_id_u64(i);
        ui_paragraph(system->paths[i]);
        ui_pop_id();
    }
}
#endif
