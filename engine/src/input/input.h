#pragma once

#include "defines.h"
#include "math/math_types.h"
#include "platform/platform.h"

struct KEYMAP;
struct FRAME_DATA;

typedef enum E_BUTTONS {
    BUTTON_LEFT,
    BUTTON_RIGHT,
    BUTTON_MIDDLE,
    BUTTON_MAX_BUTTONS
} E_BUTTONS;

#define DEFINE_KEY(name, code) KEY_##name = code

// ASCII keys info from here https://www.ascii-code.com/
typedef enum E_KEYS {
    DEFINE_KEY(BACKSPACE, 0x08),
    DEFINE_KEY(ENTER, 0x0D),
    DEFINE_KEY(TAB, 0x09),
    DEFINE_KEY(SHIFT, 0x10),
    DEFINE_KEY(CONTROL, 0x11),

    DEFINE_KEY(PAUSE, 0x13),
    DEFINE_KEY(CAPITAL, 0x14),

    DEFINE_KEY(ESCAPE, 0x1B),

    DEFINE_KEY(CONVERT, 0x1C),
    DEFINE_KEY(NONCONVERT, 0x1D),
    DEFINE_KEY(ACCEPT, 0x1E),
    DEFINE_KEY(MODECHANGE, 0x1F),

    DEFINE_KEY(SPACE, 0x20),
    DEFINE_KEY(PAGEUP, 0x21),
    DEFINE_KEY(PAGEDOWN, 0x22),
    DEFINE_KEY(END, 0x23),
    DEFINE_KEY(HOME, 0x24),
    DEFINE_KEY(LEFT, 0x25),
    DEFINE_KEY(UP, 0x26),
    DEFINE_KEY(RIGHT, 0x27),
    DEFINE_KEY(DOWN, 0x28),
    DEFINE_KEY(SELECT, 0x29),
    DEFINE_KEY(PRINT, 0x2A),
    DEFINE_KEY(EXECUTE, 0x2B),
    DEFINE_KEY(PRINTSCREEN, 0x2C),
    DEFINE_KEY(INSERT, 0x2D),
    DEFINE_KEY(DELETE, 0x2E),
    DEFINE_KEY(HELP, 0x2F),
    
    DEFINE_KEY(0, 0x30),
    DEFINE_KEY(1, 0x31),
    DEFINE_KEY(2, 0x32),
    DEFINE_KEY(3, 0x33),
    DEFINE_KEY(4, 0x34),
    DEFINE_KEY(5, 0x35),
    DEFINE_KEY(6, 0x36),
    DEFINE_KEY(7, 0x37),
    DEFINE_KEY(8, 0x38),
    DEFINE_KEY(9, 0x39),

    DEFINE_KEY(A, 0x41),
    DEFINE_KEY(B, 0x42),
    DEFINE_KEY(C, 0x43),
    DEFINE_KEY(D, 0x44),
    DEFINE_KEY(E, 0x45),
    DEFINE_KEY(F, 0x46),
    DEFINE_KEY(G, 0x47),
    DEFINE_KEY(H, 0x48),
    DEFINE_KEY(I, 0x49),
    DEFINE_KEY(J, 0x4A),
    DEFINE_KEY(K, 0x4B),
    DEFINE_KEY(L, 0x4C),
    DEFINE_KEY(M, 0x4D),
    DEFINE_KEY(N, 0x4E),
    DEFINE_KEY(O, 0x4F),
    DEFINE_KEY(P, 0x50),
    DEFINE_KEY(Q, 0x51),
    DEFINE_KEY(R, 0x52),
    DEFINE_KEY(S, 0x53),
    DEFINE_KEY(T, 0x54),
    DEFINE_KEY(U, 0x55),
    DEFINE_KEY(V, 0x56),
    DEFINE_KEY(W, 0x57),
    DEFINE_KEY(X, 0x58),
    DEFINE_KEY(Y, 0x59),
    DEFINE_KEY(Z, 0x5A),

    DEFINE_KEY(LSUPER, 0x5B),
    DEFINE_KEY(RSUPER, 0x5C),
    DEFINE_KEY(APPS, 0x5D),

    DEFINE_KEY(SLEEP, 0x5F),

    DEFINE_KEY(NUMPAD0, 0x60),
    DEFINE_KEY(NUMPAD1, 0x61),
    DEFINE_KEY(NUMPAD2, 0x62),
    DEFINE_KEY(NUMPAD3, 0x63),
    DEFINE_KEY(NUMPAD4, 0x64),
    DEFINE_KEY(NUMPAD5, 0x65),
    DEFINE_KEY(NUMPAD6, 0x66),
    DEFINE_KEY(NUMPAD7, 0x67),
    DEFINE_KEY(NUMPAD8, 0x68),
    DEFINE_KEY(NUMPAD9, 0x69),
    DEFINE_KEY(MULTIPLY, 0x6A),
    DEFINE_KEY(ADD, 0x6B),
    DEFINE_KEY(SEPARATOR, 0x6C),
    DEFINE_KEY(SUBTRACT, 0x6D),
    DEFINE_KEY(DECIMAL, 0x6E),
    DEFINE_KEY(DIVIDE, 0x6F),
    DEFINE_KEY(F1, 0x70),
    DEFINE_KEY(F2, 0x71),
    DEFINE_KEY(F3, 0x72),
    DEFINE_KEY(F4, 0x73),
    DEFINE_KEY(F5, 0x74),
    DEFINE_KEY(F6, 0x75),
    DEFINE_KEY(F7, 0x76),
    DEFINE_KEY(F8, 0x77),
    DEFINE_KEY(F9, 0x78),
    DEFINE_KEY(F10, 0x79),
    DEFINE_KEY(F11, 0x7A),
    DEFINE_KEY(F12, 0x7B),
    DEFINE_KEY(F13, 0x7C),
    DEFINE_KEY(F14, 0x7D),
    DEFINE_KEY(F15, 0x7E),
    DEFINE_KEY(F16, 0x7F),
    DEFINE_KEY(F17, 0x80),
    DEFINE_KEY(F18, 0x81),
    DEFINE_KEY(F19, 0x82),
    DEFINE_KEY(F20, 0x83),
    DEFINE_KEY(F21, 0x84),
    DEFINE_KEY(F22, 0x85),
    DEFINE_KEY(F23, 0x86),
    DEFINE_KEY(F24, 0x87),

    DEFINE_KEY(NUMLOCK, 0x90),
    DEFINE_KEY(SCROLL, 0x91),

    DEFINE_KEY(NUMPAD_EQUAL, 0x92),

    DEFINE_KEY(LSHIFT, 0xA0),
    DEFINE_KEY(RSHIFT, 0xA1),
    DEFINE_KEY(LCONTROL, 0xA2),
    DEFINE_KEY(RCONTROL, 0xA3),
    DEFINE_KEY(LALT, 0xA4),
    DEFINE_KEY(RALT, 0xA5),

    DEFINE_KEY(SEMICOLON, 0x3B),
    DEFINE_KEY(APOSTROPHE, 0xDE),
    DEFINE_KEY(QUOTE, 0xDE),
    DEFINE_KEY(EQUAL, 0xBB),
    DEFINE_KEY(COMMA, 0xBC),
    DEFINE_KEY(MINUS, 0xBD),
    DEFINE_KEY(PERIOD, 0xBE),
    DEFINE_KEY(SLASH, 0xBF),
    DEFINE_KEY(GRAVE, 0xC0),

    DEFINE_KEY(LBRACKET, 0xDB),
    DEFINE_KEY(PIPE, 0xDC),
    DEFINE_KEY(BACKSLASH, 0xDC),
    DEFINE_KEY(RBRACKET, 0xDD),

    KEYS_MAX_KEYS = 0xFF
} E_KEYS;

/**
 * @brief Initializes the input system. Call twice; once to obtain memory requirement (passing
 * state = 0), then a second time passing allocated memory to state.
 * 
 * @param memory_requirement The required size of the state memory.
 * @param state Either 0 or the allocated block of state memory.
 * @param config Ignored.
 * @returns True on success; otherwise false.
 */
b8 input_system_init(u64* memory_requirement, void* state, void* config);
void input_system_shutdown(void* state);

/**
 * @brief Begins a frame, before the game's update: fires key repeats that are due, or plays the
 * next tick of a replay (which also sets the frame's delta time to the recorded one).
 */
YAPI void input_frame_begin(struct FRAME_DATA* p_frame_data);
/** @brief Ends a frame, and with it a tick: runs hold bindings, then current input becomes previous. */
YAPI void input_update(const struct FRAME_DATA* p_frame_data);

/**
 * @brief One independent set of input: held keys, mouse, touches, XR, keymaps, tick. The engine
 * has one, fed by the devices, and one for each window besides the main one (platform_window_input_get). Make more for input that comes from elsewhere: players on a
 * server, simulations run in parallel, tests.
 *
 * Every input_* function works on the calling thread's current state, so code that reads input
 * needs no change. Input goes in through input_process_*. States other than the engine's own
 * don't send events, and windows' send EVENT_CODE_WINDOW_INPUT; for the others use the functions below or keymaps to read them.
 */
typedef struct INPUT_STATE INPUT_STATE;

YAPI INPUT_STATE* input_state_create(void);
/** @brief Does nothing for the engine's own state and those of windows. Another thread must not have it current. */
YAPI void input_state_destroy(INPUT_STATE* state);
/**
 * @brief Makes a state current on this thread. 0 is the engine's own, which is also the default;
 * the engine goes back to it at the start of each frame. One state must not be used by two
 * threads at once.
 */
YAPI void input_state_set_current(INPUT_STATE* state);
YAPI INPUT_STATE* input_state_get_current(void);

//START For the platform layer: input of windows other than the main one
/** @brief The engine's own state. */
INPUT_STATE* input_state_engine_get(void);
/** @brief Updated together with the engine's own. Without focus until input_process_focus_gained. */
INPUT_STATE* input_state_window_create(PLATFORM_WINDOW window);
/** @brief Freed at the next input_frame_begin, so it may be in use now. 0 is allowed. */
void input_state_window_close(INPUT_STATE* state);
/** @brief The window of the current state, also if it has closed. PLATFORM_WINDOW_NONE for the main one and other states. */
YAPI PLATFORM_WINDOW input_state_window_get(void);
//END For the platform layer

/** @brief Counts input_update calls. Set it to line up with another machine's ticks. */
YAPI u64 input_tick_get(void);
YAPI void input_tick_set(u64 tick);

/**
 * @brief True when input needs the next frame to run even though nothing new arrived: an XR
 * session is running, a held key is due to repeat, a held key has a hold binding, an action is
 * held, a gamepad is in use, the locked mouse moved, or a finger is on the screen. Idle
 * rendering checks this before it skips a frame.
 */
YAPI b8 input_needs_frame(void);
/** @brief For input_action_map_update: an action is held, so the next frame is needed. */
void input_actions_held_set(void);
/**
 * @brief Releases every held key and mouse button, with their events and release bindings.
 * Sends EVENT_CODE_INPUT_CANCELLED first, so listeners can tell these from real releases.
 * Platforms call this when the window loses keyboard focus, because the real releases then go
 * to another window. Touches are left alone: platforms cancel those themselves. Gamepads read as
 * at rest until input_process_focus_gained, since their input doesn't depend on the window.
 */
YAPI void input_process_focus_lost(void);
YAPI void input_process_focus_gained(void);
/** @brief The window has keyboard focus. */
YAPI b8 input_has_focus(void);
/** @brief Sends EVENT_CODE_INPUT_CANCELLED: the releases that follow aren't clicks. */
YAPI void input_process_cancelled(void);

// ---- Keyboard ----

/**
 * @brief True if the key went down (or up) since the previous frame. Also true for a tap that
 * was pressed and released within one frame, where input_is_key_pressed never becomes true.
 */
YAPI b8 input_is_key_just_pressed(E_KEYS key);
YAPI b8 input_is_key_just_released(E_KEYS key);
YAPI b8 input_is_key_pressed(E_KEYS key);
YAPI b8 input_is_key_released(E_KEYS key);
YAPI b8 input_was_key_released(E_KEYS key);
YAPI b8 input_was_key_pressed(E_KEYS key);

/** @brief Keys the engine has no code for (KEYS_MAX_KEYS) are treated as key 0, "unknown". */
YAPI void input_process_key(E_KEYS key, b8 pressed);
/**
 * @brief Text the platform typed (EVENT_CODE_KEY_CHAR). Call right after input_process_key for
 * the key that produced it, so the character repeats with that key. Platforms pass only the
 * first press: the engine times repeats itself, the same on every platform.
 */
YAPI void input_process_char(u32 codepoint);

/** @brief Typed UTF-8 text without keys of its own: a character each, and a press of Enter for a line break. */
YAPI void input_process_text(const char* text, u32 length);

/** @brief Longer compositions are cut off. In bytes. */
#define INPUT_MAX_COMPOSITION 512
/**
 * @brief The text being composed, by an input method or an on-screen keyboard: shown at the caret,
 * but not typed yet (EVENT_CODE_TEXT_COMPOSITION).
 *
 * @param out_text UTF-8, valid until it changes. Also ends with a 0.
 * @param out_length In bytes.
 * @param out_cursor_start The cursor or selection inside the text, in bytes.
 * @param out_cursor_end Equal to the start when nothing is selected.
 * @return Whether anything is being composed.
 */
YAPI b8 input_get_composition(const char** out_text, u32* out_length, u32* out_cursor_start, u32* out_cursor_end);
/** @brief Replaces the text being composed; a length of 0 ends it. Cheap when nothing changed. */
YAPI void input_process_composition(const char* text, u32 length, u32 cursor_start, u32 cursor_end);

/**
 * @brief Key repeat timing, for EVENT_CODE_KEY_REPEATED and repeated characters. Platforms that
 * know the user's setting (Wayland's repeat_info) set it; the default is 0.5 s, 30 per second.
 * A rate of 0 turns repeat off.
 */
YAPI void input_key_repeat_set(f32 delay_seconds, f32 rate_per_second);
/** @brief When enabled, repeats also trigger keymap press bindings. Off by default. */
YAPI void input_key_repeats_enable(b8 enabled);
/**
 * @brief While suspended, keymaps (press, release and hold bindings) don't run; key state and
 * events still update. The UI suspends them while a text box has keyboard focus.
 */
YAPI void input_keymaps_suspend(b8 suspended);
YAPI b8 input_keymaps_suspended(void);
/**
 * @brief The same for the pointer: while suspended, mouse buttons and the wheel don't trigger
 * actions (see input_action.h). Mouse state and events still update. For the UI, while the
 * pointer is over it.
 */
YAPI void input_pointer_suspend(b8 suspended);
YAPI b8 input_pointer_suspended(void);
/**
 * @brief The same for gamepads: while suspended, they don't trigger actions. A button still held afterwards only
 * counts once it is pressed again. Gamepad state and events still update. For the UI, while a gamepad moves its focus.
 */
YAPI void input_gamepads_suspend(b8 suspended);
YAPI b8 input_gamepads_suspended(void);

// ---- Mouse ----

/** @brief Like the key versions, these also catch a click that starts and ends within one frame. */
YAPI b8 input_is_button_just_pressed(E_BUTTONS button);
YAPI b8 input_is_button_just_released(E_BUTTONS button);
YAPI b8 input_is_button_pressed(E_BUTTONS button);
YAPI b8 input_is_button_released(E_BUTTONS button);
YAPI b8 input_was_button_pressed(E_BUTTONS button);
YAPI b8 input_was_button_released(E_BUTTONS button);
YAPI void input_get_mouse_position(i32* x, i32* y);
YAPI void input_get_previous_mouse_position(i32* x, i32* y);
/**
 * @brief How far the mouse moved this frame, in pixels, right and down positive. While the mouse
 * is locked this keeps going, where the position stays the same.
 */
YAPI void input_get_mouse_motion(f32* x, f32* y);
/**
 * @brief Hides the cursor and keeps it in place, for looking around or for dragging without an
 * edge. Read the movement with input_get_mouse_motion. Cheap to call every frame.
 *
 * Losing focus frees the mouse, and focus or a click on the page locks it again, until this is
 * called with false. Only for the engine's own input state. Does nothing on Android.
 */
YAPI void input_mouse_lock(b8 lock);
/**
 * @brief Whether the mouse is locked now. It can take a moment, and may not happen at all:
 * browsers allow it only after a click, and end it when the user presses Escape.
 */
YAPI b8 input_mouse_locked(void);
/** @brief The engine calls this every frame, after the platform's messages. */
void input_mouse_lock_update(void);
/** @brief What a touchpad scrolls in pixels to count as one wheel step. */
#define INPUT_WHEEL_STEP_PIXELS 48.0f
/**
 * @brief Scrolling since the previous frame, right and up positive. 1 is one step of a normal
 * wheel; touchpads and finer wheels give fractions.
 */
YAPI void input_get_mouse_wheel(f32* x, f32* y);
/** @brief The same in whole steps, for what can only go one by one, such as switching weapons. Fractions add up to steps. */
YAPI void input_get_mouse_wheel_steps(i32* x, i32* y);

YAPI void input_process_button(E_BUTTONS button, b8 pressed);
YAPI void input_process_mouse_move(i16 x, i16 y);
/** @brief Movement that leaves the position alone, while the mouse is locked. */
YAPI void input_process_mouse_motion(f32 x, f32 y);
/** @brief Whether the mouse is locked now. */
YAPI void input_process_mouse_locked(b8 locked);
/** @brief Scrolling in steps, right and up positive. */
YAPI void input_process_mouse_wheel(f32 x, f32 y);

// ---- Touch ----

#define INPUT_MAX_TOUCHES 10

typedef struct INPUT_TOUCH {
    /** @brief Identifies the finger, stays the same while it is on the screen. */
    u32 id;
    i16 x;
    i16 y;
} INPUT_TOUCH;

/** @brief The number of fingers currently on the screen. */
YAPI u32 input_get_touch_count(void);
/**
 * @brief Obtains a finger currently on the screen, in the order they were pressed.
 *
 * @param index The touch index, less than input_get_touch_count().
 * @param out_touch A pointer to hold the touch.
 * @return True if the index is valid; otherwise false.
 */
YAPI b8 input_get_touch(u32 index, INPUT_TOUCH* out_touch);
/**
 * @brief Obtains where the given finger was on the previous frame.
 *
 * @param id The touch id.
 * @param out_touch A pointer to hold the touch.
 * @return True if the finger was on the screen in the previous frame; otherwise false (it was just pressed).
 */
YAPI b8 input_get_previous_touch(u32 id, INPUT_TOUCH* out_touch);

/** @brief Past this many in one frame, fingers landing and lifting are left out of input_get_touch_change. */
#define INPUT_MAX_TOUCH_CHANGES 64

/** @brief A finger that landed or lifted. */
typedef struct INPUT_TOUCH_CHANGE {
    u32 id;
    i16 x;
    i16 y;
    /** @brief It landed; otherwise it lifted. */
    b8 pressed;
    /** @brief It lifted because the system took it over, so it isn't a tap. */
    b8 cancelled;
} INPUT_TOUCH_CHANGE;

/**
 * @brief The fingers that landed and lifted this frame, in order. Also has taps that start and end
 * within the frame. For whole gestures, see input_gesture.h.
 * @return False once index is past the last.
 */
YAPI b8 input_get_touch_change(u32 index, INPUT_TOUCH_CHANGE* out_change);

/** @brief Two fingers on a touchpad spreading, closing or turning, at the mouse pointer. */
typedef struct INPUT_TOUCHPAD_PINCH {
    /** @brief The fingers are on the touchpad now. */
    b8 active;
    /** @brief It started or ended this frame; both for one that is shorter than a frame. */
    b8 began;
    b8 ended;
    /** @brief With ended: the system took it over. Undo it, if you can. */
    b8 cancelled;
    /** @brief This frame's movement, in pixels. */
    Vector2 pan;
    /** @brief This frame's zoom: 1 for none, above 1 when the fingers spread. */
    f32 scale;
    /** @brief This frame's turn in radians, clockwise. */
    f32 rotation;
} INPUT_TOUCHPAD_PINCH;

/**
 * @brief The touchpad pinch of this frame. INPUT_GESTURES takes it too, so views that use that
 * don't need this.
 * @return False when there is none.
 */
YAPI b8 input_get_touchpad_pinch(INPUT_TOUCHPAD_PINCH* out_pinch);

YAPI void input_process_touchpad_pinch_began(void);
/**
 * @brief What changed since the last call. Ignored unless a pinch began.
 * @param pan_x In pixels, like pan_y.
 * @param scale 1 for none, above 1 when the fingers spread.
 * @param rotation In radians, clockwise.
 */
YAPI void input_process_touchpad_pinch_moved(f32 pan_x, f32 pan_y, f32 scale, f32 rotation);
YAPI void input_process_touchpad_pinch_ended(b8 cancelled);

// ---- Gamepads ----

#define INPUT_MAX_GAMEPADS 4

#define INPUT_VENDOR_MICROSOFT 0x045E
#define INPUT_VENDOR_SONY 0x054C
#define INPUT_VENDOR_NINTENDO 0x057E
#define INPUT_VENDOR_VALVE 0x28DE

/** @brief Buttons by position, since what is printed on them differs: SOUTH is A on Xbox, Cross on PlayStation and B on Nintendo. */
typedef enum E_GAMEPAD_BUTTONS {
    GAMEPAD_BUTTON_SOUTH,
    GAMEPAD_BUTTON_EAST,
    GAMEPAD_BUTTON_WEST,
    GAMEPAD_BUTTON_NORTH,
    GAMEPAD_BUTTON_LEFT_SHOULDER,
    GAMEPAD_BUTTON_RIGHT_SHOULDER,
    /** @brief View, Share, Create or Minus. */
    GAMEPAD_BUTTON_BACK,
    /** @brief Menu, Options or Plus. */
    GAMEPAD_BUTTON_START,
    /** @brief The logo button. The system often keeps it for itself. */
    GAMEPAD_BUTTON_GUIDE,
    GAMEPAD_BUTTON_LEFT_STICK,
    GAMEPAD_BUTTON_RIGHT_STICK,
    GAMEPAD_BUTTON_DPAD_UP,
    GAMEPAD_BUTTON_DPAD_DOWN,
    GAMEPAD_BUTTON_DPAD_LEFT,
    GAMEPAD_BUTTON_DPAD_RIGHT,
    GAMEPAD_BUTTON_COUNT
} E_GAMEPAD_BUTTONS;

/** @brief Sticks are -1..1, with right and up positive. Triggers are 0..1. No dead zone is applied. */
typedef enum E_GAMEPAD_AXES {
    GAMEPAD_AXIS_LEFT_X,
    GAMEPAD_AXIS_LEFT_Y,
    GAMEPAD_AXIS_RIGHT_X,
    GAMEPAD_AXIS_RIGHT_Y,
    GAMEPAD_AXIS_LEFT_TRIGGER,
    GAMEPAD_AXIS_RIGHT_TRIGGER,
    GAMEPAD_AXIS_COUNT
} E_GAMEPAD_AXES;

typedef struct INPUT_GAMEPAD_INFO {
    char name[64];
    /** @brief USB ids, 0 if unknown. The vendor tells which button names to show. */
    u16 vendor;
    u16 product;
} INPUT_GAMEPAD_INFO;

/**
 * @brief Whether a gamepad is connected. Indices are 0 to INPUT_MAX_GAMEPADS - 1, and stay the
 * same while it is connected.
 */
YAPI b8 input_gamepad_connected(u32 index);
/** @brief False if it isn't connected. During a replay the name is not known. */
YAPI b8 input_gamepad_info(u32 index, INPUT_GAMEPAD_INFO* out_info);
YAPI b8 input_is_gamepad_button_pressed(u32 index, E_GAMEPAD_BUTTONS button);
/** @brief Like the key versions, these also catch a tap within one frame. */
YAPI b8 input_is_gamepad_button_just_pressed(u32 index, E_GAMEPAD_BUTTONS button);
YAPI b8 input_is_gamepad_button_just_released(u32 index, E_GAMEPAD_BUTTONS button);
YAPI f32 input_get_gamepad_axis(u32 index, E_GAMEPAD_AXES axis);
YAPI f32 input_get_previous_gamepad_axis(u32 index, E_GAMEPAD_AXES axis);
/**
 * @brief Makes a gamepad vibrate, replacing any vibration still going on.
 * @param low The strength of the heavy motor, 0..1.
 * @param high The strength of the light motor, 0..1.
 * @param seconds At most 5. Zero stops it.
 * @return False if the gamepad can't, or if the current input state isn't the engine's own.
 */
YAPI b8 input_gamepad_rumble(u32 index, f32 low, f32 high, f32 seconds);

/** @brief Does nothing if it is connected already with the same ids. */
YAPI void input_process_gamepad_connected(u32 index, const INPUT_GAMEPAD_INFO* info);
YAPI void input_process_gamepad_disconnected(u32 index);
/**
 * @brief A connected gamepad's whole state. Cheap when nothing changed.
 * @param buttons One bit per E_GAMEPAD_BUTTONS.
 * @param axes GAMEPAD_AXIS_COUNT values.
 */
YAPI void input_process_gamepad(u32 index, u32 buttons, const f32* axes);

// ---- Vibration of the device itself, such as a phone ----

/** @brief Short vibrations that answer a touch. */
typedef enum E_INPUT_HAPTIC {
    /** @brief The lightest: a value passes a step, such as a slider or a wheel of numbers. */
    INPUT_HAPTIC_TICK,
    /** @brief A button or key was pressed. */
    INPUT_HAPTIC_PRESS,
    /** @brief The strongest: a long press was recognized, or something was picked up. */
    INPUT_HAPTIC_LONG_PRESS,
    INPUT_HAPTIC_COUNT
} E_INPUT_HAPTIC;

/**
 * @brief Answers a touch with a short vibration. Android only does it if the user has touch
 * vibration turned on.
 * @return False if the device can't, or if the current input state isn't the engine's own.
 */
YAPI b8 input_haptic(E_INPUT_HAPTIC haptic);
/**
 * @brief Makes the device vibrate, for games. Replaces any vibration still going on. For gamepads,
 * see input_gamepad_rumble.
 * @param strength 0..1. Browsers and some phones have only one strength.
 * @param seconds At most 5. Zero stops it.
 * @return Like input_haptic.
 */
YAPI b8 input_vibrate(f32 strength, f32 seconds);

// ---- Headsets (XR) ----

typedef enum E_XR_HAND {
    XR_HAND_LEFT = 0,
    XR_HAND_RIGHT = 1,
    XR_HAND_COUNT = 2
} E_XR_HAND;

typedef struct INPUT_XR_CONTROLLER {
    /** @brief True while the controller's pose is being tracked. */
    b8 active;
    /** @brief Grip pose in the XR tracking space (meters), same space as the head pose. */
    Vector3 position;
    Quaternion orientation;
    /** @brief Where the controller points: along -Z of this pose. Same space; aim_active while it is tracked. */
    b8 aim_active;
    Vector3 aim_position;
    Quaternion aim_orientation;
    /** @brief Thumbstick (or trackpad), -1..1 with +y forward/up. */
    Vector2 thumbstick;
    /** @brief Analog trigger and grip, 0..1. */
    f32 trigger;
    f32 grip;
    /** @brief A/X button. */
    b8 primary_button;
    /** @brief B/Y button. */
    b8 secondary_button;
    b8 thumbstick_click;
    b8 menu_button;
} INPUT_XR_CONTROLLER;

/** @brief The joints of a tracked hand, in OpenXR's order. PROXIMAL is the knuckle. */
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

/** @brief The fingers that can pinch: touch the thumb. */
typedef enum E_XR_FINGER {
    XR_FINGER_INDEX = 0,
    XR_FINGER_MIDDLE,
    XR_FINGER_RING,
    XR_FINGER_LITTLE,
    XR_FINGER_COUNT
} E_XR_FINGER;

typedef struct INPUT_XR_JOINT {
    /** @brief In the XR tracking space (meters), same space as the head pose. */
    Vector3 position;
    /** @brief -Z goes on towards the fingertip, +Y out of the back of the hand. */
    Quaternion orientation;
    /** @brief From the joint to the skin, in meters. */
    f32 radius;
} INPUT_XR_JOINT;

/** @brief A hand that the headset sees, without a controller. */
typedef struct INPUT_XR_HAND {
    /** @brief True while the hand is tracked. Otherwise everything else is 0. */
    b8 active;
    /** @brief Where the hand points: along -Z of this pose. Not aim_active while the hand makes the headset's own gesture. */
    b8 aim_active;
    Vector3 aim_position;
    Quaternion aim_orientation;
    /** @brief How close each finger is to the thumb, 0..1, by E_XR_FINGER. */
    f32 pinch[XR_FINGER_COUNT];
    /** @brief Whether it touches the thumb. */
    b8 pinching[XR_FINGER_COUNT];
    /** @brief By E_XR_JOINT. */
    INPUT_XR_JOINT joints[XR_JOINT_COUNT];
} INPUT_XR_HAND;

/** @brief True while an XR session is running and feeding head, controller and hand input. */
YAPI b8 input_xr_active(void);
/**
 * @brief Obtains the headset pose in the XR tracking space (meters).
 * @return True if the head is tracked; otherwise false.
 */
YAPI b8 input_get_xr_head(Vector3* out_position, Quaternion* out_orientation);
YAPI void input_get_xr_controller(E_XR_HAND hand, INPUT_XR_CONTROLLER* out_controller);
YAPI void input_get_previous_xr_controller(E_XR_HAND hand, INPUT_XR_CONTROLLER* out_controller);
/**
 * @brief Obtains a tracked hand. The player uses either a controller or the bare hand on each side: while one is active,
 * the other isn't. Hands need a headset and runtime with hand tracking.
 * @return True if the hand is tracked; otherwise false, and out_hand is all 0.
 */
YAPI b8 input_get_xr_hand(E_XR_HAND hand, INPUT_XR_HAND* out_hand);
YAPI b8 input_get_previous_xr_hand(E_XR_HAND hand, INPUT_XR_HAND* out_hand);

YAPI void input_process_xr_active(b8 active);
YAPI void input_process_xr_head(b8 tracked, Vector3 position, Quaternion orientation);
YAPI void input_process_xr_controller(E_XR_HAND hand, const INPUT_XR_CONTROLLER* controller);
YAPI void input_process_xr_hand(E_XR_HAND hand, const INPUT_XR_HAND* tracked);

YAPI void input_process_touch_pressed(u32 id, i16 x, i16 y);
YAPI void input_process_touch_moved(u32 id, i16 x, i16 y);
YAPI void input_process_touch_released(u32 id, i16 x, i16 y);

// ---- Pens: pressure, tilt and the eraser ----

#define INPUT_MAX_PEN_SAMPLES 256

typedef struct INPUT_PEN_SAMPLE {
    Vector2 position;
    f32 pressure;    // 0..1; 1 when the device has no pressure sensor
    Vector2 tilt;    // degrees the pen leans to the right and towards the user
    f64 timestamp;   // seconds
    b8 is_down;      // false: it lifted, or a pen is above the screen, where not all platforms send samples
    b8 is_pen;       // otherwise made from the mouse
    b8 is_eraser;    // the pen's other end
} INPUT_PEN_SAMPLE;

YAPI void input_process_pen_sample(const INPUT_PEN_SAMPLE* sample);
/** @brief Drains queued pen samples recorded since the previous call, the newest INPUT_MAX_PEN_SAMPLES of them. */
YAPI u32 input_pen_samples_get(INPUT_PEN_SAMPLE* out_samples, u32 max_count);

/**
 * @brief Returns a string representation of the provided key. Ex. "tab" for the tab key.
 *
 * @param key
 * @return const char*
 */
YAPI const char* input_keycode_str(E_KEYS key);

YAPI void input_keymap_push(const struct KEYMAP* map);

YAPI b8 input_keymap_pop(void);
