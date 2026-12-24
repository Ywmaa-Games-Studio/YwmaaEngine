#include "input/input_gesture.h"

#include "core/ymemory.h"
#include "math/ymath.h"

void input_gestures_init(INPUT_GESTURES* gestures, f32 display_scale) {
    if (!gestures) return;
    yzero_memory(gestures, sizeof(INPUT_GESTURES));
    if (!(display_scale > 0.0f)) display_scale = 1.0f;
    // About what Android uses.
    gestures->settings = (INPUT_GESTURE_SETTINGS){
        .move_distance = 8.0f * display_scale,
        .turn_angle = 0.14f,
        .long_press_seconds = 0.5f,
        .double_tap_seconds = 0.3f,
        .double_tap_distance = 48.0f * display_scale};
    gestures->scale = 1.0f;
}

static Vector2 vector_between(Vector2 from, Vector2 to) {
    return (Vector2){{{to.x - from.x, to.y - from.y}}};
}

static f32 vector_length(Vector2 v) {
    return ysqrt(v.x * v.x + v.y * v.y);
}

static i32 finger_find(const INPUT_GESTURES* gestures, u32 id) {
    for (u32 i = 0; i < gestures->finger_count; ++i) {
        if (gestures->fingers[i].id == id) return (i32)i;
    }
    return -1;
}

static void finger_remove(INPUT_GESTURES* gestures, u32 index) {
    gestures->finger_count--;
    for (u32 i = index; i < gestures->finger_count; ++i) gestures->fingers[i] = gestures->fingers[i + 1];
}

// The last finger went up without moving.
static void tap_finish(INPUT_GESTURES* gestures) {
    const Vector2 position = {{{gestures->landed_sum.x / (f32)gestures->landed_count, gestures->landed_sum.y / (f32)gestures->landed_count}}};
    // The time in between is without the time this tap took.
    const b8 again = gestures->last_tap_count > 0 && gestures->last_tap_fingers == gestures->most_fingers &&
                     gestures->last_tap_seconds - gestures->press_seconds <= gestures->settings.double_tap_seconds &&
                     vector_length(vector_between(gestures->last_tap_position, position)) <= gestures->settings.double_tap_distance;
    gestures->tap_count = again ? gestures->last_tap_count + 1 : 1;
    gestures->position = position;
    gestures->last_tap_count = gestures->tap_count;
    gestures->last_tap_fingers = gestures->most_fingers;
    gestures->last_tap_position = position;
    gestures->last_tap_seconds = 0.0f;
}

static void finger_landed(INPUT_GESTURES* gestures, u32 id, Vector2 position) {
    if (gestures->finger_count == 0) {
        gestures->most_fingers = 0;
        gestures->landed_count = 0;
        gestures->landed_sum = (Vector2){0};
        gestures->press_seconds = 0.0f;
        gestures->held = false;
        gestures->velocity = (Vector2){0};
    }
    gestures->fingers[gestures->finger_count++] = (INPUT_GESTURE_FINGER){id, position, position, position};
    if (gestures->finger_count > gestures->most_fingers) gestures->most_fingers = gestures->finger_count;
    gestures->landed_sum.x += position.x;
    gestures->landed_sum.y += position.y;
    gestures->landed_count++;
}

// Starts once any finger has moved far enough. What it moved until then is left out.
static void movement_check(INPUT_GESTURES* gestures) {
    for (u32 i = 0; i < gestures->finger_count && !gestures->active; ++i) {
        const INPUT_GESTURE_FINGER* finger = &gestures->fingers[i];
        if (vector_length(vector_between(finger->start, finger->position)) <= gestures->settings.move_distance) continue;
        gestures->active = true;
        gestures->began = true;
        gestures->last_tap_count = 0;
    }
}

// Turns only once it is enough to be meant.
static void turn_read(INPUT_GESTURES* gestures, f32 angle) {
    if (gestures->turning) {
        gestures->rotation = angle;
        return;
    }
    gestures->turned += angle;
    if (yabs(gestures->turned) < gestures->settings.turn_angle) return;
    gestures->turning = true;
    // Only what goes past the angle.
    gestures->rotation = gestures->turned + (gestures->turned < 0.0f ? gestures->settings.turn_angle : -gestures->settings.turn_angle);
}

// How the fingers that were there the tick before moved together.
static void movement_read(INPUT_GESTURES* gestures, const INPUT_GESTURE_FINGER* fingers, u32 count) {
    if (!count) return;
    Vector2 middle = {0}, previous_middle = {0};
    for (u32 i = 0; i < count; ++i) {
        middle.x += fingers[i].position.x / (f32)count;
        middle.y += fingers[i].position.y / (f32)count;
        previous_middle.x += fingers[i].previous.x / (f32)count;
        previous_middle.y += fingers[i].previous.y / (f32)count;
    }
    gestures->position = middle;
    if (!gestures->active) return;
    gestures->pan = vector_between(previous_middle, middle);
    if (count < 2) {
        gestures->turning = false;
        gestures->turned = 0.0f;
        return;
    }

    f32 distance = 0.0f, previous_distance = 0.0f, dot = 0.0f, cross = 0.0f;
    for (u32 i = 0; i < count; ++i) {
        const Vector2 arm = vector_between(middle, fingers[i].position);
        const Vector2 previous_arm = vector_between(previous_middle, fingers[i].previous);
        distance += vector_length(arm) / (f32)count;
        previous_distance += vector_length(previous_arm) / (f32)count;
        dot += previous_arm.x * arm.x + previous_arm.y * arm.y;
        cross += previous_arm.x * arm.y - previous_arm.y * arm.x;
    }
    // Fingers that touch each other would give wild values.
    const f32 least = gestures->settings.move_distance > 1.0f ? gestures->settings.move_distance : 1.0f;
    gestures->scale = (distance > least ? distance : least) / (previous_distance > least ? previous_distance : least);
    turn_read(gestures, distance > least && previous_distance > least ? yatan2(cross, dot) : 0.0f);
}

static void velocity_follow(INPUT_GESTURES* gestures, f32 delta_time) {
    // Lifting a finger takes a tick without movement; it doesn't slow the glide.
    const b8 still = gestures->pan.x == 0.0f && gestures->pan.y == 0.0f;
    if (gestures->active && delta_time > 0.0f && !(gestures->ended && still)) {
        // Follows the last tenth of a second or so.
        const f32 follow = delta_time / (delta_time + 0.04f);
        gestures->velocity.x += (gestures->pan.x / delta_time - gestures->velocity.x) * follow;
        gestures->velocity.y += (gestures->pan.y / delta_time - gestures->velocity.y) * follow;
    }
}

// True while a touchpad pinch goes on or ends. It takes no fingers on the screen then.
static b8 touchpad_read(INPUT_GESTURES* gestures, f32 delta_time, PFN_input_gesture_accept accept, void* user_data) {
    INPUT_TOUCHPAD_PINCH pinch;
    input_get_touchpad_pinch(&pinch);
    i32 x, y;
    input_get_mouse_position(&x, &y);
    if (!gestures->touchpad) {
        if (!pinch.began || gestures->finger_count) return false;
        if (accept && !accept(user_data, (f32)x, (f32)y)) return false;
        gestures->touchpad = true;
        gestures->active = true;
        gestures->began = true;
        gestures->most_fingers = 2;
        gestures->last_tap_count = 0;
        gestures->velocity = (Vector2){0};
        gestures->turning = false;
        gestures->turned = 0.0f;
    }
    gestures->position = (Vector2){{{(f32)x, (f32)y}}};
    gestures->pan = pinch.pan;
    gestures->scale = pinch.scale;
    turn_read(gestures, pinch.rotation);
    // Also when its end was missed.
    gestures->ended = !pinch.active;
    gestures->cancelled = gestures->ended && (pinch.cancelled || !pinch.ended);
    velocity_follow(gestures, delta_time);
    if (gestures->ended) {
        gestures->active = false;
        gestures->turning = false;
        gestures->turned = 0.0f;
    }
    return true;
}

void input_gestures_update(INPUT_GESTURES* gestures, f32 delta_time, PFN_input_gesture_accept accept, void* user_data) {
    if (!gestures) return;
    gestures->tap_count = 0;
    gestures->long_pressed = false;
    gestures->began = false;
    gestures->cancelled = false;
    gestures->pan = (Vector2){0};
    gestures->scale = 1.0f;
    gestures->rotation = 0.0f;
    if (gestures->ended) {
        gestures->velocity = (Vector2){0};
        gestures->touchpad = false;
    }
    gestures->ended = false;
    if (!gestures->finger_count) gestures->held = false;

    if (!(delta_time > 0.0f)) delta_time = 0.0f;
    // A frame that took long, while loading for example, must not turn a tap into a long press.
    const f32 press_delta = delta_time < 0.1f ? delta_time : 0.1f;
    // Both, so the time between taps stays right.
    gestures->last_tap_seconds += gestures->finger_count ? press_delta : delta_time;
    if (gestures->finger_count) gestures->press_seconds += press_delta;

    if (touchpad_read(gestures, delta_time, accept, user_data)) return;

    for (u32 i = 0; i < gestures->finger_count; ++i) gestures->fingers[i].previous = gestures->fingers[i].position;
    // Fingers that lifted this tick still moved until then.
    INPUT_GESTURE_FINGER lifted[INPUT_MAX_TOUCHES];
    u32 lifted_count = 0;

    INPUT_TOUCH_CHANGE change;
    for (u32 i = 0; input_get_touch_change(i, &change); ++i) {
        const Vector2 position = {{{(f32)change.x, (f32)change.y}}};
        const i32 index = finger_find(gestures, change.id);
        if (change.pressed) {
            if (index >= 0 || gestures->finger_count == INPUT_MAX_TOUCHES) continue;
            if (accept && !accept(user_data, position.x, position.y)) continue;
            finger_landed(gestures, change.id, position);
            continue;
        }
        if (index < 0) continue;
        gestures->fingers[index].position = position;
        movement_check(gestures);
        if (lifted_count < INPUT_MAX_TOUCHES) lifted[lifted_count++] = gestures->fingers[index];
        finger_remove(gestures, (u32)index);
        if (change.cancelled) gestures->cancelled = true;
        if (gestures->finger_count) continue;
        if (gestures->active) {
            gestures->ended = true;
        } else if (!gestures->cancelled && !gestures->held && gestures->press_seconds < gestures->settings.long_press_seconds) {
            tap_finish(gestures);
        }
    }

    // In case a change was missed: only what is on the screen counts.
    for (u32 i = 0; i < gestures->finger_count;) {
        INPUT_GESTURE_FINGER* finger = &gestures->fingers[i];
        b8 found = false;
        INPUT_TOUCH touch;
        for (u32 k = 0; !found && input_get_touch(k, &touch); ++k) found = touch.id == finger->id;
        if (found) {
            finger->position = (Vector2){{{(f32)touch.x, (f32)touch.y}}};
            ++i;
        } else {
            finger_remove(gestures, i);
            if (!gestures->finger_count && gestures->active) gestures->ended = gestures->cancelled = true;
        }
    }

    if (gestures->tap_count) return;
    movement_check(gestures);
    if (gestures->finger_count == 1 && gestures->most_fingers == 1 && !gestures->active && !gestures->held &&
        gestures->press_seconds >= gestures->settings.long_press_seconds) {
        gestures->long_pressed = true;
        gestures->last_tap_count = 0;
        gestures->held = true;
    }

    if (gestures->finger_count) movement_read(gestures, gestures->fingers, gestures->finger_count);
    else if (gestures->ended) movement_read(gestures, lifted, lifted_count);

    velocity_follow(gestures, delta_time);
    if (gestures->ended) gestures->active = false;
    else gestures->cancelled = false;
    if (!gestures->finger_count) {
        gestures->turning = false;
        gestures->turned = 0.0f;
    }
}

void input_gestures_apply(const INPUT_GESTURES* gestures, Vector2* position, f32* scale, f32* rotation) {
    if (!gestures || !position) return;
    const f32 zoom = scale ? gestures->scale : 1.0f;
    const f32 angle = rotation ? gestures->rotation : 0.0f;
    // From where the middle of the fingers was, to where it is now.
    const f32 x = (position->x - (gestures->position.x - gestures->pan.x)) * zoom;
    const f32 y = (position->y - (gestures->position.y - gestures->pan.y)) * zoom;
    const f32 c = ycos(angle), s = ysin(angle);
    position->x = gestures->position.x + x * c - y * s;
    position->y = gestures->position.y + x * s + y * c;
    if (scale) *scale *= zoom;
    if (rotation) *rotation += angle;
}
