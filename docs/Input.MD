# Input

Keyboard, text, mouse, touch, pen and XR controllers. The code is in [engine/src/input](../engine/src/input).

| Header | What it has |
|---|---|
| [input.h](../engine/src/input/input.h) | Reading input, feeding it from code, separate input states |
| [keymap.h](../engine/src/input/keymap.h) | Keys bound to callbacks, in a stack |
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
- When the window loses focus, held keys and mouse buttons are released. `EVENT_CODE_INPUT_CANCELLED` comes first, so a press in progress can be dropped instead of counting as a click.

## A frame

1. The platform feeds what the devices sent.
2. `input_frame_begin` fires key repeats, or plays the next tick of a replay.
3. The game updates and reads input.
4. `input_update` runs hold bindings and ends the tick.

The engine does this for its own input. With idle rendering, frames keep running while a held key, an XR session or a replay needs them.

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
- Only the engine's own state sends events. For others, use the functions above or keymaps.
- `input_tick_get` counts `input_update` calls. `input_tick_set` lines it up with another machine.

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

Gamepads, mouse look (locked cursor), an action map with rebinding, smooth and horizontal scrolling, touch outside Android, typed text on Android, native pen tablets and IME.
