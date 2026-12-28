#include "editor_play.h"

#ifdef YUI_YWMAA
#include "editor_internal.h"

#include <assets/asset_registry.h>
#include <core/engine.h>
#include <core/ystring.h>
#include <platform/platform.h>
#include <platform/platform_process.h>
#include <scene/scene_file.h>
#include <systems/resource_system.h>
#include <ui/ui_core.h>
#include <ui/ui_icons.h>
#include <ui/ui_widgets.h>

#include <stdio.h>
#include <string.h>

#define STOP_SECONDS 3.0
#define MARK "[game] "

b8 editor_play_is_there(const EDITOR* editor) {
    return editor->has_project && !editor->is_embedded && editor->play.program[0];
}

b8 editor_play_is_running(const EDITOR* editor) {
    return editor->play.state != EDITOR_PLAY_NONE;
}

static void tell(EDITOR* editor, E_LOG_LEVEL level, const char* text) {
    char line[512];
    snprintf(line, sizeof(line), MARK "%s", text);
    editor_console_line_add(&editor->console, level, line);
    engine_request_redraw();
}

//START What it prints
// Colors are for terminals. The text can stay where it is, as it only gets shorter.
static void colors_remove(char* text) {
    char* out = text;
    for (const char* c = text; *c; ++c) {
        if (c[0] != '\033' || c[1] != '[') {
            *out++ = *c;
            continue;
        }
        for (c += 2; *c && ((u8)*c < 0x40 || (u8)*c > 0x7E); ++c) {}
        if (!*c) break;
    }
    *out = 0;
}

static void on_line(const char* text, void* user) {
    static const struct {
        const char* mark;
        E_LOG_LEVEL level;
    } levels[] = {{"[ERROR]: ", LOG_LEVEL_ERROR}, {"[WARN]:  ", LOG_LEVEL_WARNING}, {"[INFO]:  ", LOG_LEVEL_INFO}, {"[DEBUG]: ", LOG_LEVEL_DEBUG}, {"[TRACE]: ", LOG_LEVEL_TRACE}};
    // What a crash prints, which has no level.
    static const char* const crashes[] = {"Segmentation fault", "Bus error", "Illegal instruction", "Arithmetic exception", "panic:", "thread "};
    EDITOR* editor = user;
    EDITOR_PLAY* play = &editor->play;
    char line[2304];
    snprintf(line, sizeof(line), MARK "%s", text);
    char* own = line + sizeof(MARK) - 1;
    colors_remove(own);
    if (!own[0]) return;
    const char* message = own;
    b8 is_marked = false;
    for (u32 i = 0; i < sizeof(levels) / sizeof(levels[0]) && !is_marked; ++i) {
        const u64 length = strlen(levels[i].mark);
        if (strncmp(own, levels[i].mark, length) != 0) continue;
        play->level = levels[i].level;
        message = own + length;
        is_marked = true;
    }
    for (u32 i = 0; i < sizeof(crashes) / sizeof(crashes[0]) && !is_marked; ++i) {
        if (strncmp(own, crashes[i], strlen(crashes[i])) != 0) continue;
        play->level = LOG_LEVEL_ERROR;
        if (!play->crash[0]) snprintf(play->crash, sizeof(play->crash), "%.250s", own);
        break;
    }
    if (play->level == LOG_LEVEL_ERROR && !play->first_error[0]) snprintf(play->first_error, sizeof(play->first_error), "%.250s", message);
    editor_console_line_add(&editor->console, play->level, line);
    engine_request_redraw();
}
//END What it prints

//START Starting and ending
static void process_start(EDITOR* editor);

static void on_end(i32 code, void* user) {
    EDITOR* editor = user;
    EDITOR_PLAY* play = &editor->play;
    const b8 was_stopped = play->state == EDITOR_PLAY_STOPS;
    play->process = 0;
    play->state = EDITOR_PLAY_NONE;
    if (code == 0 || was_stopped) {
        tell(editor, LOG_LEVEL_INFO, was_stopped ? "Stopped." : "Ended.");
    } else {
        char how[320], text[640];
        if (code < 0 && play->crash[0]) snprintf(how, sizeof(how), "It crashed: %s.", play->crash);
        else platform_process_end_text(code, how, sizeof(how));
        tell(editor, LOG_LEVEL_ERROR, how);
        play->failed = true;
        snprintf(text, sizeof(text), "The game has ended. %s%s%s", how, play->first_error[0] && !play->crash[0] ? " First error: " : "", play->crash[0] ? "" : play->first_error);
        ui_toast(UI_TOAST_ERROR, text, 10.0f);
        ui_dock_show(&editor->dock, EDITOR_PANE_CONSOLE);
    }
    if (play->starts_again) process_start(editor);
}

static void process_start(EDITOR* editor) {
    EDITOR_PLAY* play = &editor->play;
    play->starts_again = play->failed = false;
    play->first_error[0] = play->crash[0] = 0;
    play->level = LOG_LEVEL_INFO;
    if (editor->game_lib.process) {
        play->state = EDITOR_PLAY_WAITS;
        tell(editor, LOG_LEVEL_INFO, "Starts when the game library is built.");
        return;
    }
    char id[UUID_TEXT_SIZE];
    const char* arguments[8] = {play->program, "--run", editor->project.path};
    u32 count = 3;
    if (asset_id_is_valid(play->scene)) {
        asset_id_to_string(play->scene, id);
        arguments[count++] = "--scene";
        arguments[count++] = id;
    }
    if (play->view[0]) {
        arguments[count++] = "--view";
        arguments[count++] = play->view;
    }
    const PLATFORM_PROCESS_CONFIG config = {.arguments = arguments, .on_line = on_line, .on_end = on_end, .user = editor};
    if (platform_process_start(&config, &play->process) != PLATFORM_ERROR_SUCCESS) {
        play->state = EDITOR_PLAY_NONE;
        ui_toast(UI_TOAST_ERROR, "The game couldn't be started. The console may say why.", 0.0f);
        return;
    }
    play->state = EDITOR_PLAY_RUNS;
    // The entry scene may have been moved, and then only the registry knows where it is.
    ASSET_INFO info;
    const char* path = asset_id_is_valid(play->scene) ? editor->scene_io.path : editor->project.entry_scene_path;
    if (!asset_id_is_valid(play->scene) && resource_system_registry() && asset_registry_get(resource_system_registry(), editor->project.entry_scene, &info)) path = info.path;
    char text[VFS_PATH_MAX + 32];
    snprintf(text, sizeof(text), "Plays %s.", path);
    tell(editor, LOG_LEVEL_INFO, text);
    if (editor->game_lib.build_error[0]) tell(editor, LOG_LEVEL_WARNING, "The game library couldn't be built. The last one that could is used.");
}

void editor_play_start(EDITOR* editor, b8 is_open_scene) {
    EDITOR_PLAY* play = &editor->play;
    if (!editor_play_is_there(editor)) return;
    // The game reads the project's file.
    editor_project_save(editor);
    const ASSET_ID open = editor->edit.tree ? scene_file_id_get(editor->edit.tree, editor->edit.root) : ASSET_ID_NONE;
    if (!is_open_scene && !asset_id_is_valid(editor->project.entry_scene) && !editor->project.entry_scene_path[0]) {
        ui_toast(UI_TOAST_WARNING, "The project has no entry scene. Choose one in the Project pane, or play the open scene with F6.", 8.0f);
        return;
    }
    if (is_open_scene && !asset_id_is_valid(open)) {
        ui_toast(UI_TOAST_WARNING, "The open scene has no ID, so it can't be played. Save it first.", 0.0f);
        return;
    }
    play->scene = is_open_scene ? open : ASSET_ID_NONE;
    play->view[0] = 0;
    if (editor->viewport.has_view && (is_open_scene || asset_id_equal(open, editor->project.entry_scene))) {
        const VIEWPORT_PLACE place = panel_viewport_place_get(&editor->viewport);
        const Camera camera = panel_viewport_place_camera(&editor->viewport, &place);
        const Vector3 p = camera.position, r = camera.euler_rotation;
        snprintf(play->view, sizeof(play->view), "%g %g %g %g %g", (f64)p.x, (f64)p.y, (f64)p.z, (f64)r.x, (f64)r.y);
    }
    if (!play->process) {
        process_start(editor);
        return;
    }
    play->starts_again = true;
    if (play->state != EDITOR_PLAY_STOPS) editor_play_stop(editor);
    play->starts_again = true;
}

static void process_kill(EDITOR* editor, const char* why) {
    EDITOR_PLAY* play = &editor->play;
    platform_process_stop(play->process);
    play->process = 0;
    play->state = EDITOR_PLAY_NONE;
    tell(editor, LOG_LEVEL_WARNING, why);
    if (play->starts_again) process_start(editor);
}

void editor_play_stop(EDITOR* editor) {
    EDITOR_PLAY* play = &editor->play;
    play->starts_again = false;
    if (play->state == EDITOR_PLAY_WAITS) {
        play->state = EDITOR_PLAY_NONE;
        tell(editor, LOG_LEVEL_INFO, "Stopped.");
    } else if (play->state == EDITOR_PLAY_STOPS) {
        process_kill(editor, "Stopped at once.");
    } else if (play->state == EDITOR_PLAY_RUNS) {
        platform_process_quit_ask(play->process);
        play->state = EDITOR_PLAY_STOPS;
        play->stop_time = platform_get_absolute_time();
    }
    engine_request_redraw();
}

void editor_play_close(EDITOR* editor) {
    EDITOR_PLAY* play = &editor->play;
    platform_process_stop(play->process);
    play->process = 0;
    play->state = EDITOR_PLAY_NONE;
    play->starts_again = false;
}

void editor_play_update(EDITOR* editor) {
    EDITOR_PLAY* play = &editor->play;
    if (play->state == EDITOR_PLAY_WAITS && !editor->game_lib.process) {
        play->state = EDITOR_PLAY_NONE;
        if (editor->game_lib.build_error[0]) tell(editor, LOG_LEVEL_ERROR, "Not started, because the game library couldn't be built.");
        else process_start(editor);
    }
    if (play->state != EDITOR_PLAY_STOPS) return;
    if (platform_get_absolute_time() - play->stop_time > STOP_SECONDS) process_kill(editor, "It didn't answer, and was ended.");
    engine_request_redraw();  // the time goes on
}
//END Starting and ending

void editor_play_tools_build(EDITOR* editor) {
    if (!editor_play_is_there(editor)) return;
    const b8 is_running = editor_play_is_running(editor);
    if (is_running) {
        static const char* const states[] = {"", "Waits for the library", "Playing", "Stopping"};
        ui_label(states[editor->play.state])->style.text_color = ui_theme_get()->accent;
    }
    const b8 plays = editor_icon_button("play", is_running ? UI_ICON_REFRESH_CW : UI_ICON_PLAY, is_running ? "Play again from the start (F5)" : "Play the project from its entry scene (F5). The open scene is saved first.");
    if (plays) editor_request(editor, EDITOR_REQUEST_PLAY, 0);
    ui_accessible_name(is_running ? "Play Again" : "Play");
    if (editor_icon_button("play_scene", UI_ICON_CLAPPERBOARD, "Play the open scene (F6). It is saved first.")) editor_request(editor, EDITOR_REQUEST_PLAY_SCENE, 0);
    ui_accessible_name("Play Current Scene");

    // Always there, so that the others don't move.
    if (editor_icon_button("stop", UI_ICON_SQUARE, editor->play.state == EDITOR_PLAY_STOPS ? "End it at once (Shift+F5)" : "Stop the game (Shift+F5)")) editor_play_stop(editor);
    if (!is_running) ui_last_box()->style.text_color = ui_theme_get()->text_muted;
    ui_accessible_name("Stop");

}
#endif  // YUI_YWMAA
