#include "gem_run.h"

#include "math/ymath.h"
#include "ui/ui_icons.h"
#include "ui/ui_widgets.h"

#include <stdio.h>

static const Color white = {{{1.0f, 1.0f, 1.0f, 1.0f}}}, gold = {{{1.0f, 0.8f, 0.25f, 1.0f}}}, red = {{{1.0f, 0.3f, 0.3f, 1.0f}}};
static const Color shade = {{{0.03f, 0.04f, 0.09f, 0.55f}}};

static UI_BOX* text(const char* words, f32 size, Color color) {
    UI_BOX* box = ui_label(words);
    box->style.font_size = size;
    box->style.text_color = color;
    return box;
}

// All buttons are equally wide.
static b8 choice(const char* label) {
    const b8 is_chosen = ui_button(label);
    UI_BOX* button = ui_last_box();
    button->size[UI_AXIS_X] = UI_FIXED(280);
    button->style.text_align = UI_TEXT_ALIGN_CENTER;
    return is_chosen;
}

// A round piece of the screen's edge with what counts.
static void badge_begin(const char* label) {
    UI_BOX* box = ui_row_begin(label);
    box->style.background = shade;
    box->style.corner_radius = 20.0f;
    box->layout.padding = (UI_EDGES){18.0f, 8.0f, 18.0f, 8.0f};
    box->layout.cross_align = UI_ALIGN_CENTER;
}

static UI_BOX* edge_begin(const char* label, E_UI_FLOAT_SIDE x, E_UI_FLOAT_SIDE y) {
    UI_BOX* box = ui_box_begin(label, UI_BOX_FLAG_FLOATING | UI_BOX_FLAG_PASS_THROUGH);
    box->layout.float_x = x;
    box->layout.float_y = y;
    box->layout.gap = 10.0f;
    box->layout.padding = UI_EDGES_ALL(20);
    return box;
}

static void counters_build(const GEM_RUN* run) {
    char line[96];
    edge_begin("left", UI_FLOAT_LEFT, UI_FLOAT_TOP);
    badge_begin("lives");
    for (i32 i = 0; i < START_LIVES; ++i) text(UI_ICON_HEART, 28.0f, i < run->lives ? red : (Color){{{1.0f, 1.0f, 1.0f, 0.25f}}});
    ui_row_end();
    badge_begin("gems");
    text(UI_ICON_GEM, 28.0f, gold);
    snprintf(line, sizeof(line), "%u / %u", run->gems, run->gem_count);
    text(line, 26.0f, white);
    ui_row_end();
    ui_box_end();

    edge_begin("right", UI_FLOAT_RIGHT, UI_FLOAT_TOP);
    badge_begin("score");
    snprintf(line, sizeof(line), "%d", run->score);
    text(line, 26.0f, white);
    text(UI_ICON_TIMER, 26.0f, gold);
    snprintf(line, sizeof(line), "%d:%02d", (i32)run->seconds / 60, (i32)run->seconds % 60);
    text(line, 26.0f, white);
    ui_row_end();
    ui_box_end();

    if (run->message_seconds <= 0.0f) return;
    edge_begin("message", UI_FLOAT_CENTER, UI_FLOAT_BOTTOM)->layout.float_offset.y = -60.0f;
    badge_begin("message_text");
    text(run->message, 26.0f, white);
    ui_row_end();
    ui_box_end();
}

E_MENU_CHOICE menu_build(const GEM_RUN* run) {
    if (run->screen == SCREEN_PLAY) {
        counters_build(run);
        return MENU_NOTHING;
    }
    UI_THEME theme = ui_theme_default_dark();
    theme.font_size = 24.0f;
    theme.padding = 18.0f;
    theme.gap = 14.0f;
    theme.corner_radius = 12.0f;
    ui_theme_push(&theme);

    E_MENU_CHOICE result = MENU_NOTHING;
    char line[96];
    UI_BOX* screen = ui_box_begin("screen", UI_BOX_FLAG_FLOATING);
    screen->size[UI_AXIS_X] = screen->size[UI_AXIS_Y] = UI_GROW(1);
    screen->layout.axis = UI_AXIS_Y;
    screen->layout.main_align = screen->layout.cross_align = UI_ALIGN_CENTER;
    screen->layout.gap = 14.0f;
    screen->style.background = shade;

    static const char* titles[] = {[SCREEN_START] = "Gem Run", [SCREEN_PAUSE] = "Pause", [SCREEN_WON] = "You made it!", [SCREEN_LOST] = "Game over"};
    text(titles[run->screen], 72.0f, run->screen == SCREEN_LOST ? red : gold);
    if (run->screen == SCREEN_START) {
        text("Collect all gems, keep away from what is red, and reach the gate.", 24.0f, white);
        if (run->best) {
            snprintf(line, sizeof(line), "Best score: %d", run->best);
            text(line, 24.0f, gold);
        }
    }
    if (run->screen == SCREEN_WON || run->screen == SCREEN_LOST) {
        snprintf(line, sizeof(line), "Score: %d", run->score);
        text(line, 40.0f, white);
        if (run->screen == SCREEN_WON) snprintf(line, sizeof(line), "%d lives left, in %d seconds", run->lives, (i32)run->seconds);
        else snprintf(line, sizeof(line), "%u of %u gems", run->gems, run->gem_count);
        text(line, 24.0f, white);
        if (run->is_new_best) snprintf(line, sizeof(line), "A new best score!");
        else snprintf(line, sizeof(line), "Best score: %d", run->best);
        if (run->best) text(line, 24.0f, gold);
    }

    if (run->screen == SCREEN_PAUSE && choice("Go on")) result = MENU_GO_ON;
    if (choice(run->screen == SCREEN_START ? "Play" : "Play again")) result = MENU_PLAY;
    if (run->screen != SCREEN_START && choice("Main menu")) result = MENU_TO_START;
    if (choice("Quit")) result = MENU_QUIT;
    if (run->screen == SCREEN_START) text("WASD: run    Mouse: look    Space: jump    Escape: pause", 20.0f, white);

    ui_box_end();
    ui_theme_pop();
    return result;
}
