#include "input/input_action.h"

#include <stdio.h>
#include <string.h>

#include "core/logger.h"
#include "core/ymemory.h"
#include "io/filesystem.h"
#include "math/ymath.h"

// A button goes down at the first value and up at the second, so a trigger held near one of them doesn't flicker.
#define BUTTON_DOWN_VALUE 0.5f
#define BUTTON_UP_VALUE 0.4f
#define THUMBSTICK_DEAD_ZONE 0.15f
#define TRIGGER_DEAD_ZONE 0.05f
#define ALL_GAMEPADS ((1u << INPUT_MAX_GAMEPADS) - 1)

static const Vector2 vector2_none = {{{0.0f, 0.0f}}};

//START Binding constructors
static INPUT_BINDING binding_make(E_INPUT_SOURCE source, u32 code, f32 x, f32 y) {
    INPUT_BINDING binding = {0};
    binding.source = (u8)source;
    binding.code = (u16)code;
    binding.scale = (Vector2){{{x, y}}};
    return binding;
}

INPUT_BINDING input_binding_key(E_KEYS key, KEYMAP_MODIFIER modifiers, f32 x, f32 y) {
    INPUT_BINDING binding = binding_make(INPUT_SOURCE_KEY, key, x, y);
    binding.modifiers = modifiers;
    return binding;
}

INPUT_BINDING input_binding_mouse_button(E_BUTTONS button, f32 x, f32 y) {
    return binding_make(INPUT_SOURCE_MOUSE_BUTTON, button, x, y);
}

INPUT_BINDING input_binding_mouse_move(f32 x, f32 y) {
    return binding_make(INPUT_SOURCE_MOUSE_MOVE, 0, x, y);
}

INPUT_BINDING input_binding_mouse_wheel(f32 x, f32 y) {
    return binding_make(INPUT_SOURCE_MOUSE_WHEEL, 0, x, y);
}

INPUT_BINDING input_binding_mouse_wheel_horizontal(f32 x, f32 y) {
    return binding_make(INPUT_SOURCE_MOUSE_WHEEL, 1, x, y);
}

INPUT_BINDING input_binding_xr(E_XR_HAND hand, E_INPUT_XR_CONTROL control, f32 x, f32 y) {
    INPUT_BINDING binding = binding_make(INPUT_SOURCE_XR, control, x, y);
    binding.hand = (u8)hand;
    if (control == INPUT_XR_THUMBSTICK) binding.dead_zone = THUMBSTICK_DEAD_ZONE;
    return binding;
}

INPUT_BINDING input_binding_gamepad(u32 control, f32 x, f32 y) {
    INPUT_BINDING binding = binding_make(INPUT_SOURCE_GAMEPAD, control, x, y);
    if (control == INPUT_GAMEPAD_LEFT_STICK || control == INPUT_GAMEPAD_RIGHT_STICK) binding.dead_zone = THUMBSTICK_DEAD_ZONE;
    if (control == INPUT_GAMEPAD_LEFT_TRIGGER || control == INPUT_GAMEPAD_RIGHT_TRIGGER) binding.dead_zone = TRIGGER_DEAD_ZONE;
    return binding;
}

static b8 binding_has_two_values(const INPUT_BINDING* binding) {
    if (binding->source == INPUT_SOURCE_GAMEPAD) return binding->code >= INPUT_GAMEPAD_LEFT_STICK;
    return binding->source == INPUT_SOURCE_MOUSE_MOVE || (binding->source == INPUT_SOURCE_XR && binding->code == INPUT_XR_THUMBSTICK);
}

static b8 binding_valid(const INPUT_BINDING* binding) {
    switch (binding->source) {
        case INPUT_SOURCE_KEY: return binding->code > 0 && binding->code < KEYS_MAX_KEYS;
        case INPUT_SOURCE_MOUSE_BUTTON: return binding->code < BUTTON_MAX_BUTTONS;
        case INPUT_SOURCE_MOUSE_MOVE: return true;
        case INPUT_SOURCE_MOUSE_WHEEL: return binding->code < 2;
        case INPUT_SOURCE_XR: return binding->hand < XR_HAND_COUNT && binding->code < INPUT_XR_CONTROL_COUNT;
        case INPUT_SOURCE_GAMEPAD: return binding->code < INPUT_GAMEPAD_CONTROL_COUNT;
        default: return false;
    }
}
//END Binding constructors

//START Binding text
static const char* button_names[BUTTON_MAX_BUTTONS] = {"left", "right", "middle"};
static const char* xr_hand_names[XR_HAND_COUNT] = {"xr_left:", "xr_right:"};
static const char* xr_control_names[INPUT_XR_CONTROL_COUNT] = {"thumbstick", "trigger", "grip", "primary", "secondary", "thumbstick_click", "menu"};
static const char* gamepad_control_names[INPUT_GAMEPAD_CONTROL_COUNT] = {
    "south", "east", "west", "north", "left_shoulder", "right_shoulder", "back", "start", "guide",
    "left_stick_click", "right_stick_click", "dpad_up", "dpad_down", "dpad_left", "dpad_right",
    "left_trigger", "right_trigger", "left_stick", "right_stick",
};

static const struct {
    KEYMAP_MODIFIER bit;
    const char* name;
} modifier_names[] = {{KEYMAP_MODIFIER_CONTROL_BIT, "ctrl+"}, {KEYMAP_MODIFIER_SHIFT_BIT, "shift+"}, {KEYMAP_MODIFIER_ALT_BIT, "alt+"}};
#define MODIFIER_COUNT (sizeof(modifier_names) / sizeof(modifier_names[0]))

void input_binding_to_text(const INPUT_BINDING* binding, char* out_text) {
    snprintf(out_text, INPUT_BINDING_TEXT_LENGTH, "none");
    if (!binding_valid(binding)) return;
    switch (binding->source) {
        case INPUT_SOURCE_KEY: {
            const char* parts[MODIFIER_COUNT];
            for (u32 i = 0; i < MODIFIER_COUNT; ++i) parts[i] = (binding->modifiers & modifier_names[i].bit) ? modifier_names[i].name : "";
            snprintf(out_text, INPUT_BINDING_TEXT_LENGTH, "key:%s%s%s%s", parts[0], parts[1], parts[2], input_keycode_str((E_KEYS)binding->code));
        } break;
        case INPUT_SOURCE_MOUSE_BUTTON:
            snprintf(out_text, INPUT_BINDING_TEXT_LENGTH, "mouse:%s", button_names[binding->code]);
            break;
        case INPUT_SOURCE_MOUSE_MOVE:
            snprintf(out_text, INPUT_BINDING_TEXT_LENGTH, "mouse:move");
            break;
        case INPUT_SOURCE_MOUSE_WHEEL:
            snprintf(out_text, INPUT_BINDING_TEXT_LENGTH, binding->code ? "mouse:wheel_horizontal" : "mouse:wheel");
            break;
        case INPUT_SOURCE_XR:
            snprintf(out_text, INPUT_BINDING_TEXT_LENGTH, "%s%s", xr_hand_names[binding->hand], xr_control_names[binding->code]);
            break;
        case INPUT_SOURCE_GAMEPAD:
            snprintf(out_text, INPUT_BINDING_TEXT_LENGTH, "gamepad:%s", gamepad_control_names[binding->code]);
            break;
        default:
            break;
    }
}

// Moves past the prefix if the text starts with it.
static b8 text_skip(const char** text, const char* prefix) {
    u64 length = strlen(prefix);
    if (strncmp(*text, prefix, length) != 0) return false;
    *text += length;
    return true;
}

b8 input_binding_from_text(const char* text, INPUT_BINDING* out_binding) {
    if (!text || !out_binding) return false;
    if (text_skip(&text, "key:")) {
        KEYMAP_MODIFIER modifiers = KEYMAP_MODIFIER_NONE_BIT;
        for (u32 i = 0; i < MODIFIER_COUNT; ++i) {
            if (text_skip(&text, modifier_names[i].name)) modifiers |= modifier_names[i].bit;
        }
        if (strcmp(text, "undefined") == 0) return false;
        for (u32 key = 1; key < KEYS_MAX_KEYS; ++key) {
            if (strcmp(text, input_keycode_str((E_KEYS)key)) == 0) {
                *out_binding = input_binding_key((E_KEYS)key, modifiers, 1.0f, 0.0f);
                return true;
            }
        }
        return false;
    }
    if (text_skip(&text, "mouse:")) {
        if (strcmp(text, "move") == 0) {
            *out_binding = input_binding_mouse_move(1.0f, 1.0f);
            return true;
        }
        if (strcmp(text, "wheel") == 0) {
            *out_binding = input_binding_mouse_wheel(1.0f, 0.0f);
            return true;
        }
        if (strcmp(text, "wheel_horizontal") == 0) {
            *out_binding = input_binding_mouse_wheel_horizontal(1.0f, 0.0f);
            return true;
        }
        for (u32 i = 0; i < BUTTON_MAX_BUTTONS; ++i) {
            if (strcmp(text, button_names[i]) == 0) {
                *out_binding = input_binding_mouse_button((E_BUTTONS)i, 1.0f, 0.0f);
                return true;
            }
        }
        return false;
    }
    if (text_skip(&text, "gamepad:")) {
        for (u32 i = 0; i < INPUT_GAMEPAD_CONTROL_COUNT; ++i) {
            if (strcmp(text, gamepad_control_names[i]) == 0) {
                *out_binding = input_binding_gamepad(i, 1.0f, i >= INPUT_GAMEPAD_LEFT_STICK ? 1.0f : 0.0f);
                return true;
            }
        }
        return false;
    }
    for (u32 hand = 0; hand < XR_HAND_COUNT; ++hand) {
        if (!text_skip(&text, xr_hand_names[hand])) continue;
        for (u32 i = 0; i < INPUT_XR_CONTROL_COUNT; ++i) {
            if (strcmp(text, xr_control_names[i]) == 0) {
                *out_binding = input_binding_xr((E_XR_HAND)hand, (E_INPUT_XR_CONTROL)i, 1.0f, i == INPUT_XR_THUMBSTICK ? 1.0f : 0.0f);
                return true;
            }
        }
        return false;
    }
    return false;
}
//END Binding text

//START Reading sources
static KEYMAP_MODIFIER key_modifier(E_KEYS key) {
    switch (key) {
        case KEY_SHIFT: case KEY_LSHIFT: case KEY_RSHIFT: return KEYMAP_MODIFIER_SHIFT_BIT;
        case KEY_CONTROL: case KEY_LCONTROL: case KEY_RCONTROL: return KEYMAP_MODIFIER_CONTROL_BIT;
        case KEY_LALT: case KEY_RALT: return KEYMAP_MODIFIER_ALT_BIT;
        default: return KEYMAP_MODIFIER_NONE_BIT;
    }
}

static KEYMAP_MODIFIER modifiers_held(void) {
    static const E_KEYS keys[] = {KEY_SHIFT, KEY_LSHIFT, KEY_RSHIFT, KEY_CONTROL, KEY_LCONTROL, KEY_RCONTROL, KEY_LALT, KEY_RALT};
    KEYMAP_MODIFIER held = KEYMAP_MODIFIER_NONE_BIT;
    for (u32 i = 0; i < sizeof(keys) / sizeof(keys[0]); ++i) {
        if (input_is_key_pressed(keys[i])) held |= key_modifier(keys[i]);
    }
    return held;
}

static Vector2 xr_value(const INPUT_XR_CONTROLLER* controller, u32 control) {
    f32 value = 0.0f;
    switch (control) {
        case INPUT_XR_THUMBSTICK: return controller->thumbstick;
        case INPUT_XR_TRIGGER: value = controller->trigger; break;
        case INPUT_XR_GRIP: value = controller->grip; break;
        case INPUT_XR_PRIMARY: value = controller->primary_button ? 1.0f : 0.0f; break;
        case INPUT_XR_SECONDARY: value = controller->secondary_button ? 1.0f : 0.0f; break;
        case INPUT_XR_THUMBSTICK_CLICK: value = controller->thumbstick_click ? 1.0f : 0.0f; break;
        case INPUT_XR_MENU: value = controller->menu_button ? 1.0f : 0.0f; break;
        default: break;
    }
    return (Vector2){{{value, 0.0f}}};
}

static Vector2 dead_zone_apply(Vector2 value, f32 dead_zone) {
    f32 length = Vector2_length(value);
    if (length <= dead_zone || length <= 0.0f) return vector2_none;
    if (dead_zone <= 0.0f) return value;
    f32 stretched = dead_zone < 1.0f ? (length - dead_zone) / (1.0f - dead_zone) : 1.0f;
    if (stretched > 1.0f) stretched = 1.0f;
    return (Vector2){{{value.x / length * stretched, value.y / length * stretched}}};
}

// What a source gives this tick, before scaling.
typedef struct SOURCE_READING {
    Vector2 value;
    b8 held;
    b8 just_pressed;
    b8 just_released;
    b8 is_distance;  // moved this tick, rather than held at a value
} SOURCE_READING;

static Vector2 gamepad_value(u32 index, u32 control, b8 previous) {
    f32 (*axis_get)(u32, E_GAMEPAD_AXES) = previous ? input_get_previous_gamepad_axis : input_get_gamepad_axis;
    switch (control) {
        case INPUT_GAMEPAD_LEFT_TRIGGER: return (Vector2){{{axis_get(index, GAMEPAD_AXIS_LEFT_TRIGGER), 0.0f}}};
        case INPUT_GAMEPAD_RIGHT_TRIGGER: return (Vector2){{{axis_get(index, GAMEPAD_AXIS_RIGHT_TRIGGER), 0.0f}}};
        case INPUT_GAMEPAD_LEFT_STICK: return (Vector2){{{axis_get(index, GAMEPAD_AXIS_LEFT_X), axis_get(index, GAMEPAD_AXIS_LEFT_Y)}}};
        default: return (Vector2){{{axis_get(index, GAMEPAD_AXIS_RIGHT_X), axis_get(index, GAMEPAD_AXIS_RIGHT_Y)}}};
    }
}

// From all gamepads listened to: a button counts on any of them, and the stick pushed furthest wins.
static SOURCE_READING gamepad_read(const INPUT_BINDING* binding, u32 gamepads) {
    SOURCE_READING reading = {0};
    f32 furthest = 0.0f, previous_furthest = 0.0f;
    for (u32 i = 0; i < INPUT_MAX_GAMEPADS; ++i) {
        if (!((gamepads >> i) & 1)) continue;
        if (binding->code < GAMEPAD_BUTTON_COUNT) {
            E_GAMEPAD_BUTTONS button = (E_GAMEPAD_BUTTONS)binding->code;
            reading.held |= input_is_gamepad_button_pressed(i, button);
            reading.just_pressed |= input_is_gamepad_button_just_pressed(i, button);
            reading.just_released |= input_is_gamepad_button_just_released(i, button);
            continue;
        }
        Vector2 value = dead_zone_apply(gamepad_value(i, binding->code, false), binding->dead_zone);
        f32 length = Vector2_length(value);
        f32 previous_length = Vector2_length(dead_zone_apply(gamepad_value(i, binding->code, true), binding->dead_zone));
        if (length > furthest) {
            furthest = length;
            reading.value = value;
        }
        if (previous_length > previous_furthest) previous_furthest = previous_length;
    }
    if (binding->code < GAMEPAD_BUTTON_COUNT) {
        reading.value.x = reading.held ? 1.0f : 0.0f;
    } else {
        reading.held = furthest >= BUTTON_UP_VALUE;
        reading.just_pressed = reading.held && previous_furthest < BUTTON_UP_VALUE;
        reading.just_released = !reading.held && previous_furthest >= BUTTON_UP_VALUE;
    }
    return reading;
}

static SOURCE_READING source_read(const INPUT_BINDING* binding, u32 gamepads) {
    SOURCE_READING reading = {0};
    switch (binding->source) {
        case INPUT_SOURCE_KEY: {
            E_KEYS key = (E_KEYS)binding->code;
            reading.held = input_is_key_pressed(key);
            reading.just_pressed = input_is_key_just_pressed(key);
            reading.just_released = input_is_key_just_released(key);
            reading.value.x = reading.held ? 1.0f : 0.0f;
        } break;
        case INPUT_SOURCE_MOUSE_BUTTON: {
            E_BUTTONS button = (E_BUTTONS)binding->code;
            reading.held = input_is_button_pressed(button);
            reading.just_pressed = input_is_button_just_pressed(button);
            reading.just_released = input_is_button_just_released(button);
            reading.value.x = reading.held ? 1.0f : 0.0f;
        } break;
        case INPUT_SOURCE_MOUSE_MOVE:
            input_get_mouse_motion(&reading.value.x, &reading.value.y);
            reading.is_distance = true;
            break;
        case INPUT_SOURCE_MOUSE_WHEEL: {
            f32 x, y;
            input_get_mouse_wheel(&x, &y);
            reading.value.x = binding->code ? x : y;
            reading.is_distance = true;
        } break;
        case INPUT_SOURCE_XR: {
            INPUT_XR_CONTROLLER now, before;
            input_get_xr_controller((E_XR_HAND)binding->hand, &now);
            input_get_previous_xr_controller((E_XR_HAND)binding->hand, &before);
            reading.value = dead_zone_apply(xr_value(&now, binding->code), binding->dead_zone);
            reading.held = Vector2_length(reading.value) >= BUTTON_UP_VALUE;
            b8 was_held = Vector2_length(dead_zone_apply(xr_value(&before, binding->code), binding->dead_zone)) >= BUTTON_UP_VALUE;
            reading.just_pressed = reading.held && !was_held;
            reading.just_released = !reading.held && was_held;
        } break;
        case INPUT_SOURCE_GAMEPAD:
            reading = gamepad_read(binding, gamepads);
            break;
        default:
            break;
    }
    return reading;
}

b8 input_binding_capture(INPUT_BINDING* out_binding) {
    if (!out_binding) return false;
    for (u32 key = 1; key < KEYS_MAX_KEYS; ++key) {
        KEYMAP_MODIFIER modifier = key_modifier((E_KEYS)key);
        // Modifiers wait for their release, in case another key follows.
        b8 taken = modifier ? input_is_key_just_released((E_KEYS)key) : input_is_key_just_pressed((E_KEYS)key);
        if (taken) {
            *out_binding = input_binding_key((E_KEYS)key, modifier ? KEYMAP_MODIFIER_NONE_BIT : modifiers_held(), 1.0f, 0.0f);
            return true;
        }
    }
    for (u32 button = 0; button < BUTTON_MAX_BUTTONS; ++button) {
        if (input_is_button_just_pressed((E_BUTTONS)button)) {
            *out_binding = input_binding_mouse_button((E_BUTTONS)button, 1.0f, 0.0f);
            return true;
        }
    }
    for (u32 control = 0; control < INPUT_GAMEPAD_LEFT_STICK; ++control) {
        INPUT_BINDING binding = input_binding_gamepad(control, 1.0f, 0.0f);
        if (source_read(&binding, ALL_GAMEPADS).just_pressed) {
            *out_binding = binding;
            return true;
        }
    }
    for (u32 hand = 0; hand < XR_HAND_COUNT; ++hand) {
        for (u32 control = INPUT_XR_TRIGGER; control < INPUT_XR_CONTROL_COUNT; ++control) {
            INPUT_BINDING binding = input_binding_xr((E_XR_HAND)hand, (E_INPUT_XR_CONTROL)control, 1.0f, 0.0f);
            if (source_read(&binding, 0).just_pressed) {
                *out_binding = binding;
                return true;
            }
        }
    }
    return false;
}
//END Reading sources

//START Snapshot
static b8 snapshot_bit(u64 bits, INPUT_ACTION action) {
    return action < INPUT_MAX_ACTIONS && ((bits >> action) & 1) != 0;
}

b8 input_action_down(const INPUT_ACTION_SNAPSHOT* snapshot, INPUT_ACTION action) {
    return snapshot_bit(snapshot->down, action);
}

b8 input_action_just_pressed(const INPUT_ACTION_SNAPSHOT* snapshot, INPUT_ACTION action) {
    return snapshot_bit(snapshot->pressed, action);
}

b8 input_action_just_released(const INPUT_ACTION_SNAPSHOT* snapshot, INPUT_ACTION action) {
    return snapshot_bit(snapshot->released, action);
}

f32 input_action_value(const INPUT_ACTION_SNAPSHOT* snapshot, INPUT_ACTION action) {
    return input_action_vector2(snapshot, action).x;
}

Vector2 input_action_vector2(const INPUT_ACTION_SNAPSHOT* snapshot, INPUT_ACTION action) {
    return action < INPUT_MAX_ACTIONS ? snapshot->values[action] : vector2_none;
}

void input_action_snapshot_begin(INPUT_ACTION_SNAPSHOT* snapshot, u64 tick) {
    snapshot->tick = tick;
    snapshot->previous_down = snapshot->down;
    snapshot->down = 0;
    // Until they are set again, actions that were down count as released.
    snapshot->pressed = 0;
    snapshot->released = snapshot->previous_down;
    yzero_memory(snapshot->values, sizeof(snapshot->values));
}

void input_action_set(INPUT_ACTION_SNAPSHOT* snapshot, INPUT_ACTION action, b8 down, Vector2 value) {
    if (action >= INPUT_MAX_ACTIONS) return;
    u64 bit = 1ull << action;
    b8 was_down = (snapshot->previous_down & bit) != 0;
    snapshot->values[action] = value;
    snapshot->down = down ? snapshot->down | bit : snapshot->down & ~bit;
    snapshot->pressed = down && !was_down ? snapshot->pressed | bit : snapshot->pressed & ~bit;
    snapshot->released = !down && was_down ? snapshot->released | bit : snapshot->released & ~bit;
}
//END Snapshot

//START Map setup
void input_action_map_init(INPUT_ACTION_MAP* map) {
    yzero_memory(map, sizeof(INPUT_ACTION_MAP));
    map->set_count = 1;
    map->gamepads = ALL_GAMEPADS;
}

INPUT_ACTION input_action_find(const INPUT_ACTION_MAP* map, const char* name) {
    for (u32 i = 0; name && i < map->action_count; ++i) {
        if (strcmp(map->actions[i].name, name) == 0) return (INPUT_ACTION)i;
    }
    return INPUT_ACTION_INVALID;
}

INPUT_ACTION input_action_add(INPUT_ACTION_MAP* map, const char* name, E_INPUT_ACTION_TYPE type, u32 set) {
    u32 length = 0;
    b8 valid = name && set < INPUT_MAX_ACTION_SETS;
    for (; valid && name[length]; ++length) {
        char c = name[length];
        valid = length + 1 < INPUT_ACTION_NAME_LENGTH &&
                ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_');
    }
    if (!valid || length == 0 || input_action_find(map, name) != INPUT_ACTION_INVALID) {
        PRINT_ERROR("input_action_add: '%s' is not a valid name, is taken, or its set is out of range.", name ? name : "");
        return INPUT_ACTION_INVALID;
    }
    if (map->action_count == INPUT_MAX_ACTIONS) {
        PRINT_ERROR("input_action_add: no room for '%s'.", name);
        return INPUT_ACTION_INVALID;
    }
    INPUT_ACTION_INFO* info = &map->actions[map->action_count];
    ycopy_memory(info->name, name, length + 1);
    info->type = (u8)type;
    info->set = (u8)set;
    return (INPUT_ACTION)map->action_count++;
}

b8 input_action_bind(INPUT_ACTION_MAP* map, INPUT_ACTION action, INPUT_BINDING binding) {
    if (action >= map->action_count || !binding_valid(&binding)) return false;
    if (map->binding_count == INPUT_MAX_ACTION_BINDINGS) {
        PRINT_ERROR("input_action_bind: no room for another binding.");
        return false;
    }
    map->bindings[map->binding_count++] = (INPUT_ACTION_BINDING){.binding = binding, .action = action};
    return true;
}

// The index in map->bindings of an action's nth binding, or INVALID_ID.
static u32 binding_find(const INPUT_ACTION_MAP* map, INPUT_ACTION action, u32 index) {
    for (u32 i = 0; i < map->binding_count; ++i) {
        if (map->bindings[i].action == action && index-- == 0) return i;
    }
    return INVALID_ID;
}

u32 input_action_binding_count(const INPUT_ACTION_MAP* map, INPUT_ACTION action) {
    u32 count = 0;
    for (u32 i = 0; i < map->binding_count; ++i) {
        if (map->bindings[i].action == action) ++count;
    }
    return count;
}

const INPUT_BINDING* input_action_binding_get(const INPUT_ACTION_MAP* map, INPUT_ACTION action, u32 index) {
    u32 i = binding_find(map, action, index);
    return i == INVALID_ID ? 0 : &map->bindings[i].binding;
}

b8 input_action_rebind(INPUT_ACTION_MAP* map, INPUT_ACTION action, u32 index, INPUT_BINDING binding) {
    u32 i = binding_find(map, action, index);
    if (i == INVALID_ID || !binding_valid(&binding)) return false;
    const INPUT_BINDING* old = &map->bindings[i].binding;
    if (binding_has_two_values(old) == binding_has_two_values(&binding)) binding.scale = old->scale;
    map->bindings[i] = (INPUT_ACTION_BINDING){.binding = binding, .action = action};
    return true;
}

static void binding_remove(INPUT_ACTION_MAP* map, u32 index) {
    for (u32 i = index; i + 1 < map->binding_count; ++i) map->bindings[i] = map->bindings[i + 1];
    map->binding_count--;
}

b8 input_action_unbind(INPUT_ACTION_MAP* map, INPUT_ACTION action, u32 index) {
    u32 i = binding_find(map, action, index);
    if (i == INVALID_ID) return false;
    binding_remove(map, i);
    return true;
}

void input_action_unbind_all(INPUT_ACTION_MAP* map, INPUT_ACTION action) {
    while (input_action_unbind(map, action, 0)) {
    }
}

b8 input_action_set_push(INPUT_ACTION_MAP* map, u32 set, b8 blocks_below) {
    if (set >= INPUT_MAX_ACTION_SETS || map->set_count == INPUT_MAX_ACTION_SETS) return false;
    map->set_stack[map->set_count] = (u8)set;
    map->set_blocks[map->set_count] = blocks_below;
    map->set_count++;
    return true;
}

b8 input_action_set_pop(INPUT_ACTION_MAP* map) {
    if (map->set_count == 0) return false;
    map->set_count--;
    return true;
}
//END Map setup

//START Map update
static b8 same_source(const INPUT_BINDING* a, const INPUT_BINDING* b) {
    return a->source == b->source && a->code == b->code && (a->source != INPUT_SOURCE_XR || a->hand == b->hand);
}

// Whether the binding may trigger now. Levels are the height of each set in the stack, 0 when off.
static b8 binding_available(const INPUT_ACTION_MAP* map, u32 index, const u32* levels, KEYMAP_MODIFIER held) {
    const INPUT_BINDING* binding = &map->bindings[index].binding;
    u32 level = levels[map->actions[map->bindings[index].action].set];
    if (level == 0 || (binding->modifiers & ~held) != 0) return false;
    if (binding->source == INPUT_SOURCE_KEY && input_keymaps_suspended()) return false;
    if (binding->source == INPUT_SOURCE_GAMEPAD && input_gamepads_suspended()) return false;

    for (u32 i = 0; i < map->binding_count; ++i) {
        const INPUT_BINDING* other = &map->bindings[i].binding;
        if (i == index || !same_source(binding, other)) continue;
        u32 other_level = levels[map->actions[map->bindings[i].action].set];
        if (other_level > level) return false;
        // The same key with more modifiers, all held.
        if (other_level == level && (other->modifiers & ~held) == 0 && other->modifiers != binding->modifiers &&
            (binding->modifiers & ~other->modifiers) == 0) {
            return false;
        }
    }
    return true;
}

static f32 clamp_one(f32 value) {
    return value > 1.0f ? 1.0f : (value < -1.0f ? -1.0f : value);
}

void input_action_map_update(INPUT_ACTION_MAP* map, INPUT_ACTION_SNAPSHOT* snapshot) {
    Vector2 held_values[INPUT_MAX_ACTIONS];
    Vector2 distances[INPUT_MAX_ACTIONS];
    yzero_memory(held_values, sizeof(held_values));
    yzero_memory(distances, sizeof(distances));
    u64 taps = 0;
    u64 represses = 0;

    u32 levels[INPUT_MAX_ACTION_SETS] = {0};
    for (u32 i = 0; i < map->set_count; ++i) {
        if (map->set_blocks[i]) yzero_memory(levels, sizeof(levels));
        levels[map->set_stack[i]] = i + 1;
    }

    const KEYMAP_MODIFIER held = modifiers_held();
    const b8 pointer_suspended = input_pointer_suspended();
    for (u32 i = 0; i < map->binding_count; ++i) {
        INPUT_ACTION_BINDING* entry = &map->bindings[i];
        const INPUT_BINDING* binding = &entry->binding;
        const b8 is_button = map->actions[entry->action].type == INPUT_ACTION_BUTTON;
        SOURCE_READING reading = source_read(binding, map->gamepads);
        if (is_button && binding->source == INPUT_SOURCE_MOUSE_WHEEL) {
            // A press per step, also when one follows the other or a touchpad scrolls slowly.
            i32 steps[2];
            input_get_mouse_wheel_steps(&steps[0], &steps[1]);
            reading.value.x = (f32)steps[binding->code ? 0 : 1];
            reading.just_pressed = reading.held = reading.just_released = steps[binding->code ? 0 : 1] != 0;
        }

        b8 available = binding_available(map, i, levels, held);
        if (pointer_suspended) {
            if (binding->source == INPUT_SOURCE_MOUSE_WHEEL) available = false;
            // A press that began before stays valid until it is released, wherever the pointer goes.
            if (binding->source == INPUT_SOURCE_MOUSE_BUTTON && (!entry->was_available || reading.just_pressed || !reading.held)) available = false;
        }
        if (!available) {
            entry->was_available = false;
            entry->wait_for_release = false;
            continue;
        }
        // Held since before it could trigger, such as the Enter that closed a menu: not a new
        // press. Movement carries on, though.
        if (!entry->was_available && is_button && reading.held && !reading.just_pressed) entry->wait_for_release = true;
        entry->was_available = true;
        if (entry->wait_for_release) {
            if (reading.held && !reading.just_pressed) continue;
            entry->wait_for_release = false;
        }

        Vector2 scaled = binding_has_two_values(binding)
                             ? (Vector2){{{reading.value.x * binding->scale.x, reading.value.y * binding->scale.y}}}
                             : (Vector2){{{reading.value.x * binding->scale.x, reading.value.x * binding->scale.y}}};
        Vector2* total = reading.is_distance ? &distances[entry->action] : &held_values[entry->action];
        total->x += scaled.x;
        total->y += scaled.y;
        if (is_button && reading.just_pressed) {
            if (!reading.held) taps |= 1ull << entry->action;
            else if (reading.just_released) represses |= 1ull << entry->action;
        }
    }

    input_action_snapshot_begin(snapshot, input_tick_get());
    for (u32 i = 0; i < map->action_count; ++i) {
        const u64 bit = 1ull << i;
        const b8 was_down = (snapshot->previous_down & bit) != 0;
        Vector2 value = held_values[i];
        b8 down;
        if (map->actions[i].type == INPUT_ACTION_BUTTON) {
            // Sticks and scroll steps can press a button too: how far matters, not which way.
            f32 length = Vector2_length(value) + Vector2_length(distances[i]);
            value = (Vector2){{{length > 1.0f ? 1.0f : length, 0.0f}}};
            down = value.x >= (was_down ? BUTTON_UP_VALUE : BUTTON_DOWN_VALUE);
        } else {
            if (map->actions[i].type == INPUT_ACTION_AXIS) {
                value = (Vector2){{{clamp_one(value.x), 0.0f}}};
                distances[i].y = 0.0f;
            } else {
                f32 length = Vector2_length(value);
                if (length > 1.0f) value = (Vector2){{{value.x / length, value.y / length}}};
            }
            value.x += distances[i].x;
            value.y += distances[i].y;
            down = value.x != 0.0f || value.y != 0.0f;
        }
        input_action_set(snapshot, (INPUT_ACTION)i, down, value);
        if ((taps & bit) && !down && !was_down) {
            snapshot->pressed |= bit;
            snapshot->released |= bit;
        }
        if ((represses & bit) && down && was_down) {
            snapshot->pressed |= bit;
            snapshot->released |= bit;
        }
    }
    if (snapshot->down) input_actions_held_set();
}
//END Map update

//START Files
b8 input_action_map_save(const INPUT_ACTION_MAP* map, const char* path) {
    FILE_HANDLE file;
    if (!filesystem_open(path, FILE_MODE_WRITE, false, &file)) return false;
    b8 ok = filesystem_write_line(&file, "# action source x y dead_zone");
    for (u32 action = 0; action < map->action_count && ok; ++action) {
        char line[256];
        u32 count = input_action_binding_count(map, (INPUT_ACTION)action);
        if (count == 0) {
            snprintf(line, sizeof(line), "%s none", map->actions[action].name);
            ok = filesystem_write_line(&file, line);
        }
        for (u32 i = 0; i < count && ok; ++i) {
            const INPUT_BINDING* binding = input_action_binding_get(map, (INPUT_ACTION)action, i);
            char text[INPUT_BINDING_TEXT_LENGTH];
            input_binding_to_text(binding, text);
            snprintf(line, sizeof(line), "%s %s %.9g %.9g %.9g", map->actions[action].name, text,
                     (f64)binding->scale.x, (f64)binding->scale.y, (f64)binding->dead_zone);
            ok = filesystem_write_line(&file, line);
        }
    }
    filesystem_close(&file);
    if (!ok) PRINT_ERROR("input_action_map_save: failed to write '%s'.", path);
    return ok;
}

b8 input_action_map_load(INPUT_ACTION_MAP* map, const char* path) {
    FILE_HANDLE file;
    if (!filesystem_open(path, FILE_MODE_READ, false, &file)) return false;
    char line[256];
    char* buffer = line;
    u64 length = 0;
    u64 replaced = 0;  // actions whose old bindings are gone already
    while (filesystem_read_line(&file, sizeof(line), &buffer, &length)) {
        char name[INPUT_ACTION_NAME_LENGTH];
        char text[INPUT_BINDING_TEXT_LENGTH];
        f32 x = 0.0f, y = 0.0f, dead_zone = 0.0f;
        i32 fields = sscanf(line, "%31s %95s %f %f %f", name, text, &x, &y, &dead_zone);
        if (fields < 1 || name[0] == '#') continue;

        INPUT_ACTION action = input_action_find(map, name);
        INPUT_BINDING binding = {0};
        const b8 none = fields >= 2 && strcmp(text, "none") == 0;
        const b8 readable = none || (fields >= 2 && input_binding_from_text(text, &binding));
        if (action == INPUT_ACTION_INVALID || !readable) {
            PRINT_WARNING("input_action_map_load: skipped a line for '%s' in '%s'.", name, path);
            continue;
        }
        if (!((replaced >> action) & 1)) {
            input_action_unbind_all(map, action);
            replaced |= 1ull << action;
        }
        if (none) continue;
        if (fields >= 4) binding.scale = (Vector2){{{x, y}}};
        if (fields >= 5) binding.dead_zone = dead_zone;
        input_action_bind(map, action, binding);
    }
    filesystem_close(&file);
    return true;
}
//END Files
