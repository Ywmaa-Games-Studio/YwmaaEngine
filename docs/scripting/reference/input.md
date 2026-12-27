# Input

Keys, mouse, touch, gamepads and headsets.

```c
#include "input/input.h"
```

### E_BUTTONS

```c
typedef enum E_BUTTONS {
    BUTTON_LEFT,
    BUTTON_RIGHT,
    BUTTON_MIDDLE,
    BUTTON_MAX_BUTTONS
} E_BUTTONS;
```

### E_KEYS

```c
typedef enum E_KEYS {
    KEY_BACKSPACE, KEY_ENTER, KEY_TAB, KEY_SHIFT, KEY_CONTROL,

    KEY_PAUSE, KEY_CAPITAL,

    KEY_ESCAPE,

    KEY_CONVERT, KEY_NONCONVERT, KEY_ACCEPT, KEY_MODECHANGE,

    KEY_SPACE, KEY_PAGEUP, KEY_PAGEDOWN, KEY_END, KEY_HOME, KEY_LEFT, KEY_UP, KEY_RIGHT,
    KEY_DOWN, KEY_SELECT, KEY_PRINT, KEY_EXECUTE, KEY_PRINTSCREEN, KEY_INSERT, KEY_DELETE, KEY_HELP,

    KEY_0, KEY_1, KEY_2, KEY_3, KEY_4, KEY_5, KEY_6, KEY_7,
    KEY_8, KEY_9,

    KEY_A, KEY_B, KEY_C, KEY_D, KEY_E, KEY_F, KEY_G, KEY_H,
    KEY_I, KEY_J, KEY_K, KEY_L, KEY_M, KEY_N, KEY_O, KEY_P,
    KEY_Q, KEY_R, KEY_S, KEY_T, KEY_U, KEY_V, KEY_W, KEY_X,
    KEY_Y, KEY_Z,

    KEY_LSUPER, KEY_RSUPER, KEY_APPS,

    KEY_SLEEP,

    KEY_NUMPAD0, KEY_NUMPAD1, KEY_NUMPAD2, KEY_NUMPAD3, KEY_NUMPAD4, KEY_NUMPAD5, KEY_NUMPAD6, KEY_NUMPAD7,
    KEY_NUMPAD8, KEY_NUMPAD9, KEY_MULTIPLY, KEY_ADD, KEY_SEPARATOR, KEY_SUBTRACT, KEY_DECIMAL, KEY_DIVIDE,
    KEY_F1, KEY_F2, KEY_F3, KEY_F4, KEY_F5, KEY_F6, KEY_F7, KEY_F8,
    KEY_F9, KEY_F10, KEY_F11, KEY_F12, KEY_F13, KEY_F14, KEY_F15, KEY_F16,
    KEY_F17, KEY_F18, KEY_F19, KEY_F20, KEY_F21, KEY_F22, KEY_F23, KEY_F24,

    KEY_NUMLOCK, KEY_SCROLL,

    KEY_NUMPAD_EQUAL,

    KEY_LSHIFT, KEY_RSHIFT, KEY_LCONTROL, KEY_RCONTROL, KEY_LALT, KEY_RALT,

    KEY_SEMICOLON, KEY_APOSTROPHE, KEY_QUOTE, KEY_EQUAL, KEY_COMMA, KEY_MINUS, KEY_PERIOD, KEY_SLASH,
    KEY_GRAVE,

    KEY_LBRACKET, KEY_PIPE, KEY_BACKSLASH, KEY_RBRACKET,

    KEYS_MAX_KEYS = 0xFF
} E_KEYS;
```

ASCII keys info from here https://www.ascii-code.com/

### input_tick_get

```c
u64 input_tick_get(void);
```

Counts `input_update` calls. Set it to line up with another machine's ticks.

### input_has_focus

```c
b8 input_has_focus(void);
```

The window has keyboard focus.

## Keyboard

### input_is_key_just_pressed

```c
b8 input_is_key_just_pressed(E_KEYS key);
```

True if the key went down (or up) since the previous frame. Also true for a tap that was pressed and released within one frame, where [`input_is_key_pressed`](#input_is_key_pressed) never becomes true.

### input_is_key_just_released

```c
b8 input_is_key_just_released(E_KEYS key);
```

### input_is_key_pressed

```c
b8 input_is_key_pressed(E_KEYS key);
```

### input_is_key_released

```c
b8 input_is_key_released(E_KEYS key);
```

### input_was_key_released

```c
b8 input_was_key_released(E_KEYS key);
```

### input_was_key_pressed

```c
b8 input_was_key_pressed(E_KEYS key);
```

### INPUT_MAX_COMPOSITION

```c
#define INPUT_MAX_COMPOSITION 512
```

Longer compositions are cut off. In bytes.

### input_get_composition

```c
b8 input_get_composition(const char** out_text, u32* out_length, u32* out_cursor_start, u32* out_cursor_end);
```

The text being composed, by an input method or an on-screen keyboard: shown at the caret, but not typed yet (`EVENT_CODE_TEXT_COMPOSITION`).

- `out_text`: UTF-8, valid until it changes. Also ends with a 0.
- `out_length`: In bytes.
- `out_cursor_start`: The cursor or selection inside the text, in bytes.
- `out_cursor_end`: Equal to the start when nothing is selected.

**Returns:** Whether anything is being composed.

## Mouse

### input_is_button_just_pressed

```c
b8 input_is_button_just_pressed(E_BUTTONS button);
```

Like the key versions, these also catch a click that starts and ends within one frame.

### input_is_button_just_released

```c
b8 input_is_button_just_released(E_BUTTONS button);
```

### input_is_button_pressed

```c
b8 input_is_button_pressed(E_BUTTONS button);
```

### input_is_button_released

```c
b8 input_is_button_released(E_BUTTONS button);
```

### input_was_button_pressed

```c
b8 input_was_button_pressed(E_BUTTONS button);
```

### input_was_button_released

```c
b8 input_was_button_released(E_BUTTONS button);
```

### input_get_mouse_position

```c
void input_get_mouse_position(i32* x, i32* y);
```

### input_get_previous_mouse_position

```c
void input_get_previous_mouse_position(i32* x, i32* y);
```

### input_get_mouse_motion

```c
void input_get_mouse_motion(f32* x, f32* y);
```

How far the mouse moved this frame, in pixels, right and down positive. While the mouse is locked this keeps going, where the position stays the same.

### input_mouse_lock

```c
void input_mouse_lock(b8 lock);
```

Hides the cursor and keeps it in place, for looking around or for dragging without an edge. Read the movement with [`input_get_mouse_motion`](#input_get_mouse_motion). Cheap to call every frame.

Losing focus frees the mouse, and focus or a click on the page locks it again, until this is called with false. Only for the engine's own input state. Does nothing on Android.

### input_mouse_locked

```c
b8 input_mouse_locked(void);
```

Whether the mouse is locked now. It can take a moment, and may not happen at all: browsers allow it only after a click, and end it when the user presses Escape.

### INPUT_WHEEL_STEP_PIXELS

```c
#define INPUT_WHEEL_STEP_PIXELS 48.0f
```

What a touchpad scrolls in pixels to count as one wheel step.

### input_get_mouse_wheel

```c
void input_get_mouse_wheel(f32* x, f32* y);
```

Scrolling since the previous frame, right and up positive. 1 is one step of a normal wheel; touchpads and finer wheels give fractions.

### input_get_mouse_wheel_steps

```c
void input_get_mouse_wheel_steps(i32* x, i32* y);
```

The same in whole steps, for what can only go one by one, such as switching weapons. Fractions add up to steps.

## Touch

### INPUT_TOUCH

```c
typedef struct INPUT_TOUCH {
    // Identifies the finger, stays the same while it is on the screen.
    u32 id;
    i16 x;
    i16 y;
} INPUT_TOUCH;
```

### input_get_touch_count

```c
u32 input_get_touch_count(void);
```

The number of fingers currently on the screen.

### input_get_touch

```c
b8 input_get_touch(u32 index, INPUT_TOUCH* out_touch);
```

Obtains a finger currently on the screen, in the order they were pressed.

- `index`: The touch index, less than [`input_get_touch_count()`](#input_get_touch_count).
- `out_touch`: A pointer to hold the touch.

**Returns:** True if the index is valid; otherwise false.

### input_get_previous_touch

```c
b8 input_get_previous_touch(u32 id, INPUT_TOUCH* out_touch);
```

Obtains where the given finger was on the previous frame.

- `id`: The touch id.
- `out_touch`: A pointer to hold the touch.

**Returns:** True if the finger was on the screen in the previous frame; otherwise false (it was just pressed).

### INPUT_MAX_TOUCH_CHANGES

```c
#define INPUT_MAX_TOUCH_CHANGES 64
```

Past this many in one frame, fingers landing and lifting are left out of [`input_get_touch_change`](#input_get_touch_change).

### INPUT_TOUCH_CHANGE

```c
typedef struct INPUT_TOUCH_CHANGE {
    u32 id;
    i16 x;
    i16 y;
    // It landed; otherwise it lifted.
    b8 pressed;
    // It lifted because the system took it over, so it isn't a tap.
    b8 cancelled;
} INPUT_TOUCH_CHANGE;
```

A finger that landed or lifted.

### input_get_touch_change

```c
b8 input_get_touch_change(u32 index, INPUT_TOUCH_CHANGE* out_change);
```

The fingers that landed and lifted this frame, in order. Also has taps that start and end within the frame. For whole gestures, see `input_gesture.h`.

**Returns:** False once index is past the last.

### INPUT_TOUCHPAD_PINCH

```c
typedef struct INPUT_TOUCHPAD_PINCH {
    // The fingers are on the touchpad now.
    b8 active;
    // It started or ended this frame; both for one that is shorter than a frame.
    b8 began;
    b8 ended;
    // With ended: the system took it over. Undo it, if you can.
    b8 cancelled;
    // This frame's movement, in pixels.
    Vector2 pan;
    // This frame's zoom: 1 for none, above 1 when the fingers spread.
    f32 scale;
    // This frame's turn in radians, clockwise.
    f32 rotation;
} INPUT_TOUCHPAD_PINCH;
```

Two fingers on a touchpad spreading, closing or turning, at the mouse pointer.

### input_get_touchpad_pinch

```c
b8 input_get_touchpad_pinch(INPUT_TOUCHPAD_PINCH* out_pinch);
```

The touchpad pinch of this frame. `INPUT_GESTURES` takes it too, so views that use that don't need this.

**Returns:** False when there is none.

## Gamepads

### E_GAMEPAD_BUTTONS

```c
typedef enum E_GAMEPAD_BUTTONS {
    GAMEPAD_BUTTON_SOUTH,
    GAMEPAD_BUTTON_EAST,
    GAMEPAD_BUTTON_WEST,
    GAMEPAD_BUTTON_NORTH,
    GAMEPAD_BUTTON_LEFT_SHOULDER,
    GAMEPAD_BUTTON_RIGHT_SHOULDER,
    // View, Share, Create or Minus.
    GAMEPAD_BUTTON_BACK,
    // Menu, Options or Plus.
    GAMEPAD_BUTTON_START,
    // The logo button. The system often keeps it for itself.
    GAMEPAD_BUTTON_GUIDE,
    GAMEPAD_BUTTON_LEFT_STICK,
    GAMEPAD_BUTTON_RIGHT_STICK,
    GAMEPAD_BUTTON_DPAD_UP,
    GAMEPAD_BUTTON_DPAD_DOWN,
    GAMEPAD_BUTTON_DPAD_LEFT,
    GAMEPAD_BUTTON_DPAD_RIGHT,
    GAMEPAD_BUTTON_COUNT
} E_GAMEPAD_BUTTONS;
```

Buttons by position, since what is printed on them differs: SOUTH is A on Xbox, Cross on PlayStation and B on Nintendo.

### E_GAMEPAD_AXES

```c
typedef enum E_GAMEPAD_AXES {
    GAMEPAD_AXIS_LEFT_X,
    GAMEPAD_AXIS_LEFT_Y,
    GAMEPAD_AXIS_RIGHT_X,
    GAMEPAD_AXIS_RIGHT_Y,
    GAMEPAD_AXIS_LEFT_TRIGGER,
    GAMEPAD_AXIS_RIGHT_TRIGGER,
    GAMEPAD_AXIS_COUNT
} E_GAMEPAD_AXES;
```

Sticks are -1..1, with right and up positive. Triggers are 0..1. No dead zone is applied.

### INPUT_GAMEPAD_INFO

```c
typedef struct INPUT_GAMEPAD_INFO {
    char name[64];
    // USB ids, 0 if unknown. The vendor tells which button names to show.
    u16 vendor;
    u16 product;
} INPUT_GAMEPAD_INFO;
```

### input_gamepad_connected

```c
b8 input_gamepad_connected(u32 index);
```

Whether a gamepad is connected. Indices are 0 to `INPUT_MAX_GAMEPADS` - 1, and stay the same while it is connected.

### input_gamepad_info

```c
b8 input_gamepad_info(u32 index, INPUT_GAMEPAD_INFO* out_info);
```

False if it isn't connected. During a replay the name is not known.

### input_is_gamepad_button_pressed

```c
b8 input_is_gamepad_button_pressed(u32 index, E_GAMEPAD_BUTTONS button);
```

### input_is_gamepad_button_just_pressed

```c
b8 input_is_gamepad_button_just_pressed(u32 index, E_GAMEPAD_BUTTONS button);
```

Like the key versions, these also catch a tap within one frame.

### input_is_gamepad_button_just_released

```c
b8 input_is_gamepad_button_just_released(u32 index, E_GAMEPAD_BUTTONS button);
```

### input_get_gamepad_axis

```c
f32 input_get_gamepad_axis(u32 index, E_GAMEPAD_AXES axis);
```

### input_get_previous_gamepad_axis

```c
f32 input_get_previous_gamepad_axis(u32 index, E_GAMEPAD_AXES axis);
```

### input_gamepad_rumble

```c
b8 input_gamepad_rumble(u32 index, f32 low, f32 high, f32 seconds);
```

Makes a gamepad vibrate, replacing any vibration still going on.

- `low`: The strength of the heavy motor, 0..1.
- `high`: The strength of the light motor, 0..1.
- `seconds`: At most 5. Zero stops it.

**Returns:** False if the gamepad can't, or if the current input state isn't the engine's own.

## Vibration of the device itself, such as a phone

### E_INPUT_HAPTIC

```c
typedef enum E_INPUT_HAPTIC {
    // The lightest: a value passes a step, such as a slider or a wheel of numbers.
    INPUT_HAPTIC_TICK,
    // A button or key was pressed.
    INPUT_HAPTIC_PRESS,
    // The strongest: a long press was recognized, or something was picked up.
    INPUT_HAPTIC_LONG_PRESS,
    INPUT_HAPTIC_COUNT
} E_INPUT_HAPTIC;
```

Short vibrations that answer a touch.

### input_haptic

```c
b8 input_haptic(E_INPUT_HAPTIC haptic);
```

Answers a touch with a short vibration. Android only does it if the user has touch vibration turned on.

**Returns:** False if the device can't, or if the current input state isn't the engine's own.

### input_vibrate

```c
b8 input_vibrate(f32 strength, f32 seconds);
```

Makes the device vibrate, for games. Replaces any vibration still going on. For gamepads, see [`input_gamepad_rumble`](#input_gamepad_rumble).

- `strength`: 0..1. Browsers and some phones have only one strength.
- `seconds`: At most 5. Zero stops it.

**Returns:** Like [`input_haptic`](#input_haptic).

## Headsets (XR)

### E_XR_HAND

```c
typedef enum E_XR_HAND {
    XR_HAND_LEFT = 0,
    XR_HAND_RIGHT = 1,
    XR_HAND_COUNT = 2
} E_XR_HAND;
```

### INPUT_XR_CONTROLLER

```c
typedef struct INPUT_XR_CONTROLLER {
    // True while the controller's pose is being tracked.
    b8 active;
    // Grip pose in the XR tracking space (meters), same space as the head pose.
    Vector3 position;
    Quaternion orientation;
    // Where the controller points: along -Z of this pose. Same space; aim_active while it is tracked.
    b8 aim_active;
    Vector3 aim_position;
    Quaternion aim_orientation;
    // Thumbstick (or trackpad), -1..1 with +y forward/up.
    Vector2 thumbstick;
    // Analog trigger and grip, 0..1.
    f32 trigger;
    f32 grip;
    // A/X button.
    b8 primary_button;
    // B/Y button.
    b8 secondary_button;
    b8 thumbstick_click;
    b8 menu_button;
} INPUT_XR_CONTROLLER;
```

### E_XR_JOINT

```c
typedef enum E_XR_JOINT {
    XR_JOINT_PALM = 0,
    XR_JOINT_WRIST,
    XR_JOINT_THUMB_METACARPAL,
    XR_JOINT_THUMB_PROXIMAL,
    XR_JOINT_THUMB_DISTAL,
    XR_JOINT_THUMB_TIP,
    XR_JOINT_INDEX_METACARPAL,
    XR_JOINT_INDEX_PROXIMAL,
    XR_JOINT_INDEX_INTERMEDIATE,
    XR_JOINT_INDEX_DISTAL,
    XR_JOINT_INDEX_TIP,
    XR_JOINT_MIDDLE_METACARPAL,
    XR_JOINT_MIDDLE_PROXIMAL,
    XR_JOINT_MIDDLE_INTERMEDIATE,
    XR_JOINT_MIDDLE_DISTAL,
    XR_JOINT_MIDDLE_TIP,
    XR_JOINT_RING_METACARPAL,
    XR_JOINT_RING_PROXIMAL,
    XR_JOINT_RING_INTERMEDIATE,
    XR_JOINT_RING_DISTAL,
    XR_JOINT_RING_TIP,
    XR_JOINT_LITTLE_METACARPAL,
    XR_JOINT_LITTLE_PROXIMAL,
    XR_JOINT_LITTLE_INTERMEDIATE,
    XR_JOINT_LITTLE_DISTAL,
    XR_JOINT_LITTLE_TIP,
    XR_JOINT_COUNT
} E_XR_JOINT;
```

The joints of a tracked hand, in OpenXR's order. PROXIMAL is the knuckle.

### E_XR_FINGER

```c
typedef enum E_XR_FINGER {
    XR_FINGER_INDEX = 0,
    XR_FINGER_MIDDLE,
    XR_FINGER_RING,
    XR_FINGER_LITTLE,
    XR_FINGER_COUNT
} E_XR_FINGER;
```

The fingers that can pinch: touch the thumb.

### INPUT_XR_JOINT

```c
typedef struct INPUT_XR_JOINT {
    // In the XR tracking space (meters), same space as the head pose.
    Vector3 position;
    // -Z goes on towards the fingertip, +Y out of the back of the hand.
    Quaternion orientation;
    // From the joint to the skin, in meters.
    f32 radius;
} INPUT_XR_JOINT;
```

### INPUT_XR_HAND

```c
typedef struct INPUT_XR_HAND {
    // True while the hand is tracked. Otherwise everything else is 0.
    b8 active;
    // Where the hand points: along -Z of this pose. Not aim_active while the hand makes the headset's own gesture.
    b8 aim_active;
    Vector3 aim_position;
    Quaternion aim_orientation;
    // How close each finger is to the thumb, 0..1, by E_XR_FINGER.
    f32 pinch[XR_FINGER_COUNT];
    // Whether it touches the thumb.
    b8 pinching[XR_FINGER_COUNT];
    // By E_XR_JOINT.
    INPUT_XR_JOINT joints[XR_JOINT_COUNT];
} INPUT_XR_HAND;
```

A hand that the headset sees, without a controller.

### input_xr_active

```c
b8 input_xr_active(void);
```

True while an XR session is running and feeding head, controller and hand input.

### input_get_xr_head

```c
b8 input_get_xr_head(Vector3* out_position, Quaternion* out_orientation);
```

Obtains the headset pose in the XR tracking space (meters).

**Returns:** True if the head is tracked; otherwise false.

### input_get_xr_controller

```c
void input_get_xr_controller(E_XR_HAND hand, INPUT_XR_CONTROLLER* out_controller);
```

### input_get_previous_xr_controller

```c
void input_get_previous_xr_controller(E_XR_HAND hand, INPUT_XR_CONTROLLER* out_controller);
```

### input_get_xr_hand

```c
b8 input_get_xr_hand(E_XR_HAND hand, INPUT_XR_HAND* out_hand);
```

Obtains a tracked hand. The player uses either a controller or the bare hand on each side: while one is active, the other isn't. Hands need a headset and runtime with hand tracking.

**Returns:** True if the hand is tracked; otherwise false, and `out_hand` is all 0.

### input_get_previous_xr_hand

```c
b8 input_get_previous_xr_hand(E_XR_HAND hand, INPUT_XR_HAND* out_hand);
```

## Pens: pressure, tilt and the eraser

### INPUT_PEN_SAMPLE

```c
typedef struct INPUT_PEN_SAMPLE {
    Vector2 position;
    f32 pressure;    // 0..1; 1 when the device has no pressure sensor
    Vector2 tilt;    // degrees the pen leans to the right and towards the user
    f64 timestamp;   // seconds
    b8 is_down;      // false: it lifted, or a pen is above the screen, where not all platforms send samples
    b8 is_pen;       // otherwise made from the mouse
    b8 is_eraser;    // the pen's other end
} INPUT_PEN_SAMPLE;
```

### input_pen_samples_get

```c
u32 input_pen_samples_get(INPUT_PEN_SAMPLE* out_samples, u32 max_count);
```

Drains queued pen samples recorded since the previous call, the newest `INPUT_MAX_PEN_SAMPLES` of them.

### input_keycode_str

```c
const char* input_keycode_str(E_KEYS key);
```

Returns a string representation of the provided key. Ex. "tab" for the tab key.

- `key`: 

**Returns:** const char\*
