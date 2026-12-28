#include "gem_run.h"

#include "core/logger.h"
#include "core/ymemory.h"
#include "input/input.h"
#include "io/filesystem.h"
#include "math/ymath.h"
#include "scene/scene_audio.h"
#include "scene/scene_physics.h"

#include <stdio.h>
#include <stdlib.h>

#define BEST_FILE "user://best.txt"
#define FALL_HEIGHT -8.0f

//START The best score
static i32 best_load(void) {
    if (!filesystem_exists(BEST_FILE)) return 0;
    u64 size = 0;
    char* bytes = filesystem_read_file(BEST_FILE, &size);
    if (!bytes) return 0;
    char text[16] = "";
    snprintf(text, sizeof(text), "%.*s", (int)YMIN(size, sizeof(text) - 1), bytes);
    yfree(bytes);
    return atoi(text);
}

static void best_save(i32 best) {
    char text[16];
    const int length = snprintf(text, sizeof(text), "%d\n", best);
    filesystem_write_file(BEST_FILE, text, (u64)length);
}
//END The best score

static void controls_make(GEM_RUN* run) {
    INPUT_ACTION_MAP* map = &run->actions;
    input_action_map_init(map);
    run->move = input_action_add(map, "move", INPUT_ACTION_VECTOR2, 0);
    const struct { E_KEYS key, arrow; f32 x, y; } ways[] = {{KEY_W, KEY_UP, 0, 1}, {KEY_S, KEY_DOWN, 0, -1}, {KEY_A, KEY_LEFT, -1, 0}, {KEY_D, KEY_RIGHT, 1, 0}};
    for (u32 i = 0; i < 4; ++i) {
        input_action_bind(map, run->move, input_binding_key(ways[i].key, 0, ways[i].x, ways[i].y));
        input_action_bind(map, run->move, input_binding_key(ways[i].arrow, 0, ways[i].x, ways[i].y));
    }
    input_action_bind(map, run->move, input_binding_gamepad(INPUT_GAMEPAD_LEFT_STICK, 1.0f, 1.0f));
    run->look = input_action_add(map, "look", INPUT_ACTION_VECTOR2, 0);
    input_action_bind(map, run->look, input_binding_gamepad(INPUT_GAMEPAD_RIGHT_STICK, 1.0f, 1.0f));
    run->look_by = input_action_add(map, "look_by", INPUT_ACTION_VECTOR2, 0);
    input_action_bind(map, run->look_by, input_binding_mouse_move(1.0f, 1.0f));
    run->jump = input_action_add(map, "jump", INPUT_ACTION_BUTTON, 0);
    input_action_bind(map, run->jump, input_binding_key(KEY_SPACE, 0, 1.0f, 0.0f));
    input_action_bind(map, run->jump, input_binding_gamepad(GAMEPAD_BUTTON_SOUTH, 1.0f, 0.0f));
    run->pause = input_action_add(map, "pause", INPUT_ACTION_BUTTON, 0);
    input_action_bind(map, run->pause, input_binding_key(KEY_ESCAPE, 0, 1.0f, 0.0f));
    input_action_bind(map, run->pause, input_binding_gamepad(GAMEPAD_BUTTON_START, 1.0f, 0.0f));
    // The first button of a menu.
    run->confirm = input_action_add(map, "confirm", INPUT_ACTION_BUTTON, 0);
    input_action_bind(map, run->confirm, input_binding_key(KEY_ENTER, 0, 1.0f, 0.0f));
    input_action_bind(map, run->confirm, input_binding_gamepad(GAMEPAD_BUTTON_START, 1.0f, 0.0f));
}

static void screen_set(GAME* game, E_SCREEN screen) {
    GEM_RUN* run = game->state;
    run->screen = screen;
    run->message_seconds = 0.0f;
    game->is_paused = screen == SCREEN_PAUSE;
    if (game->render_scene) input_mouse_lock(screen == SCREEN_PLAY);
}

static void round_begin(GAME* game, E_SCREEN screen) {
    GEM_RUN* run = game->state;
    run->score = 0;
    run->lives = START_LIVES;
    run->gems = 0;
    run->gem_count = gems_count(game);
    run->seconds = 0.0f;
    run->is_new_best = false;
    player_begin(game);
    screen_set(game, screen);
}

static void message_set(GEM_RUN* run, const char* text) {
    snprintf(run->message, sizeof(run->message), "%s", text);
    run->message_seconds = 2.5f;
}

static void round_end(GAME* game, E_SCREEN screen) {
    GEM_RUN* run = game->state;
    if (screen == SCREEN_WON) {
        run->score += run->lives * LIFE_POINTS + (i32)YMAX(TIME_FOR_POINTS - run->seconds, 0.0f) * TIME_POINTS;
        run->is_new_best = run->score > run->best;
        if (run->is_new_best) best_save(run->best = run->score);
    }
    sound_play(game, screen == SCREEN_WON ? "Win" : "Lose");
    screen_set(game, screen);
}

static void gem_take(GAME* game, ENTITY_HANDLE entity) {
    GEM_RUN* run = game->state;
    const GEM* gem = yworld_get(game->tree->world, entity, components.gem);
    if (!gem) return;
    run->score += gem->points;
    ++run->gems;
    // A sound ends with its entity. This one belongs to none.
    AUDIO_SOURCE_COMP* source = yworld_get(game->tree->world, entity, game->tree->audio_source);
    if (source) {
        source->pitch = 1.0f + 0.04f * (f32)run->gems;
        scene_audio_play_once(game->audio, source, place_get(game, entity));
    }
    yworld_despawn(game->tree->world, entity);
    if (run->gems == run->gem_count) message_set(run, "All gems! Now to the gate.");
}

static void areas_look(GAME* game) {
    GEM_RUN* run = game->state;
    u32 count = 0;
    const PHYSICS_AREA_EVENT* events = scene_physics_area_events(game->physics, &count);
    for (u32 i = 0; i < count; ++i) {
        const ENTITY_HANDLE area = events[i].area;
        if (events[i].kind == PHYSICS_EVENT_EXIT || !entity_handle_equals(events[i].body, run->player)) continue;
        if (yworld_has(game->tree->world, area, components.hazard)) player_hit(game, area);
        if (events[i].kind != PHYSICS_EVENT_ENTER) continue;
        if (yworld_has(game->tree->world, area, components.checkpoint)) run->come_back = place_get(game, area);
        if (yworld_has(game->tree->world, area, components.goal)) {
            const u32 missing = run->gem_count - run->gems;
            if (!missing) {
                round_end(game, SCREEN_WON);
                return;
            }
            char text[64];
            snprintf(text, sizeof(text), missing == 1 ? "One gem is still missing." : "%u gems are still missing.", missing);
            message_set(run, text);
        }
        if (yworld_has(game->tree->world, area, components.gem)) gem_take(game, area);
    }
}

static void play(GAME* game) {
    GEM_RUN* run = game->state;
    run->message_seconds -= game->delta_time;
    // A frame can be without a step, so it is remembered until the next one.
    if (input_action_just_pressed(&run->controls, run->jump)) run->wants_jump = true;
    areas_look(game);
    if (run->screen != SCREEN_PLAY) return;
    if (place_get(game, run->player).y < FALL_HEIGHT) {
        --run->lives;
        sound_play(game, "Hurt");
        player_come_back(game);
    }
    if (run->lives <= 0) round_end(game, SCREEN_LOST);
}

static void choice_do(GAME* game, E_MENU_CHOICE choice) {
    if (choice == MENU_NOTHING) return;
    if (choice == MENU_QUIT) game->quits = true;
    if (choice == MENU_GO_ON) screen_set(game, SCREEN_PLAY);
    if (choice == MENU_PLAY || choice == MENU_TO_START) {
        if (!game_scene_change(game, 0)) game->quits = true;
        else round_begin(game, choice == MENU_PLAY ? SCREEN_PLAY : SCREEN_START);
    }
    sound_play(game, "Click");
}

static b8 start(GAME* game) {
    GEM_RUN* run = yallocate(sizeof(GEM_RUN), MEMORY_TAG_GAME);
    if (!run) return false;
    *run = (GEM_RUN){.best = best_load()};
    game->state = run;
    controls_make(run);
    round_begin(game, SCREEN_START);
    if (!entity_handle_is_valid(run->player)) PRINT_ERROR("The scene has no entity with a PLAYER.");
    return entity_handle_is_valid(run->player);
}

static void update(GAME* game) {
    GEM_RUN* run = game->state;
    input_action_map_update(&run->actions, &run->controls);
    const E_SCREEN before = run->screen;
    const b8 wants_pause = input_action_just_pressed(&run->controls, run->pause);
    if (before == SCREEN_PLAY && wants_pause) screen_set(game, SCREEN_PAUSE);
    if (run->screen == SCREEN_PLAY) play(game);
    // On a server, or in a test, there is nobody who could see it.
    E_MENU_CHOICE choice = game->render_scene ? menu_build(run) : MENU_NOTHING;
    if (before == SCREEN_PAUSE && wants_pause) choice = MENU_GO_ON;
    else if (before != SCREEN_PLAY && input_action_just_pressed(&run->controls, run->confirm)) choice = before == SCREEN_PAUSE ? MENU_GO_ON : MENU_PLAY;
    choice_do(game, choice);
    player_show(game);
}

static void fixed_update(GAME* game) {
    GEM_RUN* run = game->state;
    if (run->screen != SCREEN_WON && run->screen != SCREEN_LOST) run->seconds += game->delta_time;
    level_move(game);
    player_walk(game);
}

static void stop(GAME* game) {
    if (game->render_scene) input_mouse_lock(false);
    yfree(game->state);
}

GAME_LIB_EXPORT b8 gem_run_create(GAME_LIB* out_library) {
    *out_library = (GAME_LIB){.api_version = GAME_LIB_API_VERSION, .types_register = components_register, .start = start, .update = update, .fixed_update = fixed_update, .stop = stop};
    return true;
}
