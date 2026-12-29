# Input Roadmap

Where the input system stands and what comes next. How to use it is in [Input.MD](Input.MD).

After each step: update this file and commit.

## Status

| | Linux Wayland | Linux X11 | Windows | macOS | Android | Web |
|---|---|---|---|---|---|---|
| Keyboard, mouse, wheel | yes | yes | yes | yes | yes | yes |
| Mouse lock | yes | yes | yes | yes | no | yes |
| Touch | yes | yes | yes | no | yes | yes |
| Touchpad pinch | yes | yes | zoom only | yes | no | yes |
| Gamepads | yes | yes | yes | **step 8** | yes | yes |
| Input methods | yes | yes | yes | **step 9** | yes | in HTML text fields |
| Pen pressure, tilt | yes | yes | yes | **step 10** | yes | yes |
| File drops | yes | yes | yes | yes | no | yes |
| Vibration | no | no | no | no | yes | on phones |

On X11, touch, pinch, pens and parts of a wheel step need libXi and XInput 2.2, pinch 2.4.

Actions, gestures, separate input states, recording and replay are the same code everywhere. XR controllers and tracked hands work through OpenXR.

## Key files

| Files | What they do |
|---|---|
| [engine/src/input](../engine/src/input) | The system itself; knows no platform |
| [platform_gamepad.h](../engine/src/platform/platform_gamepad.h) | What a gamepad backend implements. macOS has none yet and uses `platform_gamepad_none.c` |
| [gamepad_evdev.c](../engine/src/platform/linux/gamepad_evdev.c), [gamepad_android.c](../engine/src/platform/android/gamepad_android.c), [gamepad_xinput.c](../engine/src/platform/gamepad_xinput.c) | Device events to the engine's layout, apart from reading devices, so tests can run them |
| [platform_gamepad_win32.c](../engine/src/platform/platform_gamepad_win32.c), [win32_gamepad_raw.c](../engine/src/platform/win32_gamepad_raw.c), [gamepad_hid.c](../engine/src/platform/gamepad_hid.c) | Gamepads on Windows: XInput and who gets which place, the others through raw input, and their reports to the engine's layout, apart from Windows, so tests can run it |
| [Gamepads.java](../android/src/Gamepads.java) | Which gamepads Android has, and their rumble |
| [platform_text_input.h](../engine/src/platform/platform_text_input.h) | Text fields: caret position, on-screen keyboard, input methods |
| [x11_input_method.c](../engine/src/platform/linux/x11_input_method.c), [x11_preedit.c](../engine/src/platform/linux/x11_preedit.c) | Input methods and dead keys on X11, through XIM. The second is the text being composed, apart from Xlib, so tests can run it |
| [win32_input_method.c](../engine/src/platform/win32_input_method.c), [ime_composition.c](../engine/src/platform/ime_composition.c) | Input methods on Windows, through IMM (`WM_IME_*`). The second turns what is composed into the engine's form, apart from Windows, so tests can run it |
| [platform_touch.c](../engine/src/platform/platform_touch.c), [platform_pinch.c](../engine/src/platform/platform_pinch.c) | Shared by the platforms: finger ids and the first finger as mouse; Ctrl+wheel pinches |
| [platform_pen.c](../engine/src/platform/platform_pen.c) | Shared by the platforms: a pen's samples, and the pen as mouse. A new pen backend only calls these functions |
| [tablet_tool.c](../engine/src/platform/linux/tablet_tool.c), [tablet_protocol.h](../engine/src/platform/linux/wayland/tablet_protocol.h) | Pens on Wayland. The first makes samples from a pen's events, on X11 too, apart from both, so tests can run it |
| [x11_xinput.c](../engine/src/platform/linux/x11_xinput.c), [x11_pointers.c](../engine/src/platform/linux/x11_pointers.c) | Pens, fingers, pinches and scrolling on X11, through XInput 2. The second is the translation, apart from Xlib, so tests can run it; pens go on to `tablet_tool.c` |
| [pen_pointer.c](../engine/src/platform/pen_pointer.c) | Pens on Windows: samples from the pointer messages, apart from Windows, so tests can run it |
| [platform_xr.c](../engine/src/platform/xr/platform_xr.c), [xr_hands.c](../engine/src/platform/xr/xr_hands.c) | OpenXR: head, controllers and hands. The second decides between controller and hand, keeps a hand through short gaps, and finds pinches and the aim from joints, apart from OpenXR, so tests can run it |
| [ui_xr_ray.c](../engine/src/ui/ui_xr_ray.c) | When a controller's or hand's ray presses, and that a press doesn't go over from one to the other |
| [ui_pointers.c](../engine/src/ui/ui_pointers.c) | What UIs see of the mouse, a pen and fingers |
| `platform_linux.c`, `platform_win32.c`, `platform_macos.m`, `android/`, `web/` in [engine/src/platform](../engine/src/platform) | Event loops that call `input_process_*` |
| [test/src/input](../test/src/input), [test/src/platform](../test/src/platform) | Tests |

## Decisions

- **No SDL.** It is fine to learn from it, but the platform code is our own.
- **One state per thread, no globals for games.** Only the engine's own state sends events, rumbles and vibrates.
- **Devices are ignored during a replay.** Everything from devices goes through `input_process_*`, so it is recorded too.
- **One file per backend**, with a `_none.c` for the rest. `build.zig` finds new `.c` and `.m` files by itself; Java files must be listed there.
- **Wayland protocols are small headers written by hand**, bound at low versions.
- **Input is for input.** Netcode and other systems that use snapshots and ticks live elsewhere.

## Gotchas

- `E_INPUT_RECORD`: only add types at the end. Any other change to the stream needs a higher `INPUT_RECORDING_VERSION`.
- Wayland text input: enabling again isn't enough when the text field changes. Disable and commit, then enable and commit, or the unfinished word is copied into the next field.
- X11 events are read with Xlib, not xcb. `XOpenIM` and other XIM calls wait for their answer in Xlib's queue, and never return while xcb owns it.
- XIM: don't call `XSetICValues` while a word is composed. What the input method draws while the call waits, Xlib shows only with the next change, so the last letter is missing.
- XIM: Xlib has no timeout. If an input method hangs or dies in the middle of a call, the program waits with it. Dying between calls is fine.
- XIM: `XIMPreeditPosition` needs a font set. Input methods take the caret with `XIMPreeditNothing`, too.
- Fcitx 5 composes in its own window at the caret on X11. `UseOnTheSpot=True` in `fcitx5/conf/xim.conf` moves it into the text field. Programs find it by `XMODIFIERS=@im=fcitx`.
- Don't start two testbeds from one folder: the second overwrites `libtestbed_lib_loaded.so`, and the first one crashes.
- Windows and most browsers send a touchpad pinch as Ctrl+wheel, without an end. `platform_pinch_is_wheel` tells it from the real Ctrl key.
- Web: `web/ui_dom.js` sends pinches over a widget that zooms to the canvas as new events, so there is one way into the engine. Newer Safari versions may send a pinch as Ctrl+wheel, too; those are ignored while its own gesture goes on.
- Web: the engine doesn't get Ctrl while an HTML element has focus, so `platform_web.c` keeps track of the key itself. Otherwise Ctrl+wheel would count as a pinch and zoom almost three times per step.
- Headless Brave zooms the page by a touchpad pinch (`Input.synthesizePinchGesture` with `mouse`), seen in `visualViewport.scale`, but not by Ctrl+wheel. For that, check that the event was cancelled. For fingers, use `Input.dispatchTouchEvent`; the synthetic pinch does nothing there.
- `Input.dispatchTouchEvent`: `touchEnd` takes the fingers that lift, not those that stay. Without any, all lift.
- Web: an element that is removed keeps the events of the fingers on it, but they no longer reach its parents. Listen on what the finger landed on.
- Browsers on computers also offer `navigator.vibrate`, which does nothing there.
- Android calls Java through the helpers in `platform_android.h`. Input events arrive on their own thread and are copied to the game's.
- Android sends nothing for what a gamepad does while the app has no focus, so its state is forgotten then.
- An on-screen keyboard may keep a gamepad's buttons while it is open (Gboard does), so they aren't offered to the input method.
- Headless Brave sees a gamepad from `/dev/uinput`, but the page needs CDP's `Emulation.setFocusEmulationEnabled` to show its focus.
- A gamepad without hardware: `adb shell uinput -` takes JSON commands (`register`, `inject`, `delay`) on the phone, `/dev/uinput` does the same on Linux. It is unplugged when the program ends. With a headset connected as well, name the device: `adb -s <serial>`.
- A virtual pen works the same way: `BTN_TOOL_PEN` or `BTN_TOOL_RUBBER`, `BTN_TOUCH`, `ABS_X`, `ABS_Y`, `ABS_PRESSURE`, `ABS_TILT_X` and `ABS_TILT_Y`, with the direct input property. Its axes are those of the screen held upright.
- To test a palm next to a pen, use a virtual touchscreen as well. `adb shell input swipe` goes around Android's own palm filter and ends the pen's stroke.
- Android reports a pen's tilt as one angle and a direction, already turned with the screen. `platform_pen_tilt` makes the two angles of the other platforms from it.
- Wayland pens: the compositor also creates objects for the buttons on a tablet. `tablet_protocol.h` has to describe them all, though nothing uses them, or libwayland loses count of the objects and ends the connection.
- Wayland pens: each pen, and each eraser, needs a cursor surface of its own. Sharing one is a protocol error.
- niri sends no pressure when the pen touches down, only with the next change. The first sample of a stroke has the pressure from before.
- XInput 2: a window that asks for its mouse events no longer gets the older ones. While a button it reported is held, `xcb_grab_pointer` fails, so locking the mouse needs `XIGrabDevice`.
- XInput 2: fingers that land during such a grab must be accepted (`XIAllowTouchEvents`), or they come a second time when it ends.
- XInput 2: a warp comes back as movement of the last device, even a pen, with values. `x11_pointers_warped` tells it apart.
- XInput 2: one wheel step comes as a value and as buttons 4 to 7. The buttons are marked as emulated only if the wheel sent the value; if it sent the button, the value is marked. So the buttons are ignored on devices with such values.
- XInput 2 doesn't tell when a pen leaves. Pens and erasers are devices of their own, known by a pressure axis and the last word of their name.
- XInput 2: a pen's lower side button is 2, the upper one 3. They are the right and the middle mouse button, as on the other platforms, though other X11 programs take 2 as the middle one.
- X11 without hardware: Xorg runs as a normal user, invisible, with `xf86-video-dummy` and its own `inputtest` driver, which takes events from a socket (`xf86-input-inputtest-protocol.h`): keyboard, touchpad with pinches, touchscreen, pen with pressure but no tilt. Socket paths must be short, and each takes one connection until the server ends. Xvfb has only a mouse and a keyboard.
- Wayland without the real desktop: `niri --config <file>` runs in that Xorg, with a `DISPLAY` and no `WAYLAND_DISPLAY`, and passes on mouse, wheel, keys and fingers, but no pens, and the mouse doesn't lock. It needs Mesa (`LIBGL_ALWAYS_SOFTWARE=1`) and the focus (`xdotool windowfocus`).
- Windows gives a pen's samples since the last message newest first (`GetPointerPenInfoHistory`), and knows one side button.
- Wine has no pens: `GetPointerPenInfoHistory` is missing and synthetic pointers are stubs. There and with drivers that don't use Windows Ink, a pen is a mouse.
- When a tablet is unplugged in the middle of a stroke, niri sends the same as for a pen that lifts and leaves, so the engine can't tell: it may count as a click.
- A virtual tablet on niri covers all screens together, a virtual touchscreen only the first one. The tablet needs a resolution on `ABS_X` and `ABS_Y` for libinput to take it. It moves the real cursor, so check that the right window has the focus before each press.
- XInput: asking for a gamepad that isn't there can be slow on Windows. One missing slot is asked per second, and ten per second for 3 seconds after `WM_DEVICECHANGE`.
- XInput rumbles until told to stop. A timer stops it too, because no frames run while the user drags the window.
- XInput knows neither names nor, before `xinput1_4.dll`, USB ids. The logo button and the ids come from functions without a name (100 and 108).
- Raw input: Windows puts "IG_" into the device name of what XInput has, too. Those are skipped, so each gamepad shows up once.
- Raw input goes to an invisible window of its own, also without focus. Many gamepads report only changes, so a stick let go meanwhile would stay pushed.
- PlayStation reports: Linux's `drivers/hid/hid-playstation.c` has the formats and checksums, SDL's `SDL_hidapi_ps4.c` and `SDL_hidapi_ps5.c` the short Bluetooth ones. By cable a DualShock 4 has the buttons before the triggers, a DualSense after them.
- PlayStation over Bluetooth: they send short reports until something is sent to them, then full ones until they are switched off. So the first rumble changes what other programs get from the gamepad, and those that use DirectInput may no longer understand it.
- Windows takes output reports only in the longest length the device describes. The length of the input reports tells USB (64) from Bluetooth (78 or more).
- The motors run until told to stop. A timer does it while the window is dragged, and a report that fails is only sent again if it stops them.
- HID doesn't say what a button is for. The two usual orders in [gamepad_hid.c](../engine/src/platform/gamepad_hid.c) come from SDL's list, [gamecontrollerdb.txt](https://github.com/mdqinc/SDL_GameControllerDB); 15 buttons or more mean Android's.
- HID gamepads without hardware need `/dev/uhid`, which only root may use here. A virtual machine has its own: NixOS' `qemu-vm.nix` with Wine and Xvfb, `hid_playstation` blocked, and `hid.ignore_special_drivers=1`, or no driver takes PlayStation ids. The descriptions are in hid-tools (`sony_gamepad.py`).
- Wine passes PlayStation gamepads on through raw input, but makes short reports from the full Bluetooth ones. With a Bluetooth description on the USB bus it leaves them alone. Its own SDL also sends to them; `Enable SDL` = 0 under `winebus` in the registry stops that. For other HID gamepads, set `DisableInput` = 1 as well.
- Wine: the testbed runs in Xvfb with `WAYLAND_DISPLAY` unset and a `WINEPREFIX` of its own, and sees gamepads from `/dev/uinput`. Close it with `wine taskkill /im testbed.exe`: `console.log` is complete only after a normal end. Don't build meanwhile, or short presses are missed.
- In the testbed, gamepads steer the camera until Back is pressed; then they work the UI.
- `bytes_to_codepoint` reads past the end of cut-off UTF-8; check the length first.
- Windows: the window has no input context outside of text fields, so the game gets all keys. `WM_IME_COMPOSITION` must not reach `DefWindowProc`, or the finished text comes a second time as `WM_CHAR`. A key that the input method took arrives as `VK_PROCESSKEY`.
- Input methods in Wine come from X11: `XMODIFIERS=@im=fcitx`, with a window manager such as Openbox. Wine ignores `CPS_CANCEL`, so a cancelled word comes back with the next letter, and gives the input method the keys outside of text fields, too. It reports the composition's caret always at the start. With `UseOnTheSpot=True` it doesn't say where the caret is, so the suggestions open at the window's corner; without it they open at the caret, but the text field doesn't show the word.
- `nix-shell input_method.nix` starts Fcitx on the current desktop, also with `--run`.
- OpenXR hands: some runtimes make a hand up from how a controller is held, and some show hands as the generic controller (`khr/simple_controller`), whose select is a pinch. `XR_EXT_hand_tracking_data_source` leaves the first out, and `xr_hand_device_choose` keeps the second from pressing twice.
- Quest: while a hand is used, the controllers' poses stay active, and the hand is missing for a moment again and again: 39 times in one try, 15 of them under 0.15 s. Whatever follows it directly drops presses, so `xr_hand_keep` waits for 0.25 s. The log line "the left hand uses ..." says why it changed.
- Quest, a hand and a controller at once: it is off until `xrResumeSimultaneousHandsAndControllersTrackingMETA`. Hands are then also seen while they hold a controller, so the interaction profile of `/user/hand/...` decides: one that is put down moves to `/user/detached_controller_meta/...`, for which the Touch bindings have a pose that nothing reads. A left controller in the right hand counts as put down. A hand that is lost goes on as an active generic controller, which counts as nothing then. It takes more power, replaces the change by double tap, and doesn't go together with body tracking.
- Monado's simulated controllers have no hands. An OpenXR API layer (`XR_API_LAYER_PATH`, `XR_ENABLE_API_LAYERS`) can answer `xrLocateHandJointsEXT` with made-up ones and take the controllers' poses away. If Monado ignores `kill`, the next one doesn't start.
- Install on the phone with `adb install --no-incremental -r`. Clearing `.zig-cache` makes a new signing key, and the phone then refuses the update.

## Not tried on real devices

Tests or builds pass, but nobody has used these on the real thing:

- **Gamepads:** any real one. Virtual ones work on Linux and Android 14, with rumble requests reaching them; on the web, a virtual one works in Brave on Linux. Older Android versions use other rumble calls.
- **Windows:** everything; it was never run there. In Wine the testbed starts, and gamepads work: four virtual ones, all buttons, sticks, triggers, rumble requests that end by themselves, unplugging with a button held, plugging in again. Each of the three XInput DLLs works, and without any there are no gamepads. Looking for missing gamepads takes 2 µs once a second there, and the whole update about 4 µs per frame, mostly for reading the clock. Not tried: a real gamepad, wireless ones, and what the search costs on Windows, where it may be slower. Raw input works in Wine with virtual gamepads: a DualShock 4 and a DualSense by USB and Bluetooth, with short, full and damaged reports, four at once and a fifth that waits, next to one from XInput, unplugged with a button held and while rumbling, with the mouse locked, without focus, and without hid.dll. A report takes 6 µs, also at 1000 per second, a rumble request less than 0.5 ms. Not tried: whether rumble is felt, above all on a DualSense, whose newer firmware has another way that isn't used; real Bluetooth and its delays; the DualSense Edge's reports beyond being recognized and its rumble request; Sony's USB adapter; gamepads of other makers, whose buttons may be in another order; DS4Windows and Steam next to it; and dragging the window by hand, where Wine leaves the dragging to the window manager (tried only with messages and no frames). Input methods work in Wine with Fcitx 5 and Pinyin: composing, picking a suggestion, Enter, Escape, clicking away, suggestions at the caret. Not tried: Microsoft Pinyin, Japanese (the marked part is only tested with made-up input), Korean, the emoji panel, and two things that Wine doesn't do: dropping an unfinished word, and giving the game all keys outside of text fields while the input method is on. Pens never ran at all, not even in Wine, which has none: only the translation from Windows' values to samples is tested. Check there that the pen hovers, clicks the UI, drags the title bar, and that its position is exact on a second screen with another scale. Other input features weren't tried in Wine either.
- **macOS:** the same, and it can't even be built here.
- **Web:** Safari: its gesture events were only made up in Brave, so whether it also sends Ctrl+wheel, and in which order, is open, and so is a touchpad on an iPad. Firefox: pinches, and Ctrl+wheel over disabled buttons. Any real touchpad. Whether the browser's zoom by Ctrl and +, -, 0 works in a window: the page doesn't cancel those keys.
- **Android:** password fields, Chinese typing, versions before 11, Quest.
- **Wayland input methods:** KDE and GNOME, IBus, Japanese, use with an Arabic layout. Fcitx 5 with Pinyin works on niri.
- **X11 input methods:** IBus, Japanese. Fcitx 5 with Pinyin works in Xvfb with Openbox, also when it starts late, stops in the middle of a word and comes back.
- **X11:** any real touchscreen, touchpad or tablet, a server with XInput older than 2.2 or without gestures, and window managers that take touches for themselves. Virtual ones work on Xorg: fine and whole wheel steps, two fingers, pinches, a pen and an eraser with pressure and tilt, unplugging in the middle of a stroke. Mouse lock, key repeat, input methods and file drops still work next to them, and without libXi the mouse works as before. In Xwayland only a real mouse was tried.
- **Two fingers on the node graph and viewports:** Safari on an iPhone, where the page might zoom along. An Android phone works, in the app and in Brave.
- **Hand tracking:** headsets other than the Quest 3S. There, two hands work, a hand next to a controller, and scrolling by pinching. How much more power that takes wasn't measured.
- **Pens:** any real one. A virtual one works on Android 14 and on niri. On Wayland, KDE and GNOME weren't tried, nor a tablet with buttons of its own.

## Next steps

In the suggested order; steps 1 to 7, gamepads and pens on Android, input methods on X11, pens on Wayland, everything through XInput 2 on X11, gamepads, input methods and pens on Windows, and steps 11 to 16 are done. First what can be tested here, then what matters most. "Testable" means with the Linux laptop and the Android phone.

| Step | Testable |
|---|---|
| 8. Gamepads on macOS | **Needs a Mac**, also to build |
| 9. Input methods on macOS | **Needs a Mac**, also to build |
| 10. Pen on macOS | **Needs a Mac and a tablet**, also to build |
| 11. Gamepads without XInput on Windows | **Done**, in Wine with virtual ones |
| 12. Web: pinches over HTML panels | **Done**, in Brave; Safari only with made-up events |
| 13. Two fingers zoom graphs and viewports | **Done**, tried on an Android phone |
| 14. Hand tracking in XR | **Done**, tried on the Quest 3S |
| 15. One hand and one controller in XR | **Done**, tried on the Quest 3S |
| 16. Scrolling by pinching in XR | **Done**, tried on the Quest 3S |

A virtual device sends the right events, but can't show how a real gamepad is mapped or whether rumble is felt.

### 8. Gamepads on macOS

- **Scope:** the GameController framework: buttons, axes, coming and going, rumble where offered.
- **Files:** new `platform_gamepad_macos.m`; `platform_gamepad_none.c`; `build.zig` (framework).
- **Done when:** an Xbox or PlayStation gamepad works in the testbed as on Linux.

### 9. Input methods on macOS

- **Scope:** fill in the empty `NSTextInputClient` methods of `ContentView`. Characters come from `keyDown` now; they have to come from `insertText` while a text field has focus.
- **Files:** `platform_macos.m`.
- **Done when:** Pinyin and Japanese type with suggestions at the caret, accents by dead keys work, and keys still reach the game.

### 10. Pen on macOS

- **Scope:** pressure, tilt and eraser from the mouse and tablet events.
- **Files:** `platform_macos.m`.
- **Done when:** strokes change with pressure, and a mouse still gives samples as before.

### 11. Gamepads without XInput on Windows (done)

- **Scope:** DualShock 4 and DualSense by USB and Bluetooth, with rumble, through raw input. Others by their HID description, if they have two sticks, a directional pad and a usual number of buttons. XInput stays as it is, each gamepad shows up once, and at most four work together. Without hid.dll everything is as before.
- **Files:** `platform_gamepad_win32.c`, new `win32_gamepad_raw.c` and `gamepad_hid.c`; `input_gamepad_tests.c`.
- **Done when:** virtual ones work in Wine next to an XInput one, rumble ends by itself also without frames, and mouse lock still works.

### 12. Web: pinches over HTML panels (done)

- **Scope:** a touchpad pinch or Ctrl+wheel over the UI never zooms the page. The node graph and what a viewport shows zoom with it, around the pointer; over anything else nothing happens. The graph takes pinches on every platform. The browser's zoom by keyboard and normal scrolling stay as they were.
- **Files:** `web/ui_dom.js`, `platform_web.c`; `UI_POINTER.zoom` in `ui_plugin.h`, `ui_pointers.c` and `ui_host_system.c`; `UI_BOX_FLAG_ZOOM` and `ui_box_zoom` in `ywmaa_ui`, `ui_graph.c`; `ui_layout_tests.c`, `ui_html_tests.c`, `pen_tests.c`.
- **Done when:** in Brave, pinches and Ctrl+wheel over the canvas, a panel, a list, the graph and a viewport leave the page's size alone, and the graph zooms by as much as the fingers do.

### 13. Two fingers zoom graphs and viewports (done)

- **Scope:** two fingers zoom and move the node graph on every platform, around the point between them; one finger moves it as before. What the first finger began is dropped: a node stays where it is, a wire is neither connected nor cut. In HTML panels, two fingers on a viewport reach the engine as on the canvas. Over other panels they still zoom the page, for those who need it larger.
- **Files:** `ui_core.c` (`finger_zoom_update`), `ui_graph.c`, `web/ui_dom.js`; `ui_layout_tests.c`, `ui_html_tests.c`.
- **Done when:** in Brave with simulated fingers, the graph zooms by as much as the fingers do and the page keeps its size, also when a node leaves the graph under a finger.

### 14. Hand tracking in XR (done)

- **Scope:** without controllers, each hand points at panels and presses by pinching with the index finger, through the same pointer as a controller's ray. Games read the 26 joints, the aim and the pinches of all fingers with `input_get_xr_hand`; `input_get_xr_controller` stays for controllers, and only one of the two is active per hand. Hands are recorded and replayed. The headset's own gesture, palm to the face, presses nothing. Where the runtime has no hand tracking, nothing changes.
- **Files:** `platform_xr.c`, new `xr_hands.c`; `input.c`, `input.h`, `input_stream.h`; new `ui_xr_ray.c`, `ui_host_system.c`; `AndroidManifest.openxr.xml`; `game_panels.c`, `game_xr_controls.c`; new `xr_hand_tests.c`, `input_tests.c`, `ui_gui_tests.c`.
- **Done when:** in Monado with made-up hands, a hand drags a slider; losing it, or changing to a controller and back in the middle of a press, lets go without a click, and a hand that comes back pinching presses only after it has opened. On the Quest 3S: the same with real hands.
- **Left out:** scrolling by pinching and moving, which is step 16. Drawing the hands. Pinches as bindings for actions.

### 15. One hand and one controller in XR (done)

- **Scope:** each side chooses for itself, so one hand can pinch while the other holds a controller, where the runtime has `XR_META_simultaneous_hands_and_controllers`. A hand that holds a controller is that controller. A hand or its aim that is missing for under 0.25 s stays as it was, so a drag goes on; fingers closing around a controller press nothing. Elsewhere both sides change together, as before.
- **Files:** `platform_xr.c`, `xr_hands.c` (`xr_hand_keep`); `xr_hand_tests.c`.
- **Done when:** in Monado, the left hand drags a slider through gaps of 0.05 s while the right side stays a controller, a gap of 0.6 s lets go, and the extensions may be missing or fail. On the Quest 3S: the same with a real hand and controller.
- **Left out:** showing where a controller lies that was put down. A setting for games to turn it off, for example to save power.

### 16. Scrolling by pinching in XR (done)

- **Scope:** in the engine's own UI, a hand drags like a finger: pinching and moving scrolls and glides on, pinching still is a long press. It has to move 24 UI units instead of 10, so that a hand that shakes still clicks. A hand that is lost while it scrolls stops there. Controllers keep the trigger and thumbstick. Dear ImGui keeps the scrollbar, as for fingers.
- **Files:** `ui_plugin.h` (`UI_POINTER_TYPE_HAND`, `UI_PLUGIN_API_VERSION` 11), `ui_core.c`, `ui_core.h`, `ui_text_input.c`, `ui_host_system.c`; `ui_layout_tests.c`.
- **Done when:** in Monado, a made-up hand scrolls a list on the world panel by pinching its rows, without clicking one, and a pinch that shakes still clicks. On the Quest 3S: the same with a real hand, and 24 units feel right.

### Smaller, any time

- Pens: guess where the pen will be when the picture is shown, for less visible delay in paint apps. Android and browsers have functions for it, elsewhere from the last samples. The guessed part is only shown, never kept.
- Windows: Nintendo gamepads. They have a protocol of their own and are ignored now.
- Several windows: input per window is done on Linux and Windows; only macOS (part 5 of [Several windows](roadmap-engine.md#several-windows)) remains.
