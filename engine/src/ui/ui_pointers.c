#include "ui_pointers.h"

#include "platform/platform_touch.h"

static UI_POINTERS_TOUCH* touch_find(UI_POINTERS* pointers, u32 id) {
    for (u32 i = 0; i < pointers->touch_count; ++i) {
        if (pointers->touches[i].id == id) return &pointers->touches[i];
    }
    return 0;
}

void ui_pointers_touch_pressed(UI_POINTERS* pointers, u32 id, Vector2 position) {
    // One already here with this ID has lifted, and not all frames of it were shown: leave it to finish.
    if (touch_find(pointers, id) || pointers->touch_count >= INPUT_MAX_TOUCHES) return;
    pointers->touches[pointers->touch_count++] = (UI_POINTERS_TOUCH){.id = id, .position = position};
}

u32 ui_pointers_collect(UI_POINTERS* pointers, Vector2 wheel, f32 zoom, const b8 buttons_latched[BUTTON_MAX_BUTTONS], UI_POINTER out_pointers[UI_POINTERS_MAX]) {
    u32 count = 0;
    for (u32 i = 0; i < pointers->touch_count; ++i) pointers->touches[i].is_down = false;
    INPUT_TOUCH current;
    for (u32 i = 0; i < input_get_touch_count() && input_get_touch(i, &current); ++i) {
        UI_POINTERS_TOUCH* touch = touch_find(pointers, current.id);
        if (!touch) {
            if (pointers->touch_count >= INPUT_MAX_TOUCHES) break;
            touch = &pointers->touches[pointers->touch_count++];
            *touch = (UI_POINTERS_TOUCH){.id = current.id};
        }
        touch->position = (Vector2){{{(f32)current.x, (f32)current.y}}};
        touch->is_down = true;
    }
    const b8 has_pen = platform_touch_mouse_is_taken();
    u32 kept = 0;
    for (u32 i = 0; i < pointers->touch_count; ++i) {
        UI_POINTERS_TOUCH touch = pointers->touches[i];
        touch.is_ignored |= has_pen;
        if (touch.is_ignored) {
            if (touch.is_down) pointers->touches[kept++] = touch;
            continue;
        }
        // One that landed and lifted since the last frame shows its press now and its release next frame.
        const b8 down = touch.is_down || !touch.shown;
        out_pointers[count++] = (UI_POINTER){.id = UI_POINTER_ID_TOUCH_FIRST + touch.id,
                                             .type = UI_POINTER_TYPE_TOUCH,
                                             .position = touch.position,
                                             .buttons = down ? UI_POINTER_BUTTON_LEFT : 0};
        touch.shown = true;
        if (down) pointers->touches[kept++] = touch;
    }
    pointers->touch_count = kept;

    i32 x, y;
    input_get_mouse_position(&x, &y);
    const b8 fingers_shown = pointers->fingers_shown;
    pointers->fingers_shown = count > 0;
    if (count) {
        // Some platforms move the mouse along with a finger.
        pointers->has_mouse = false;
        pointers->finger_mouse[0] = x;
        pointers->finger_mouse[1] = y;
        return count;
    }
    // A locked mouse steers the game, and has no position.
    if (input_mouse_locked()) return 0;

    UI_POINTER mouse = {.id = UI_POINTER_ID_MOUSE, .type = UI_POINTER_TYPE_MOUSE, .position = (Vector2){{{(f32)x, (f32)y}}}};
    mouse.scroll = (Vector2){{{-wheel.x, wheel.y}}};  // scrolling right moves the content left
    mouse.zoom = zoom;
    // A press that was already released is held for one frame; the release is seen in the next.
    if (input_is_button_pressed(BUTTON_LEFT) || buttons_latched[BUTTON_LEFT]) mouse.buttons |= UI_POINTER_BUTTON_LEFT;
    if (input_is_button_pressed(BUTTON_RIGHT) || buttons_latched[BUTTON_RIGHT]) mouse.buttons |= UI_POINTER_BUTTON_RIGHT;
    if (input_is_button_pressed(BUTTON_MIDDLE) || buttons_latched[BUTTON_MIDDLE]) mouse.buttons |= UI_POINTER_BUTTON_MIDDLE;
    // Where a finger lifted, or before anything moved it, there is no mouse, and nothing it is over.
    if (mouse.buttons || wheel.x != 0.0f || wheel.y != 0.0f || zoom != 0.0f || x != pointers->finger_mouse[0] || y != pointers->finger_mouse[1]) pointers->has_mouse = true;
    if (!pointers->has_mouse) return 0;
    // The pen took over from a finger: UIs see that one end first, and the pen's press in the next frame.
    if (fingers_shown && has_pen) mouse.buttons = 0;
    out_pointers[0] = mouse;
    return 1;
}
