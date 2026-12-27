# Input actions

Names such as "jump" in place of keys, which players can change.

```c
#include "input/input_action.h"
```

Named actions ("jump", "move") that game code reads instead of keys.

- An [`INPUT_ACTION_MAP`](#input_action_map) says which actions there are and what triggers them. It is plain data with fixed sizes and no allocations: copy it to give a player their own bindings.
- An [`INPUT_ACTION_SNAPSHOT`](#input_action_snapshot) holds one player's action values for one tick. Also plain data. [`input_action_map_update`](#input_action_map_update) fills it from the current input state. A network packet, a replay or an AI can fill it just as well, so game code that reads only snapshots works with them all.

### INPUT_MAX_ACTIONS

```c
#define INPUT_MAX_ACTIONS 64
```

At most 64: snapshots keep one bit per action.

### INPUT_MAX_ACTION_BINDINGS

```c
#define INPUT_MAX_ACTION_BINDINGS 256
```

### INPUT_MAX_ACTION_SETS

```c
#define INPUT_MAX_ACTION_SETS 8
```

### INPUT_ACTION_NAME_LENGTH

```c
#define INPUT_ACTION_NAME_LENGTH 32
```

### INPUT_BINDING_TEXT_LENGTH

```c
#define INPUT_BINDING_TEXT_LENGTH 96
```

The length of the longest binding text, terminator included.

### INPUT_ACTION

```c
typedef u16 INPUT_ACTION;
```

An action's index in its map: the order they were added in, so keep that order the same everywhere.

### INPUT_ACTION_INVALID

```c
#define INPUT_ACTION_INVALID ((INPUT_ACTION)0xFFFF)
```

### E_INPUT_ACTION_TYPE

```c
typedef enum E_INPUT_ACTION_TYPE {
    // Down or up, such as "jump".
    INPUT_ACTION_BUTTON,
    // One value in x, -1..1, such as "throttle".
    INPUT_ACTION_AXIS,
    // A direction no longer than 1, such as "move".
    INPUT_ACTION_VECTOR2
} E_INPUT_ACTION_TYPE;
```

## Bindings

### E_INPUT_SOURCE

```c
typedef enum E_INPUT_SOURCE {
    INPUT_SOURCE_NONE,
    INPUT_SOURCE_KEY,           // code: E_KEYS
    INPUT_SOURCE_MOUSE_BUTTON,  // code: E_BUTTONS
    INPUT_SOURCE_MOUSE_MOVE,    // pixels moved this tick; not limited to 1
    INPUT_SOURCE_MOUSE_WHEEL,   // code: 0 vertical, 1 horizontal. Steps this tick, up and right positive; not limited to 1
    INPUT_SOURCE_XR,            // code: E_INPUT_XR_CONTROL, on the binding's hand
    INPUT_SOURCE_GAMEPAD        // code: E_INPUT_GAMEPAD_CONTROL, on any gamepad the map listens to
} E_INPUT_SOURCE;
```

### E_INPUT_XR_CONTROL

```c
typedef enum E_INPUT_XR_CONTROL {
    INPUT_XR_THUMBSTICK,
    INPUT_XR_TRIGGER,
    INPUT_XR_GRIP,
    INPUT_XR_PRIMARY,
    INPUT_XR_SECONDARY,
    INPUT_XR_THUMBSTICK_CLICK,
    INPUT_XR_MENU,
    INPUT_XR_CONTROL_COUNT
} E_INPUT_XR_CONTROL;
```

### E_INPUT_GAMEPAD_CONTROL

```c
typedef enum E_INPUT_GAMEPAD_CONTROL {
    INPUT_GAMEPAD_LEFT_TRIGGER = GAMEPAD_BUTTON_COUNT,
    INPUT_GAMEPAD_RIGHT_TRIGGER,
    INPUT_GAMEPAD_LEFT_STICK,
    INPUT_GAMEPAD_RIGHT_STICK,
    INPUT_GAMEPAD_CONTROL_COUNT
} E_INPUT_GAMEPAD_CONTROL;
```

The buttons, then these.

### INPUT_BINDING

```c
typedef struct INPUT_BINDING {
    // An E_INPUT_SOURCE.
    u8 source;
    // An E_XR_HAND, for INPUT_SOURCE_XR.
    u8 hand;
    u16 code;
    // Keys only: modifiers that must be held.
    KEYMAP_MODIFIER modifiers;
    // What the source adds to the action. A source with one value v (a key gives 0 or 1)
    // adds v * scale; one with two values adds (x * scale.x, y * scale.y).
    Vector2 scale;
    // Analog sources: values below this count as 0, the rest is stretched to 0..1.
    f32 dead_zone;
} INPUT_BINDING;
```

One thing that triggers an action. Make them with the `input_binding_*` functions.

### input_binding_key

```c
INPUT_BINDING input_binding_key(E_KEYS key, KEYMAP_MODIFIER modifiers, f32 x, f32 y);
```

A key. x and y are what it adds while held: for "move", W is (0, 1) and A is (-1, 0). Buttons use x = 1.

### input_binding_mouse_button

```c
INPUT_BINDING input_binding_mouse_button(E_BUTTONS button, f32 x, f32 y);
```

### input_binding_mouse_move

```c
INPUT_BINDING input_binding_mouse_move(f32 x, f32 y);
```

Mouse movement is a distance, while sticks and keys give a speed to multiply by delta time. Use separate actions for the two, such as "`look_by`" and "look".

### input_binding_mouse_wheel

```c
INPUT_BINDING input_binding_mouse_wheel(f32 x, f32 y);
```

Up and down. On a button action, every whole step is a press.

### input_binding_mouse_wheel_horizontal

```c
INPUT_BINDING input_binding_mouse_wheel_horizontal(f32 x, f32 y);
```

Left and right: touchpads, and wheels that tilt.

### input_binding_xr

```c
INPUT_BINDING input_binding_xr(E_XR_HAND hand, E_INPUT_XR_CONTROL control, f32 x, f32 y);
```

Starts with a dead zone of 0.15 for the thumbstick.

### input_binding_gamepad

```c
INPUT_BINDING input_binding_gamepad(u32 control, f32 x, f32 y);
```

An [`E_GAMEPAD_BUTTONS`](input.md#e_gamepad_buttons) or an [`E_INPUT_GAMEPAD_CONTROL`](#e_input_gamepad_control). Starts with a dead zone of 0.15 for sticks and 0.05 for triggers.

### input_binding_to_text

```c
void input_binding_to_text(const INPUT_BINDING* binding, char* out_text);
```

The binding's source as text, such as "key:ctrl+s", "mouse:left" or "gamepad:`left_stick`". Used in saved files, and good enough for a settings screen.

- `out_text`: At least [`INPUT_BINDING_TEXT_LENGTH`](#input_binding_text_length) bytes.

### input_binding_from_text

```c
b8 input_binding_from_text(const char* text, INPUT_BINDING* out_binding);
```

Reads such text. Scale becomes (1, 1) for sources with two values, otherwise (1, 0).

### input_binding_capture

```c
b8 input_binding_capture(INPUT_BINDING* out_binding);
```

For "press a key to rebind": call every frame until it returns true. Takes the key (with its modifiers), mouse button, gamepad button or trigger, or XR button pressed this tick. A modifier on its own counts when it is released. The scale is (1, 0).

## Snapshot

### INPUT_ACTION_SNAPSHOT

```c
typedef struct INPUT_ACTION_SNAPSHOT {
    u64 tick;
    // One bit per action.
    u64 down;
    u64 previous_down;
    // Changes this tick. Both are set for a tap within the tick.
    u64 pressed;
    u64 released;
    Vector2 values[INPUT_MAX_ACTIONS];
} INPUT_ACTION_SNAPSHOT;
```

One player's actions for one tick.

### input_action_down

```c
b8 input_action_down(const INPUT_ACTION_SNAPSHOT* snapshot, INPUT_ACTION action);
```

### input_action_just_pressed

```c
b8 input_action_just_pressed(const INPUT_ACTION_SNAPSHOT* snapshot, INPUT_ACTION action);
```

### input_action_just_released

```c
b8 input_action_just_released(const INPUT_ACTION_SNAPSHOT* snapshot, INPUT_ACTION action);
```

### input_action_value

```c
f32 input_action_value(const INPUT_ACTION_SNAPSHOT* snapshot, INPUT_ACTION action);
```

The x value: 0..1 for buttons (how far a trigger is pulled), -1..1 for axes.

### input_action_vector2

```c
Vector2 input_action_vector2(const INPUT_ACTION_SNAPSHOT* snapshot, INPUT_ACTION action);
```

### input_action_snapshot_begin

```c
void input_action_snapshot_begin(INPUT_ACTION_SNAPSHOT* snapshot, u64 tick);
```

To fill a snapshot without a map (network, AI): begin the tick, then set every action that isn't at rest. Presses and releases follow from the previous tick.

### input_action_set

```c
void input_action_set(INPUT_ACTION_SNAPSHOT* snapshot, INPUT_ACTION action, b8 down, Vector2 value);
```

Sets an action in the tick. Also works after [`input_action_map_update`](#input_action_map_update), for example for on-screen controls.

## Map

### INPUT_ACTION_INFO

```c
typedef struct INPUT_ACTION_INFO {
    char name[INPUT_ACTION_NAME_LENGTH];
    // An E_INPUT_ACTION_TYPE.
    u8 type;
    u8 set;
} INPUT_ACTION_INFO;
```

### INPUT_ACTION_BINDING

```c
typedef struct INPUT_ACTION_BINDING {
    INPUT_BINDING binding;
    INPUT_ACTION action;
    // Could trigger last tick.
    b8 was_available;
    // Was already held when it became available: ignored until released.
    b8 wait_for_release;
} INPUT_ACTION_BINDING;
```

### INPUT_ACTION_MAP

```c
typedef struct INPUT_ACTION_MAP {
    INPUT_ACTION_INFO actions[INPUT_MAX_ACTIONS];
    INPUT_ACTION_BINDING bindings[INPUT_MAX_ACTION_BINDINGS];
    u32 action_count;
    u32 binding_count;
    // The active sets, bottom to top.
    u8 set_stack[INPUT_MAX_ACTION_SETS];
    b8 set_blocks[INPUT_MAX_ACTION_SETS];
    u32 set_count;
    // One bit per gamepad index it listens to; all by default. Change it directly, to give each player their own.
    u32 gamepads;
} INPUT_ACTION_MAP;
```

Use the functions below rather than changing it directly.

### input_action_map_init

```c
void input_action_map_init(INPUT_ACTION_MAP* map);
```

Starts empty, with set 0 active.

### input_action_add

```c
INPUT_ACTION input_action_add(INPUT_ACTION_MAP* map, const char* name, E_INPUT_ACTION_TYPE type, u32 set);
```

Adds an action.

- `name`: Letters, digits and underscores; unique in the map. Used in saved files.
- `set`: Which set it belongs to, less than [`INPUT_MAX_ACTION_SETS`](#input_max_action_sets), such as 0 for gameplay and 1 for menus.

**Returns:** [`INPUT_ACTION_INVALID`](#input_action_invalid) if the name is not valid or the map is full.

### input_action_find

```c
INPUT_ACTION input_action_find(const INPUT_ACTION_MAP* map, const char* name);
```

### input_action_bind

```c
b8 input_action_bind(INPUT_ACTION_MAP* map, INPUT_ACTION action, INPUT_BINDING binding);
```

### input_action_binding_count

```c
u32 input_action_binding_count(const INPUT_ACTION_MAP* map, INPUT_ACTION action);
```

The number of bindings an action has.

### input_action_binding_get

```c
const INPUT_BINDING* input_action_binding_get(const INPUT_ACTION_MAP* map, INPUT_ACTION action, u32 index);
```

An action's binding by index, or 0. Valid until the map's bindings change.

### input_action_rebind

```c
b8 input_action_rebind(INPUT_ACTION_MAP* map, INPUT_ACTION action, u32 index, INPUT_BINDING binding);
```

Changes what triggers a binding, and keeps what it does: rebinding W in "move" to the up arrow still moves forward. Between a source with one value and one with two, the scale can't be kept, so the new binding's own is used.

### input_action_unbind

```c
b8 input_action_unbind(INPUT_ACTION_MAP* map, INPUT_ACTION action, u32 index);
```

### input_action_unbind_all

```c
void input_action_unbind_all(INPUT_ACTION_MAP* map, INPUT_ACTION action);
```

### input_action_set_push

```c
b8 input_action_set_push(INPUT_ACTION_MAP* map, u32 set, b8 blocks_below);
```

Activates a set on top of the others. A key bound in it no longer triggers the sets below.

- `blocks_below`: True to turn all sets below off meanwhile, as for a pause menu.

### input_action_set_pop

```c
b8 input_action_set_pop(INPUT_ACTION_MAP* map);
```

Deactivates the top set. A button still held then doesn't trigger the sets below.

### input_action_map_update

```c
void input_action_map_update(INPUT_ACTION_MAP* map, INPUT_ACTION_SNAPSHOT* snapshot);
```

Fills the snapshot for this tick from the current input state. Call once per tick, before `input_update`.

- Of two bindings with the same key, the one with more held modifiers wins: Ctrl+S doesn't also trigger S.
- Keys do nothing while `input_keymaps_suspend` is on, gamepads while `input_gamepads_suspend` is, and mouse buttons and the wheel while `input_pointer_suspend` is.

### input_action_map_save

```c
b8 input_action_map_save(const INPUT_ACTION_MAP* map, const char* path);
```

Saves all bindings as text, one per line.

### input_action_map_load

```c
b8 input_action_map_load(INPUT_ACTION_MAP* map, const char* path);
```

Loads saved bindings. Actions in the file get only the bindings listed there. Actions not in it keep theirs, so an action added in an update still has its default. Lines that can't be read are skipped with a warning.
