# Input

Keyboard, text, mouse, touch, pen, gamepads and XR controllers. The code is in [engine/src/input](../engine/src/input).

| Header | What it has |
|---|---|
| [input.h](../engine/src/input/input.h) | Reading input, feeding it from code, separate input states |
| [keymap.h](../engine/src/input/keymap.h) | Keys bound to callbacks, in a stack |
| [input_action.h](../engine/src/input/input_action.h) | Named actions with bindings that can be saved and changed |
| [input_gesture.h](../engine/src/input/input_gesture.h) | Taps, drags and pinches, for one view |
| [input_record.h](../engine/src/input/input_record.h) | Recording and replay |

## Reading input

```c
if (input_is_key_pressed(KEY_W)) { /* held */ }
if (input_is_key_just_pressed(KEY_SPACE)) { /* went down since the last frame */ }

i32 x, y;
input_get_mouse_position(&x, &y);
```

- `just_pressed` and `just_released` also catch a tap that starts and ends within one frame. `input_is_key_pressed` never becomes true for such a tap.
- `input_was_*` gives the previous frame's state.
- Every change also sends an event, such as `EVENT_CODE_KEY_PRESSED` or `EVENT_CODE_KEY_CHAR` (typed text). See [event.h](../engine/src/core/event.h).
- When the window loses focus, held keys and mouse buttons are released, and gamepads read as untouched until it has focus again. `EVENT_CODE_INPUT_CANCELLED` comes first, so a press in progress can be dropped instead of counting as a click.

## Actions

Game code should read actions such as "jump", not keys. Then keys can be rebound, and the same code also works with input from a network, a replay or an AI. Reading keys directly suits tools and the editor.

```c
enum { SET_GAME, SET_MENU };

INPUT_ACTION_MAP map;                // what triggers each action
INPUT_ACTION_SNAPSHOT actions = {0}; // one player's actions this tick

input_action_map_init(&map);
INPUT_ACTION jump = input_action_add(&map, "jump", INPUT_ACTION_BUTTON, SET_GAME);
INPUT_ACTION move = input_action_add(&map, "move", INPUT_ACTION_VECTOR2, SET_GAME);

input_action_bind(&map, jump, input_binding_key(KEY_SPACE, KEYMAP_MODIFIER_NONE_BIT, 1, 0));
input_action_bind(&map, jump, input_binding_gamepad(GAMEPAD_BUTTON_SOUTH, 1, 0));
input_action_bind(&map, jump, input_binding_xr(XR_HAND_RIGHT, INPUT_XR_PRIMARY, 1, 0));
input_action_bind(&map, move, input_binding_key(KEY_W, KEYMAP_MODIFIER_NONE_BIT, 0, 1));
input_action_bind(&map, move, input_binding_key(KEY_A, KEYMAP_MODIFIER_NONE_BIT, -1, 0));
input_action_bind(&map, move, input_binding_gamepad(INPUT_GAMEPAD_LEFT_STICK, 1, 1));
input_action_bind(&map, move, input_binding_xr(XR_HAND_LEFT, INPUT_XR_THUMBSTICK, 1, 1));

input_action_map_load(&map, "bindings.txt");  // the player's changes, if any

// Every frame, in the game's update:
input_action_map_update(&map, &actions);
if (input_action_just_pressed(&actions, jump)) { /* ... */ }
Vector2 direction = input_action_vector2(&actions, move);
```

- **Types:** a button is down or up, an axis is one value from -1 to 1, and a vector2 is a direction no longer than 1. Mouse movement and wheel steps are distances, so they can be larger; give them actions of their own.
- **Sets:** `input_action_set_push(&map, SET_MENU, true)` turns the game's actions off while a menu is open. With `false`, the menu takes only the keys it uses. The key that closes a menu doesn't also trigger the game.
- **Rebinding:** `input_binding_capture` waits for the next press and `input_action_rebind` applies it. `input_binding_to_text` names a binding for a settings screen.
- **Several players:** give each their own map and snapshot. `map.gamepads` picks which gamepads a map listens to, one bit each; all by default.
- **Without a map:** a server or an AI fills a snapshot with `input_action_snapshot_begin` and `input_action_set`.
- **UI:** keys don't trigger actions while `input_keymaps_suspend` is on. Mouse buttons and the wheel don't while `input_pointer_suspend` is.

## Scrolling

```c
f32 x, y;
input_get_mouse_wheel(&x, &y);        // this frame, right and up positive
i32 steps_x, steps_y;
input_get_mouse_wheel_steps(&steps_x, &steps_y);  // whole steps only
```

- 1 is one step of a normal wheel. Touchpads and finer wheels give fractions, so views scroll smoothly.
- Use whole steps for what goes one by one, such as switching weapons. The `mouse:wheel` binding does this by itself on button actions; `mouse:wheel_horizontal` is the other direction.
- X11 gives fractions through XInput 2. Without libXi it gives whole steps only.

## Touch

```c
INPUT_TOUCH touch;
for (u32 i = 0; input_get_touch(i, &touch); ++i) { /* touch.id, touch.x, touch.y */ }
```

- Up to ten fingers on Android, the web, Windows, Wayland and X11. A finger keeps its id until it lifts.
- `EVENT_CODE_TOUCH_PRESSED`, `_MOVED` and `_RELEASED` also catch taps shorter than a frame.
- The first finger also acts as the left mouse button, so what is made for a mouse works by touch.
- When the system takes a touch over for a gesture of its own, `EVENT_CODE_INPUT_CANCELLED` comes before the release.
- On X11 this needs libXi and a server with XInput 2.2 (2012). Without them, the server turns the first finger into mouse input itself, and there are no touches or pens.
- A pen on Android, Wayland, X11 and Windows is not a touch, but the mouse: it hovers, touching the screen is the left button, and its side buttons are the right and middle ones (Windows knows only the first). Until it lifts, fingers and the palm press nothing.

## Gestures

```c
INPUT_GESTURES gestures;  // one for each view that is touched
input_gestures_init(&gestures, platform_display_scale_get());

// Every tick. finger_accept says whether a finger that lands belongs to this view.
input_gestures_update(&gestures, delta_time, finger_accept, view);
input_gestures_apply(&gestures, &position, &scale, &rotation);  // keeps it under the fingers
if (gestures.tap_count == 2) { /* double tap at gestures.position */ }
```

- `tap_count` is 1 for a tap and 2 for a double tap, `most_fingers` with how many fingers. The first tap is reported right away, so a double tap comes after a tap.
- `long_pressed` is true for one tick, `held` until the finger lifts.
- `pan`, `scale` and `rotation` are this tick's change, for one finger or many. `velocity` when it `ended` is the speed to glide on with.
- `cancelled` means the system took the fingers over: undo the gesture if you can.
- Leave out fingers on the UI: return false from `finger_accept` when `ui_host_contains_point` is true.
- It is plain data and reads the current input state, so replays give the same gestures.
- **Touchpad pinches** arrive as gestures too, at the mouse pointer: `touchpad` is true, and `finger_accept` is asked with where the mouse is. Two-finger scrolling stays the mouse wheel. `input_get_touchpad_pinch` has just the pinch.
  - Wayland and X11 (from XInput 2.4 on) give zoom, turn and movement; macOS and Safari zoom and turn. Windows and the other browsers give only zoom, and their pinch ends a quarter second after the last movement.
  - In HTML panels only widgets with `UI_BOX_FLAG_ZOOM` pass pinches on: the node graph, viewports, and canvases that set it. Over other panels nothing happens, and the page never zooms.
  - Two fingers on a screen do the same there, but over other panels they zoom the page.
  - The UI gets pinches as well, for its own widgets: see "Zooming" in [UISystem.md](UISystem.md).
- `input_get_touch_change` has just the fingers that landed and lifted this frame.

The Settings window's "Gestures" button opens a window to try them in, and vibration.

## XR controllers

`input_get_xr_controller(hand, &controller)` gives a hand's grip pose, buttons, trigger, grip and thumbstick. `aim_position` and `aim_orientation` say where the hand points (along -Z), and are valid while `aim_active`. A hand that points at a UI panel in the world belongs to the panel: check `ui_host_xr_hand_on_panel(hand)` before using its trigger or thumbstick.

## XR hands

```c
INPUT_XR_HAND hand;
if (input_get_xr_hand(XR_HAND_RIGHT, &hand)) {
    Vector3 tip = hand.joints[XR_JOINT_INDEX_TIP].position;  // also orientation and radius
    if (hand.pinching[XR_FINGER_INDEX]) { /* it touches the thumb; pinch[] is how close, 0..1 */ }
}
```

- For headsets with hand tracking, such as the Quest, when the player puts a controller down. One hand and one controller work at the same time where the runtime has `XR_META_simultaneous_hands_and_controllers`, as on the Quest 2 and later; elsewhere, both sides change together.
- Each side is either a controller or a hand. While a hand is tracked, `input_get_xr_controller` gives an inactive controller with nothing pressed, so a game that wants to work with both asks for both. Actions bound to XR controls don't get pinches.
- All positions are in the tracking space, in meters, as for the head and the controllers.
- `aim_position` and `aim_orientation` say where the hand points, while `aim_active`. It isn't while the palm faces the player on the Quest: a pinch then opens the headset's menu.
- At UI panels a hand points, and pinches like a controller with its trigger. In the engine's own UI, pinching and moving scrolls, and holding still is a long press, as with a finger. `ui_host_xr_hand_on_panel` is true then, too.
- A hand, or only its aim, that is missing for less than a quarter of a second stays as it was, with its pinches, as headsets lose hands for a few frames all the time. After that, a hand that is no longer seen lets go of everything. `input_get_previous_xr_hand` has the last tick, to notice when a pinch begins.
- A recording grows by about 0.9 KB per hand and tick.

## Vibration

```c
input_haptic(INPUT_HAPTIC_LONG_PRESS);  // answers a touch; also _TICK and _PRESS
input_vibrate(0.8f, 0.3f);              // for games: strength, seconds
```

- On Android, and in Android's browsers except Firefox. Elsewhere both return false and do nothing.
- Android's settings decide what the user feels: touch vibration for `input_haptic`, media vibration for `input_vibrate`. Both still return true when that is off.
- Browsers and some phones have only one strength, and browsers allow it only after the first touch on the page. With the phone in silent mode, Chromium browsers leave out `navigator.vibrate`, and so both functions, but still return true; Android apps vibrate as before.
- The UI does it by itself for long presses, picking up, dropping, and the steps of sliders and numbers: see "Vibration" in [UISystem.md](UISystem.md). Custom widgets call `ui_haptic`, which leaves out everything but fingers.
- Call them when something happens, not every frame. For gamepads, see `input_gamepad_rumble`.
- An Android app needs `android.permission.VIBRATE` in its manifest; the testbed has it.

## Dropped files

```c
// In a listener for EVENT_CODE_FILES_DROPPED, or any time later:
for (u32 i = 0; i < platform_dropped_file_count(); ++i) {
    const char* path = platform_dropped_file_get(i);  // UTF-8, valid until the next drop
}
```

- The event has the position and the number of files. Folders are paths too.
- `EVENT_CODE_FILES_DRAGGED` comes while files are over the window, and when they leave it. `platform_file_drag_get` says where they are, to highlight what would take them.
- On web, dropped files are copied into the page's own file system, and the next drop deletes them. Folders are left out there.
- Windows reports only the drop, not the dragging. Android has no file drops.
- Drops aren't part of recordings.

- With several windows, all of this is about the window whose input state is current: see [several windows](#several-windows).

The code is [platform_file_drop.h](../engine/src/platform/platform_file_drop.h).

## Text fields

The engine's UI does this for its own text inputs. A text field made another way calls this every frame while it has keyboard focus, and passes 0 when no field has it:

```c
PLATFORM_TEXT_INPUT request = {.caret_x = x, .caret_y = y, .caret_width = 1, .caret_height = line_height};
platform_text_input_set(&request);
```

- On Android it shows and hides the on-screen keyboard. `type` (number, password, email, URL) picks fitting keys. On Linux and Windows it turns the input method on and off. Elsewhere it does nothing yet.
- Typed text arrives as `EVENT_CODE_KEY_CHAR` on every platform.
- `input_get_composition` gives the text still being composed. Draw it at the caret, it isn't typed yet. `EVENT_CODE_TEXT_COMPOSITION` says when it changes.
- When a click moves the caret or the focus changes, insert the composition if it should stay, then call `platform_text_input_cancel`.
- **Input methods**, for Chinese, Japanese and others, work on Android, Linux and Windows. The desktop's input method shows its suggestions at the caret given to `platform_text_input_set`. On X11 they are found by the `XMODIFIERS` variable, such as `@im=fcitx`, password fields go without them, and dead keys and Compose work in text fields too. Password fields on Windows go without them, too. macOS doesn't have them yet: there, characters come from the keys only.
- To try one on Linux without installing it, run `nix-shell input_method.nix` and press Ctrl+Space in a text field: `nihao` and Space gives 你好.
- Android's keyboard corrects earlier words with presses of the arrow keys and Backspace, so the field must handle those.
- `platform_keyboard_inset_get` is how much of the window's bottom the keyboard covers, and `EVENT_CODE_KEYBOARD_INSET` says when it changes.

The Android side is [TextInput.java](../android/src/TextInput.java) and [platform_android_text.c](../engine/src/platform/android/platform_android_text.c).

## Mouse look

```c
input_mouse_lock(input_action_down(&actions, look));  // hides the cursor and keeps it in place
if (input_mouse_locked()) {
    f32 x, y;
    input_get_mouse_motion(&x, &y);  // pixels this frame, right and down positive
}
```

- The `mouse:move` binding reads the same movement, so looking around can be an action too.
- Losing focus frees the mouse; it locks again when the window has focus.
- The lock can come a moment later, so check `input_mouse_locked`. Browsers allow it only after a click and end it on Escape; the next click on the page locks it again.
- Movement follows the system's pointer speed, except on Windows, where it comes unchanged from the mouse.
- Locked movement sends no events; read it each frame.

## Gamepads

Up to four, on Linux, Windows, Android and the web. Actions are the easiest way to use them. To read one directly:

```c
if (input_is_gamepad_button_just_pressed(0, GAMEPAD_BUTTON_SOUTH)) { /* ... */ }
f32 x = input_get_gamepad_axis(0, GAMEPAD_AXIS_LEFT_X);
input_gamepad_rumble(0, 0.5f, 0.2f, 0.3f);  // heavy motor, light motor, seconds
```

- Buttons are named by position, because labels differ: south is A on Xbox, Cross on PlayStation and B on Nintendo. `input_gamepad_info` gives the vendor, to show the right label.
- Sticks go from -1 to 1 with up positive, triggers from 0 to 1. Direct reads have no dead zone; bindings do.
- `EVENT_CODE_GAMEPAD_CONNECTED` and `EVENT_CODE_GAMEPAD_DISCONNECTED` tell when one comes or goes. Unplugging releases its buttons.
- `input_gamepads_suspend(true)` keeps gamepad bindings from triggering actions. The UI host uses it while a player works a UI with the gamepad (see [UISystem.md](UISystem.md), section 7). Direct reads still work.
- **Linux:** read from `/dev/input`, so the user needs access to the device. Desktops normally grant it.
- **Windows:** Xbox gamepads and others that speak XInput; a new one is found within a second, rarely up to four, and all of them are named "XInput gamepad". DualShock 4, DualSense and others come through raw input, with their own names.
  - Rumble works with XInput and PlayStation gamepads. Over Bluetooth, the first rumble switches a PlayStation gamepad to longer reports until it is turned off, which some older programs don't understand.
  - Others are taken only if they look like a gamepad: two sticks, a directional pad and at least ten buttons. HID doesn't name the buttons, so on rare ones they may be swapped. Nintendo gamepads are ignored.
  - **Programs that translate**, such as DS4Windows or Steam, add a virtual Xbox gamepad. If the real one stays visible, one gamepad shows up as two, both with the same presses. Actions that listen to all gamepads count them once, but it takes two of the four places, and with `map.gamepads` it can look like two players. Hide the real one in that program (DS4Windows: HidHide), or don't use the program: the engine doesn't need it.
- **Android:** its directional pad and Back button don't also press keyboard keys. One it has no layout for can have X and Y swapped.
- **Web:** a gamepad shows up only after one of its buttons is pressed on the page. Ones the browser has no standard layout for are ignored.

## A frame

1. The platform feeds what the devices sent.
2. `input_frame_begin` fires key repeats, or plays the next tick of a replay.
3. The game updates and reads input.
4. `input_update` runs hold bindings and ends the tick.

The engine does this for its own input. With idle rendering, frames keep running while input needs them: a key that repeats or has a hold binding, a held action, fingers on the screen, a gamepad in use, locked mouse movement, an XR session or a replay.

## Input from code

The functions the platforms use are open to games and tests:

```c
input_process_key(KEY_W, true);
input_process_mouse_move(100, 200);
```

## Separate input states

The engine has one input state, fed by the devices. Create more for input that comes from elsewhere, such as players on a server, simulations or tests:

```c
INPUT_STATE* bot = input_state_create();

input_state_set_current(bot);        // for this thread
input_process_key(KEY_W, true);      // feed it
bot_player_update();                 // reads it with the usual input_* functions
input_update(0);                     // end its tick
input_state_set_current(0);          // back to the engine's

input_state_destroy(bot);
```

- Which state is current is kept per thread, so simulations can run in parallel. Don't use one state from two threads at once.
- Only the engine's own state and those of windows send events. For others, use the functions above or keymaps.
- `input_tick_get` counts `input_update` calls. `input_tick_set` lines it up with another machine.

## Several windows

Each window besides the main one has an input state of its own, so games and shortcuts made for the main window don't notice what happens in the others.

```c
// A listener for EVENT_CODE_WINDOW_INPUT. The window's state is current here.
const WINDOW_INPUT_EVENT* event = (const WINDOW_INPUT_EVENT*)context.data.u64[0];
if (event->code == EVENT_CODE_BUTTON_PRESSED && platform_window_equal(event->window, tool_window)) {
    i32 x, y;
    input_get_mouse_position(&x, &y);                         // in that window
}

// Anywhere else:
input_state_set_current(platform_window_input_get(tool_window));  // 0 once it has closed
b8 is_pressed = input_is_key_pressed(KEY_SPACE);              // typed into that window
platform_cursor_set(PLATFORM_CURSOR_HAND);                    // over that window
input_state_set_current(0);                                   // back to the main window
```

- **For the current window:** the cursor's shape, text fields, the answer to `platform_clipboard_request_text`, and dropped files.
- **Shortcuts for the whole program:** set `in_all_windows` on a keymap before pushing it for the main window. It then also works in the others, below the keymaps pushed there. While its callback runs, `input_*` functions are about the window where the key was pressed.
- **Only the main window** has gamepads, XR and mouse lock. While another window has the focus, `input_has_focus` is false for the main one, and gamepads read as at rest.
- **When the focus moves,** the old window gets `EVENT_CODE_INPUT_CANCELLED` and everything held there is released. A key that is still down doesn't count as pressed in the new window.
- **A drag** goes on past the window's edge, and ends in the window where it began.
- **The wheel** goes to the window under the pointer, also if another one has the focus.
- Positions are in each window's own framebuffer pixels, which differ with its display scale.
- A recording covers one window.

How to open windows is in [platform.h](../engine/src/platform/platform.h), under "Windows".

## Recording and replay

```c
input_record_start();
// ... play ...
INPUT_RECORDING recording;
input_record_stop(&recording);
input_recording_save(&recording, "session.yinput");

input_replay_start(&recording);      // keep the recording until it ends
```

- A replay repeats every tick's input exactly, and the frame's delta time. Devices are ignored until it ends.
- The game itself repeats only if it depends on nothing but input and delta time. Clocks, random seeds and loading times are not recorded.

## Not there yet

Gamepads on macOS, pens on macOS, and input methods on macOS. The plan is in [roadmap-input.md](roadmap-input.md).
