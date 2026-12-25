# UI System: History

Finished milestones and older comparisons of the UI system. The design, rules and next steps are in [UISystem.md](UISystem.md). "Section" means a section of that file. The texts are as they were when the work was done, so some details have changed since.

## Finished milestones

### M0: Foundations — **Done**
- Restore the `zig build test` step.
- Implement WebGPU scissor. Fix problems 5 and 8, and check 7.
- Bring over the `FONT_DATA` pointer fix from `android_platform_ai`.
- **Done when:** tests run, existing text still draws correctly on both renderers, and scissor visibly clips on both.

### M1: Core and layout, no drawing — **Done**
- Box pool, IDs, tree building, pruning, layout.
- **Done when:** unit tests cover fixed/fit/grow, weights, min/max, nested wrapping text, RTL rows, scrolling, duplicate IDs, and state surviving a reorder.

### M2: RENDERED slice — **Done**
- Batched quads, box shader, labels, buttons, hit-testing, `ui_wants_pointer`.
- **Done when:** a settings panel with a label, button and wrapped paragraph (English, Arabic, and mixed) works on Vulkan and WebGPU, and 1,000 simple boxes with one texture draw in a handful of draw calls.

### M3: HTML slice — **Done**
- Command buffer, `ui_dom.js`, event queue, `platform_web.c` changes.
- **Done when:** the *same* panel code from M2 runs as real DOM elements, the button works, Tab reaches it, the text can be selected, the canvas still receives input outside the panel, and an idle panel sends no commands.

### M4: Text input on both backends — **Done** (native typing & clipboard confirmed on Wayland/X11)
- New character event per platform, caret, selection and clipboard for RENDERED. `<input>` for HTML.
- **Done when:** English and Arabic can be typed on both, IME works on web, and typing doesn't trigger game keybinds.

### M5: Usable widget set — **Done**
- Checkbox, slider, scroll area, dropdown, tabs, tooltip, virtualised list, theming, transitions, keyboard/gamepad-ready focus (`E_UI_NAV_ACTION`), plus KUI checklist widgets (image box, nine-slice styles, tree item, draggable window), `ui_wants_pointer()` input gating, and rebuilt debug console (`testbed_lib/src/debug_console.c`).
- **Done when:** the debug console can be rebuilt with the new system.

### M7: Tool-grade UI — **Done** (native runtime checks of lines, curves, clipping, and scrollbars confirmed)
- Everything in section 8, built in this order: capture and popups/modals with focus trap and undo edit hooks, custom drawing (`UI_PAINT` + exact 4-corner bilinear gradients on HTML `<canvas>`), viewport (`ResizeObserver` rect sync), core-owned drag and drop, docking with serialization, pen input (`INPUT_PEN_SAMPLE`), node graph with culling, and on-demand idle rendering.
- **Done when:** a small editor mock-up runs natively and on web, with a docked layer tree (1,000 layers, reorderable), a curve editor, a painting viewport with pen pressure, and a node graph of 200 nodes, without visible lag.

### M8: Defects and basics — **Done**
- [x] Tooltips appear near the pointer, aren't clipped, and stay inside the window.
- [x] **Popup layer:** dropdowns and menus are placed in window coordinates (`E_UI_FLOAT_ANCHOR`), drawn above all windows, and not cut off by scroll areas. They stay inside the window, and dropdowns open upwards when there is no room below. A press outside, Escape, or no longer building the popup closes it. On the web they use the browser's top layer (Popover API).
- [x] Drag previews: the label given to `ui_drag_source` follows the pointer (engine-drawn UI only; HTML drag sources are not supported yet).
- [x] Idle rendering keeps going while a transition runs, and wakes up for each caret blink (`ui_next_frame_delay`, `ui_system_needs_frame`).
- [x] Right and middle click (`UI_SIGNAL`), and context menus (`ui_context_menu_begin`) opened by a right click, a long press, the Menu key or Shift+F10. On web the browser decides what a long press is; iOS has none.
- [x] Double-click and long-press (`double_clicked`, `long_pressed`). Long press is for fingers only, so holding a mouse button still clicks.
- [x] Mouse cursor shapes: chosen by the box under the pointer (`style.cursor`, or its role), set with `platform_cursor_set` on Linux, Windows, macOS and web.
- [x] The focused widget is scrolled into view (`ui_scroll_into_view`).
- [x] Arrow keys, Home and End in menus and dropdowns. Closing one gives focus back to what opened it.
- **Done when:** a dropdown at the bottom of a scroll area opens fully, a right-click menu works with mouse and keyboard on both backends, and hover animations finish in idle mode.

### M9: UI host — **Done** (`d98c0e4`; touch on a device not tested yet)
- [x] A general plugin loader, `core/plugin_loader.{h,c}`: finds a plugin by name, compiled in or in a library, and calls its `<name>_create`. Both renderers use it, also when swapping at runtime.
- [x] `ui_host.{h,c}` with `UI_PLUGIN`, `UI_HOST_API`, `UI_FRAME_INPUT` and `UI_DRAW_DATA` (section 9). This UI is its first plugin, `ywmaa_ui`, still compiled into the engine.
- [x] Several pointers in the input, replacing the single `UI_INPUT` pointer in `ui_core`.
- [x] The engine loop, picking and the game ask the host, not `ui_system`.
- [x] The UI view draws `UI_DRAW_DATA` in layer order, in both vertex formats. Each format's shader and buffers are made when a UI first draws with it.
- [x] A small fake plugin for tests (`test/src/ui/ui_host_tests.c`).
- **Done when:** the testbed looks and behaves the same through the host on Vulkan, WebGPU and web, and unit tests cover layer order, pointer capture and keyboard focus between two plugins.

### M10: UI as a plugin, or none — **Done** (`527d19f`; not run on an Android device, or built on Windows and macOS)
- [x] Move this UI into its own library, `ywmaa_ui`, next to `vulkan_renderer` and `webgpu_renderer`. It is compiled in on web.
- [x] Fonts and textures through `UI_HOST_API`; no engine system includes left in the UI.
- [x] Move the users of `ui_text` to UI labels, and remove it.
- [x] `-Dui=` build option and `--ui=` flag, including `none`.
- [x] A Dear ImGui plugin with the `cimgui` bindings, in its own optional library (approved, section 11).
- [x] Common widgets (`gui_*`), filled in by this UI and by ImGui, with a do-nothing version for no UI.
- [x] Move the testbed's Graphics settings to `gui_*` as the real test.
- **Done when:** a build with `-Dui=none` contains no UI code, shaders or fonts and runs a scene; the testbed runs with this UI, with ImGui, and with both at once, with input going to the right one; the Graphics settings work in both UIs from one source, and compile with `-Dui=none`; and 100 renderer rebuilds with both loaded leak nothing.

### M11: Text — **Done** (`9a29be8`; open: IME on X11, Windows and macOS)
- [x] Multi-line text input (`ui_text_area`), with vertical caret movement and scrolling.
- [x] Undo and redo inside a text input, and double-click to select a word, triple-click a paragraph.
- [x] Numeric input (`ui_number_input`): type a value or drag to change it, with limits and a step.
- [x] Text entry on Android with the soft keyboard: the field asks for it through the host, shows text that is still being composed, and moves up when the keyboard covers it.
- [ ] IME on native platforms. **Since then:** it works on Wayland (`f42513e`, Chinese typed with Fcitx 5 and approved by the owner). X11, Windows and macOS are steps in [roadmap-input.md](roadmap-input.md). The text from before: The UI's side is done and used by Android. Windows, Linux and macOS don't send compositions yet, so Chinese can be shown, pasted and edited there, but not typed. Typing Chinese is untested everywhere, also on Android: postponed by the owner (2026-12-24).
- [x] Exact glyphs at normal sizes and SDF glyphs from 48 pixels up. Glyphs are added when first used, to as many atlas pages as needed.
- [x] Font fallback, so a character missing from one font comes from another (Chinese, Japanese, Korean, Arabic).
- [x] Automatic display scale on every platform, and safe-area margins on Android and web. The scale is 1 in XR.
- [x] Ellipsis for text that doesn't fit, text alignment as a style, and selectable labels.
- [x] Rich text (`ui_rich_text`): several colours, sizes or links in one paragraph.
- [x] A font per text: a style names its font, and the UI holds several at once.
- [x] Bitmap fonts (`.fnt` and its image) as a fixed-glyph font. Sizes scale in whole steps with sharp pixels. TTF stays the default.
- [x] The engine's `font_system`, its bitmap font loader and the `.ybf` files are gone.
- [x] Windows, and panels that call `ui_scroll_to_fit`, stay inside the screen and scroll what doesn't fit, so a phone reaches everything. In layout: a FIT box that scrolls gives up the space its parent doesn't have (`flex: 0 1 auto` in CSS).
- **Done when:** a notes screen with a multi-line editor works in English, Arabic and Chinese on desktop, web and a phone, and stays sharp at any scale.

### M12: Widgets — **Done** (`b9b4f14`)
- [x] Radio buttons, switch, progress bar, spinner, separator, collapsible section.
- [x] Windows: resize by the edges, and bring the clicked one to the front.
- [x] Icons, from an atlas or a font. They come from the Lucide icon font, as characters in `ui_icons.h`.
- [x] Searchable dropdown (combo box).
- [x] Table with sortable, resizable columns.
- [x] Menu bar and submenus, with shortcuts shown.
- [x] Toasts.
- [x] Horizontal scrollbar, and touch scrolling with momentum.
- [x] Virtualised lists with rows of different heights.
- [x] Docking: drag tabs between panes, close tabs, float a pane.
- **Done when:** the editor mock-up has a menu bar, a sortable table and a dock layout that can be rearranged by dragging, on both backends.

### M6: XR panels — **Done** (`2a88702`, quad layers `9806f18`)
The design of panels is in UISystem.md.

- [x] **6.1 Instances and host input:** several instances of a plugin share fonts, glyph atlas, images, geometry and text scratch. The host gives panels their pointers and the keyboard, and compares what they draw with the last time. An instance costs 374 KB for this UI (512 boxes) and 19 KB for Dear ImGui, without its picture (4 MB for 1024×1024).
- [x] **6.2 Pictures and quads in the scene:** drawing of UI geometry is a reusable part (`render_ui_draw.c`), used for the screen and for the pictures (`render_view_ui_panels.c`). The world's depth picture is stored only while a panel is visible.
- [x] **6.3 Rays and demo:** the controllers' aim pose (also recorded and replayed), mouse and fingers, beams and dots, bindings for Windows Mixed Reality controllers. The testbed has a panel of each UI ("World panels"; they open by themselves in XR).

Checked:
- 202 unit tests; builds for Linux, web, Windows and Android (also headset), and without a UI.
- With the mouse on Vulkan, `--vulkan-legacy` and WebGPU: clicks, sliders, typing, Tab, scrolling, dropdowns. In a browser: tabs, checkboxes and tooltips.
- An object in front of a panel hides it; 12 renderer rebuilds, two backend swaps and a resize with both panels open.
- In Monado's simulator, both eyes: hovering with both hands, dragging a slider with the left, pressing and scrolling with the right. The trigger loads the scene only when the hand is not on a panel.
- **Not checked:** fingers on panels.

- [x] **6.4 OpenXR quad layers:** a panel with `xr_layer` is shown by the headset's compositor, with its beam and dot. The testbed's panels have the switch "OpenXR layers".

Checked in Monado's simulator, with both UIs:
- The panels' corners are within 1 pixel of where they are without layers.
- Switching, dragging a slider, scrolling with the thumbstick and closing work. No copies while nothing changes (0 in 3 s).
- 3 renderer rebuilds with layers, switching them off and on, and a loaded scene. No validation messages from the layers.
- A runtime that has no layers, and one that rejects them at the end of a frame: the panels go on in the eyes.
- 204 unit tests; builds for Linux, web, Windows and Android (also headset), and without a UI.

Checked on a Quest 3S, by the owner:
- Both panels with a controller, with "OpenXR layers" on and off, and a renderer rebuild.
- The headset's keyboard opens for a text field, types, and opens again after it was closed. Two problems were fixed for this: the request of a panel was cleared before it was read (on every platform), and the Quest closed the keyboard when the trigger was let go.

### M15: Reach — **Done** (2026-12-25)

- [x] **15.1 Gamepad focus:** the testbed's settings, with dropdown, slider, tabs and scroll area, work with only a gamepad, drawn by the engine, in HTML and in Dear ImGui. How it works: UISystem.md, section 7. `UI_PLUGIN_API_VERSION` is 5.
  - **Tried with virtual gamepads:** Linux (Vulkan, and swapping to WebGPU and back from the gamepad), Brave, and an Android 14 phone with its on-screen keyboard. No real gamepad yet.
  - **Found on the way:** Enter opened a dropdown with a filter and chose an item at once; in HTML a dropdown opened by key started at its first item, not the chosen one; Gboard kept a gamepad's buttons while it was open, so on Android they no longer go to the input method first.
  - Unit tests: `test/src/ui/ui_nav_tests.c`, and `host_gamepad` in `ui_host_tests.c`.
- [x] **15.2 Screen readers on web:** the page gets role, state and name of every widget, and toasts are announced. How it works: UISystem.md, section 6.
  - **Checked** in headless Brave: the browser's accessibility tree has a name for every control in the testbed's settings and its other windows, and axe-core 4.10 finds nothing serious or critical, in the dark and the light theme. Left: a minor remark that a table row is a `<button>`, and the canvas is outside the page's landmarks.
  - **Not checked:** a real screen reader (NVDA, Orca, TalkBack), the debug console, and text on translucent panels, whose contrast axe can't always work out.
  - **Changed looks:** muted text has more contrast, and the chosen item of a list or table has a tinted background instead of the accent colour.
  - **Found on the way:** in HTML a dropdown with a filter opened with blank rows, because the scroll position was sent before the rows.
  - Unit tests: `ui_html_accessibility` and `ui_html_scroll_after_children` in `ui_html_tests.c`.
- [x] **15.3 Screen readers on desktop:** the engine-drawn UI is read on Linux and Windows (x86_64) through AccessKit 0.24. How it works: UISystem.md, section 6. `UI_PLUGIN_API_VERSION` is 6.
  - **Heard with Orca 50.3** on X11: names, roles and states of the settings, checkboxes, dropdowns, menus with arrow keys, tree items, toasts, and text fields by letter, word, line and selection, also in Arabic. Pressing, focusing and setting a slider from the reader's side work.
  - **Size:** the libraries are 4.7 MB (Linux) and 5.4 MB (Windows) in the repository, about 1.9 MB compressed. `engine.dll` grew from 0.90 to 1.41 MB.
  - **Checked too:** it starts and exits cleanly with a reader and with no D-Bus at all, and it builds with `-Daccessibility=false`.
  - **Not checked:** Windows with a real reader (Narrator, NVDA), only that it builds. Orca on a Wayland session.
  - **Found on the way:** `expect_to_be_true(a && b)` in the unit tests passed when `a` was false. The macros in `test/src/expect.h` are fixed, and all tests still pass.
  - Unit tests: `test/src/ui/ui_access_tests.c`, and `host_access` in `ui_host_tests.c`.
- [x] **15.4 Localisation:** the testbed's settings change between English and Arabic while running, with all six Arabic plural forms, and nothing loses focus or state. How it works: UISystem.md, section 13. `UI_PLUGIN_API_VERSION` is 12: the common widgets take a key and a text.
  - **Decided by the owner:** UISystem.md, section 11, number 13.
  - **Checked in Brave**, in a build that changed the language by itself every 4 seconds: a field keeps focus and selection and typing goes on, an open dropdown stays open with new texts, a slider follows the pointer, and a list stays scrolled. Also choosing the language with the mouse and with keys.
  - **Checked on Vulkan and WebGPU:** choosing the language, with Dear ImGui staying English, also after a rebuild and a swap. Typing across a change, on Vulkan. All builds pass. Not run on a phone or in XR.
  - **Plural rules** give CLDR 49's form for all its samples in 81 languages. CLDR 49 moved Vietnamese to the languages with a singular.
  - **Found on the way, and fixed:** in right-to-left text the engine didn't mirror brackets. An open tree row was laid out from left to right, because its arrow counts as a left-to-right letter. In HTML, dropdowns and switches kept their left-to-right order. The arrow keys of tabs went the wrong way. U+200E and U+200F now work as direction marks.
  - **Found, not changed:** in HTML, choosing an item of a dropdown with the mouse leaves the focus nowhere, also without a change of language.
  - Unit tests: `language_tests.c`, `ui_language_tests.c`, `keys_work` in `ui_gui_tests.c` for both UIs, and `ui_text_layout_bidi`. Pictures: `translated-english`, `translated-arabic`, and `translated-switched` with an open dropdown.
- [x] **15.5 Inspector:** a window with the tree of boxes and the bounds, ID, key, size rules and style of the one under the pointer, for the screen and the panels in the world. How it works: UISystem.md, section 8, "Inspector".
  - **Decided by the owner:** UISystem.md, section 11, number 14.
  - **Checked on Vulkan and WebGPU:** the settings with an open dropdown, a panel in the world, a held box across a rebuild and a swap, closing the panel whose box is held, and everything in Arabic. In Brave the same without rebuild and swap, and 48 picks in a row, each scrolled to in the tree. All builds pass. Not run on a phone, with a real finger, or in XR.
  - **Closed it costs nothing:** the same boxes, frame memory, allocations and drawn boxes as before it was opened (unit test), and a frame of 1,000 buttons takes 0.3% more instructions with this change, less than 1 µs. A program that doesn't use it doesn't contain it (symbol check).
  - **Found on the way:** the window is built after the picking, so looking for it among the boxes of this frame picked what was behind it. On a page the tree sometimes stayed where it was after new rows, so it is scrolled for 4 frames.
  - F1 to F24 now reach the game also while an HTML element has focus.
  - Unit tests: `ui_inspector_tests.c`. Pictures: `inspector`, `inspector-arabic`.
- [x] **15.8 Vibration for long presses and drops:** a finger feels context menus, selected words, picking up and dropping, once each. How it works: UISystem.md, section 5, "Vibration". `UI_PLUGIN_API_VERSION` is 9.
  - **Checked** in headless Brave with simulated fingers, counting `navigator.vibrate`: docking tabs in HTML, and long presses, a list and two fingers with everything drawn by the engine. On a phone (Android 14), counting Android's own list of vibrations: the same in the app, and in Brave one from the browser for each held layer or tab. Tried by hand in both with silent mode off, also two fingers on the node graph: it feels right.
  - **Found on the way:** a finger that scrolled a list of `ui_drag_source` rows also dragged the row, and dropped it somewhere else at the end. In HTML, a finger that opened a tab's menu and then moved also dragged the tab.
  - **Fixed on the way:** with one floating panel over another, the switches of the lower one were drawn on top of the upper one. Floating boxes are now drawn together with what floats in them, as in HTML. Unit test: `ui_floating_order`.
  - **Headless Brave** sends no `contextmenu` for a held finger, so the check sends that event itself.
  - Unit tests: `ui_haptic_*` and `ui_html_dock` in `ui_widget_tests.c`, `ywmaa_ui_vibrates` in `ui_gui_tests.c`.
  - **Later, ticks for steps:** a finger feels each step of a number field and of the new `ui_slider_steps`, at most one per frame. `UI_PLUGIN_API_VERSION` is 10, for `UI_HAPTIC_TICK`. Checked in headless Brave: 9 for 9 steps of a slider, 8 for 8 of a number, none for the mouse, keys, smooth sliders and at an end. Not tried on a phone.
- [x] **15.6 Picture tests:** 19 screens drawn without a GPU and compared with saved pictures, as part of `zig build test-ui`. How it works: UISystem.md, "Building and checking".
  - **Decided by the owner:** PNGs in the repository, almost no tolerance, small screens of their own, and `zig build pictures` stays without a UI.
  - **Screens:** settings in English and Arabic; all controls in the dark and the light theme and at twice the size; hover, press and focus; text with a selection; dropdown, menu, window with toasts, modal; table and tree, docking, colour picker, node graph; boxes with borders, gradients and shadows; lines, icons, images and large text.
  - **Checked with deliberate changes:** the button's green 0.25 -> 0.27 (5 of 255) fails 13 screens, corners of 5 instead of 6 units fail 16, each with a picture of the difference. A missing saved picture fails, and so does one that belongs to no screen.
  - **The same pixels** come out when built for this processor and for a plain x86_64. Other systems and processors weren't tried.
  - **Cost:** 0.2 s to run, and 288 KB in the repository. No new dependency: `stb_image` reads the PNGs, and Zig's library compresses them.
- [x] **Small steps: dropped files, HTML drags, Notes, focus** (2026-12-25). How they work: UISystem.md, sections 7 and 8, "Interaction". `UI_PLUGIN_API_VERSION` is 13, for `UI_FRAME_INPUT.files`, `UI_WANT_FILES` and `UI_WANT_PAGE`.
  - **Dropped files:** `ui_file_target`, in the testbed under General > You.
  - **HTML drag sources** didn't work at all before, not only their preview: the page never told C about the press. A finger scrolls a list by moving along it, and picks a row up by moving across or holding still.
  - **Notes window:** resizable, and its text area grows with it.
  - **Focus after a click** in HTML goes back to the game.
  - **Fixed on the way:** in right-to-left, a window's left and right edges were swapped and couldn't be resized properly, in every backend. That was so for all resizable windows, such as those of docking.
  - **Found while checking:** files over HTML went to Dear ImGui if one of its windows was behind the page there. That is what `UI_WANT_PAGE` is for.
  - **Checked** in English and Arabic: on Vulkan and WebGPU under X11, with files from a real Xdnd source, also after a rebuild and a swap, without validation messages; in HTML in headless Brave, with the browser's own simulated files, mouse and fingers. Not tried: Wayland, macOS and Windows with real files, and a real phone.
  - **Tests:** `host_files`, `ui_file_targets`, `ui_html_files`, `ui_html_drag_source`, `ui_window_resize_rtl`, and three pictures. The 24 older pictures are unchanged.
- [x] **15.7 Several OS windows** (2026-12-25): on Linux, a docked tab dragged out of the main window becomes a window of the system, works there, and goes back when it is dragged in or closed. How it works: UISystem.md, section 7, "Other windows of the system", and section 8, "Docking". `UI_PLUGIN_API_VERSION` is 14, for `UI_HOST_API.windows`.
  - **Decided by the owner:** see UISystem.md, section 11.
  - **Checked** on Vulkan and WebGPU, under X11 with and without a window manager, and on Weston (our title bar) and sway (its own): dragging out, back and between windows, typing, menus, dropdown, clipboard, cursors, moving, resizing, closing, saving and loading the layout, and Escape during a drag. Also in Arabic (X11 and Weston), after a rebuild and a swap, and closing the main window with the other one open. No validation messages. In HTML (Brave), tabs still move and float inside the page.
  - **Cost:** with one window, the same boxes, pictures and frame times as before. An unchanged window isn't drawn. With idle rendering, two windows together draw nothing until something happens.
  - **Memory:** with one window, the same 149 blocks are left at the end as before. A second window adds 12, all of them the shader system's, which leaves some for every shader.
  - **Fixed on the way:** on Wayland with NVIDIA's Vulkan, other windows kept their first picture (`vulkan_window.c`).
  - **Seen once and not again:** one file dropped on a second window under X11 wasn't taken, after a swap. About 40 more tries worked, and nothing was found in the code.
  - **Not tried:** a real desktop such as GNOME, KDE or niri, screens with different scales, dropped files on Wayland, and fingers and pens in a second window.
  - **Tests:** `ui_dock_window_tests.c`, and new ones in `ui_host_tests.c` and `window_tests.c`. The 27 pictures are unchanged.
- [x] **15.7 on Windows** (2026-12-25): the same as above, with `platform_win32.c`. How it works: roadmap-engine.md, "Several windows", part 5. The UI, docking and the renderers' surfaces needed no changes.
  - **Checked** in Wine under X11, with openbox and with Wine's own frames, on Vulkan and WebGPU: dragging out and back, Escape during a drag, typing, dropdown, hovering and the wheel in both windows, selecting past the edge, clipboard, cursors, files from an Xdnd source, moving, resizing, minimizing the main window, closing by title bar, by Alt+F4 and by closing the main window. Also in Arabic, and after a rebuild and a swap with the second window open, and with a saved layout. The validation layers report only what they do without it. Once more on X11.
  - **Cost:** one window has the same picture and frame times as before, on Linux and in Wine. Opening and closing a second one 35 times leaves no more memory in use than 5 times.
  - **Fixed on the way, everywhere:** once the mouse had been in another window, the main one didn't hover or scroll any more (`render_view_pick.c` kept the mouse's moves from the UI, and `input.c` dropped the one that comes back to the same pixel).
  - **Fixed on the way, on Windows:** the second press of a double click got lost. Alt+F4 did nothing. The program stood still while its title bar was held, and used a whole CPU core while minimized.
  - **Not tried:** a real Windows PC.
  - **Tests:** `window_tests.c` (pinches, the system's loop, placing, the mouse coming back).

### M13: Layout and style — **Done** (2026-12-24)
- [x] **13.1 Wrapping rows:** `UI_LAYOUT.wrap` and `line_gap`, right-to-left too. How it works: UISystem.md, section 4. The testbed's Widgets window uses it for its button rows.
  - **Checked:** in a narrow window the row of message buttons breaks before "Error" on Vulkan, WebGPU and in HTML (Brave), also after a rebuild and a swap. All builds pass. Not run on a phone or in XR.
  - **New check:** a page of 400 random layouts, 6,590 boxes, compares the engine's rectangles with a browser's (UISystem.md, "Building and checking"). 395 are the same, within 0.6 units.
  - **Found with it, and fixed:** the two backends differed in 145 of the 400. In HTML, `FIXED` boxes grew with their content, `FIT` boxes weren't limited to the available space, and `GROW` boxes with a max width weren't aligned. In the engine, `GROW` boxes ignored their padding when sharing the space, so boxes with different padding now get slightly different widths.
  - Unit tests: `ui_layout_wrap_row`, `ui_layout_wrap_grow` and `ui_layout_wrap_rtl_and_align` in `ui_layout_tests.c`, and `ui_html_css`.
- [x] **13.2 Grid:** `ui_grid_begin`, with fixed, fitting and weighted columns, columns repeated as often as they fit, and children over several columns. How it works: UISystem.md, section 4. The testbed's Widgets window has a Layout tab with a form and a gallery.
  - **Checked:** labels and fields line up, and the gallery goes from 2 to 4 to 7 columns with the window's width, on Vulkan, WebGPU and in HTML (Brave), also after a rebuild and a swap. All builds pass. Not run on a phone or in XR.
  - **Against a browser:** 400 more random layouts, with grids. 397 are the same, and the other three have a box narrower than its own padding, a known difference. It found one mistake: when a grid with a min or max width is measured inside a `FIT` parent, CSS repeats its columns to fill that width.
  - A separator in a grid takes a whole row.
  - Unit tests: `ui_layout_grid_form`, `ui_layout_grid_columns`, `ui_layout_grid_repeat` and `ui_layout_grid_rtl_and_align` in `ui_layout_tests.c`, and `ui_html_css`.
- [x] **13.3 Anchors for floating boxes:** `float_x` and `float_y` put a floating box at any side or in the middle of its parent or the window, and `UI_WINDOW_CONFIG.is_centered` keeps a window in the middle. What left and right mean in right-to-left layouts: UISystem.md, section 4. The Layout tab has a button with a badge, and a dialog.
  - **Checked:** the badge stays at the button's corner and the dialog in the middle, at window widths from 260 to 1280, on Vulkan, WebGPU and in HTML (Brave), natively also after a rebuild and a swap. All sides in the window, right to left too, in the web build. All builds pass. Not run on a phone or in XR.
  - **Against a browser:** 400 more random layouts, with floating boxes. 389 are the same, and the other 11 are the known differences.
  - **Fixed on the way:** in HTML, a floating `GROW` box was too big by its parent's padding, a `FIT` one got narrower near its parent's side, and a toast counted as an open menu for the arrow keys, Escape and gamepads. In the engine, a floating box moved the wrong way when its right-to-left parent scrolled sideways, and boxes anchored to the window were clipped by the box they are in.
  - Toasts use the bottom right corner instead of a huge offset.
  - Unit tests: `ui_layout_float_sides`, `ui_layout_float_window_sides`, `ui_layout_float_scrolls_rtl` and `ui_window_centered` in `ui_layout_tests.c`, and `ui_html_float_sides`.
- [x] **13.4 Shadows and gradients:** `UI_STYLE.shadow` and `ui_box_gradient_set`, with shadows on popups and windows from the theme. How they work: UISystem.md, section 5. The Widgets window has a Style tab. `UI_PLUGIN_API_VERSION` is 7: `UI_VERTEX` keeps its size, but has a new mode and uses `params.w`.
  - **Checked:** the Style tab, overlapping windows and dropdowns look alike on Vulkan, WebGPU and in HTML (Brave), in the dark and the light theme. Along the edge of a glow, the engine's colours are within 2 of 255 of the browser's. Tooltips on a panel in the world, a rebuild and a swap work. All builds pass. Not run on a phone or in XR.
  - **Draw calls:** the stress test needs 1560 quads in 27 draws, as before.
  - **Against a browser:** shadows and gradients on the containers of the 1200 random layouts change nothing: the same 19 differ.
  - **Fixed on the way:** the engine's translucent borders replaced the background instead of being drawn over it. In the light theme, popups, tooltips and toasts had dark text on a dark background; they are light now.
  - Unit tests: `ui_html_shadow_and_gradient` and `ui_draw_shadow_and_gradient` in `ui_html_tests.c`.
- [x] **13.5 Themes and opacity for a part:** `ui_theme_push`, `ui_theme_pop` and `ui_box_opacity_set`. How they work: UISystem.md, section 5. The Style tab has a dark and a light panel, and a box with an opacity slider. Toasts fade with it.
  - **Checked:** the Style tab looks alike on Vulkan and in HTML (Brave), with a dropdown and toasts from the light panel, and a light tooltip in the engine. A light panel in the world next to a dark screen, a rebuild and a swap to WebGPU work. All builds pass. Not run on a phone or in XR.
  - **Opacity, compared:** the engine fades every color, and the browser the finished picture. The difference is small in the dark theme and clear for a light panel over a dark background. A picture per faded box was left out by the owner's decision: it needs a render pass each, and by calculation 1.6 MB for a panel of 570×700, or 14 MB at a phone's scale of 3.
  - **Draw calls:** the stress test still needs 27 draws.
  - **Against a browser:** not run again, because `ui_html_css_build` didn't change.
  - **Fixed on the way:** the engine's scrollbars were always white, so they could hardly be seen in the light theme. They use the theme's colors now, and look the same as before in the dark one.
  - Unit tests: `ui_theme_tests.c`.
- [x] **13.6 A settings screen for every size:** the testbed's settings are cards in a repeating grid, in a panel of at most 680 units. No code asks for the screen's size. A button hides them. With this, M13 is done.
  - **Checked:** all four tabs on Vulkan and in HTML (Brave) at 360×740, 600×740, 1280×720 and 1920×1080, and in HTML also at 480 and 800. Nothing is cut off. Some of them also in the light theme, right to left, on WebGPU, at 740×360, with a safe area of 24 and with a scale of 3. With a simulated keyboard of 330 units, the engine scrolls the field and its caret above it. Typing in the Style tab's themed fields works on both backends, also in Arabic. So do dragging a window, a rebuild, and a swap to WebGPU and back. All builds pass. **Not run on a phone:** none was free.
  - **Differences that stay:** the browser uses the system's font, so lines can break elsewhere. Its scrollbar takes 8 units from the content; the engine's lies in the padding.
  - **Line height:** the engine used the font's own height, 38 units for text of 18, and HTML 27. Both use 27 now, by the owner's decision.
  - **Windows on small screens:** Notes started at a fixed place outside a 360 wide screen. All windows stay on the screen now (UISystem.md, section 5).
  - **Draw calls:** the General tab went from 581 quads in 31 draws to 801 in 17. The quads are more switches, text and cards with shadows. The stress test adds 1002 quads and no draws: 1803 in 17.
  - **Against a browser:** `ui_html_css_build` changed, and the same 19 layouts differ.
  - **Fixed on the way:** a `GROW` box in a `FIT` parent collapsed in HTML. In the light theme, a switch that was on had no visible knob. The color picker's hex field ran out of its window. The engine's vertical scrollbar was at the right in right-to-left layouts. Popups in HTML could leave the window. Checkboxes and slider tracks were light in HTML's dark theme.
  - Unit tests: `ui_window_stays_on_screen`, `ui_controls_for_fingers` and `ui_scrollbar_right_to_left` in `ui_widget_tests.c`.
- **On an Android phone** (2712×1220, checked 2026-12-25):
  - **In the app:** the panel moves up for the on-screen keyboard, so the caret stays above it, in the Name field and in the text area of Notes, and it goes back afterwards. Dropdowns, Notes, Widgets and scrolling with a finger work.
  - **In the phone's browser (Brave):** the same for the keyboard and the dropdowns, which open upwards where there is no room below. Notes and Widgets weren't opened there.
  - **Bloom, tonemapping and UI took 5.2 instead of 2.9 ms** since `6aac595`, because of the new settings panel: it is wider, and each card adds a shadow and a background. `6e3c712` still has 2.9 ms, no UI at all 1.95 ms, and the panel collapsed 2.5 ms. A shadow was also drawn where its box hides it. Large boxes now get four quads around that part, which brings it to 4.2 ms with the same look: on the desktop, colours differ by at most 1 of 255. The rest is the price of large translucent layers.

### M14: Embedded — in progress
- [x] **14.1 The UI without the engine:** `zig build ui-library`. How it works: UISystem.md, section 3.
  - **Decided by the owner:** the library has all of `ywmaa_ui/src/ui`, and the replacement for the engine is in `ywmaa_ui/standalone/`.
  - **Tests:** 125 of the UI's tests pass with only the library, and also when built as a 32-bit program (x86, by hand). The engine's own run has 261. The check for missing functions links the library as a shared one, because a static library is never linked. Tried with a call to a function that doesn't exist: the link fails.
  - **`input.h` isn't needed:** only the plugin uses key codes. The pen test in `ui_layout_tests.c` was the engine's and mostly a copy of one in `pen_tests.c`, so it is part of that one now.
  - **Without an operating system** (Cortex-M7 and RV32IMAC, Zig, ReleaseSmall, newlib 4.5's headers): both compile. Two things stopped it: `defines.h` didn't know the platform, which is fixed, and Zig has no C headers for such targets, so `-Dc-headers` names a folder. `build.zig` also tried to set up the engine, and now stops before that. Nothing has run on a board or in an emulator yet.
  - **Size:** the library has 169 KB of code for Cortex-M7 and 225 KB for RISC-V. The largest are `ui_core` (28 KB), `ui_font` with `stb_truetype` (24 KB), `ui_html` and `ui_draw` (15 KB each).
  - **Size of a program:** a window with a label, slider, button and paragraph, linked with ARM's newlib for Cortex-M7, has 113 KB of code, and 163 KB with `ui_draw_build`. At least 42 and 77 KB of that are the UI's own functions. Most of the rest is the C library, with `printf` for floats. Fixed memory is 52 KB, nearly all of it `UI_CONTEXT`. What it allocates while running wasn't measured; that is step 14.2.
  - **Found on the way:** ARM's GCC uses smaller enums than Zig, so the structs didn't match until `-fno-short-enums`.
  - **Checked:** all builds pass. The testbed looks as before on Vulkan, after a rebuild and a swap to WebGPU, and in HTML (Brave). No code of the UI itself changed, and neither did the plugin interface.
- [x] **14.2 Sizes and memory from the caller.** How it works: UISystem.md, "Sizes and memory".
  - **Decided by the owner:** fixed lists when compiling and pools in the config; memory from the engine, a block, or the program's functions; the panel's limit is 64 KB.
  - **Where the memory went** (32-bit, a desktop's sizes, about 11 MB and 15 MB at the peak): draw list 5,568 KB, boxes and ID table 2,224 KB, atlas 1,024 KB and 4,096 KB for a moment to send it as RGBA, frame memory 1,024 KB, text scratch 1,024 KB, paste 128 KB, font tables and glyphs 89 KB, `stb_truetype` 57 KB for a moment, `UI_CONTEXT` 49 KB, of which 32 KB were the keyboard's queue.
  - **The panel now** (label, wrapped paragraph, slider, button at 320x240) takes 57,604 bytes:

    | Part | Bytes |
    | --- | --- |
    | Fonts with a 128x128 atlas | 22,728 |
    | Quads (a list of 32; the panel has 84) | 11,152 |
    | Boxes and frame memory | 10,496 |
    | Text scratch | 8,200 |
    | `UI_CONTEXT` | 4,856 |

  - **Size compared with 14.1:** the library's code went from 169.1 to 172.0 KB for Cortex-M7 and from 224.8 to 228.3 KB for RISC-V; with the small sizes 170.9 and 226.6 KB. The linked panel for Cortex-M7 has 161.2 KB of code instead of 159.0. It needs 59.6 KB of memory with everything in it, instead of 51.6 KB and about 11 MB from `malloc`. It hasn't run on a board or in an emulator.
  - **Found on the way:** `stb_truetype` stopped the program with an assert when it got no memory, and a table without a parent box crashed when the boxes ran out. Both fixed.
  - **Tests:** the panel with 1,000 locked frames, a list of 32 quads against a whole one, memory that stops after each allocation, blocks of every size, every list running out, undo in fixed memory, and the plugin with a block and with functions. Tried with an allocation added on purpose, once through `ui_memory` and once through `yallocate`: the test fails both times.
  - **Checked:** all builds pass. The testbed's UI has the same pixels as before on Vulkan, after a rebuild and a swap to WebGPU, and looks right in HTML (Brave). Building a frame with 300 widgets takes 0.51 ms, about 1% more than before. The plugin interface didn't change.
- [x] **14.3 Bitmap fonts in the program.** How it works: UISystem.md, "Fonts inside the program".
  - **Decided by the owner:** one packed picture in the C file, 4 bits per pixel by default, characters from sets, ranges and text files, a tool in C, and `stb_truetype` left out by the linker.
  - **The panel** (label, slider, button, wrapped paragraph at 320x240, 32-bit) in bytes:

    | | TrueType | Font in the program | The same in Arabic |
    | --- | --- | --- | --- |
    | Fonts | 22,272 | 2,984 | 5,560 |
    | Text scratch | 8,200 | 8,200 | 14,344 |
    | Everything | 57,292 | 37,972 | 46,692 |

    Loading the TrueType font also takes 4,080 bytes for a moment. The Arabic text is longer in bytes, so it needs more scratch.
  - **Flash of the linked panel**, small sizes, in KB of 1,024 bytes:

    | | Code | Font | Together |
    | --- | --- | --- | --- |
    | Cortex-M7, TrueType | 161.4 | 189.6 | 351.1 |
    | Cortex-M7, English and Arabic at 18 pixels | 138.8 | 21.6 | 160.4 |
    | Cortex-M7, only English | 138.8 | 7.9 | 146.7 |
    | RISC-V, TrueType | 202.4 | 189.6 | 392.1 |
    | RISC-V, English and Arabic at 18 pixels | 172.4 | 21.6 | 194.0 |

    Cortex-M7 is linked with ARM's newlib. RISC-V is linked with Zig's C library for Linux (musl), so compare it only with itself. Neither has run on a board or in an emulator.
  - **The library** is as big as after 14.2: 171.6 KB instead of 172.0 for Cortex-M7 and 228.3 for RISC-V; with the small sizes 170.8 instead of 170.9 and 226.8 instead of 226.6. 22 and 29 KB of it are `ui_font_files.c`, which such programs don't get.
  - **Why one picture and not single glyphs:** those would be 7% smaller (16.2 instead of 17.4 KB), but a draw call names a texture and a part of it, so nothing else had to change.
  - **Found on the way:** the memory test cleared its own heap under `printf`, so its 64-bit results were never printed.
  - **Tests:** all 253 glyphs are the same as from the TrueType file in place, size and advance, and their pixels differ by at most half a grey level; kerning; the panel in both languages with locked memory and without file functions; the joined forms that are drawn; missing characters; and the symbols of the linked programs. The programs with a TrueType file are the counter-check: there the test has to find `stb_truetype`.
  - **Checked:** all builds pass. The testbed looks as before on Vulkan, after a rebuild and a swap to WebGPU, and in HTML (Brave). A frame with 300 widgets takes as long as before (0.76 and 0.77 ms in the same test) and has the same number of quads. The plugin interface didn't change.
- [x] **14.4 Software painter.** How it works: UISystem.md, "Without a GPU".
  - **Decided by the owner:** quads packed into a short list, changes found by the UI itself, whole numbers for all effects, RGB565 in both byte orders, RGBA and grey, `send` and `wait` for the display, and a window as well as pictures to look at it.
  - **Compared with the GPU:** the panel at 320x240, drawn by the testbed on Vulkan and WebGPU, differs from the painter's RGBA picture by at most 1 of 255, in English and in Arabic. A picture with shadows, gradients, borders and rotated shapes differs by at most 3. RGB565 differs from RGBA by up to 15 of 255, from its fewer bits and the dithering.
  - **Hovering the button** paints exactly the button, 2,993 of 76,800 pixels.
  - **Memory of the panel** with everything in it, 32-bit, in bytes. 14.3 had a list of 32 quads and nothing that drew them; the painter needs only 8 at a time:

    | | 14.3 | With the painter |
    | --- | --- | --- |
    | Font in the program, English | 37,972 | 32,948 |
    | Font in the program, Arabic | 46,692 | 41,668 |
    | TrueType | 57,292 | 52,268 |

    5,996 bytes of it are the painter's. The font's picture takes 288 more, outside the block. Not counted: the display's buffers, 10,240 bytes for 320x16 pixels in RGB565, or 20,480 for two.
  - **Flash:** the same small panel program, once with a function that takes the quads and once with the painter, in KB of 1,024 bytes with 21.6 KB of font. It is a simpler program than 14.3's, so only the difference can be compared:

    | | Quads only | With the painter | Difference |
    | --- | --- | --- | --- |
    | Cortex-M7 (newlib) | 133.8 | 146.7 | 12.9 |
    | RISC-V (musl) | 143.7 | 160.7 | 17.0 |

  - **Time** on the owner's computer, building the quads included, RGB565:

    | | Everything | Hovering a button | Nothing changed |
    | --- | --- | --- | --- |
    | The panel, English or Arabic | 0.10 ms | 0.018 ms | 0.008 ms |
    | Widgets with a window and its shadow | 0.61 ms | 0.030 ms | 0.008 ms |

    It hasn't run on a board or in an emulator, so these say nothing about a chip yet.
  - **Found on the way:** `ui_fonts_create` failed without a word when the host had no `texture_create`. It logs an error now.
  - **Tests:** pixels against the shader's formulas; strips of many heights, one and two buffers and too little memory against a whole picture; partial against full painting over 1,360 frames of changes; 2,000 random frames; the memory test with the painter, with locked memory and with memory that stops after each allocation; and the symbols of the linked programs. Also run as 32-bit and with address and undefined behaviour sanitizers.
  - **Checked:** all builds pass. The testbed has the same pixels as before on Vulkan, after a rebuild and a swap to WebGPU, except for the measured times it shows, and works in HTML (Brave). Building the quads of 300 widgets takes as long as before (0.03 ms). The plugin interface didn't change.

## The original problem list

| # | Problem | Now |
|---|---|---|
| 1 | WebGPU scissor did nothing | Fixed |
| 2 | Web mouse handlers blocked HTML UI | Fixed: mousedown and wheel are on the canvas |
| 3 | Keyboard events always reached the game | Fixed: keymaps are suspended while the UI has keyboard focus |
| 4 | No text input event | Fixed: `EVENT_CODE_KEY_CHAR`, on Android since M11 |
| 5 | Text draw count used bytes, not glyphs | Fixed in M0 |
| 6 | RTL was only partial | Fixed by `ui_text_layout.c`; the older `ui_text.c` is gone (M10) |
| 7 | Kerning was looked up by glyph index | Fixed: indices are mapped to codepoints |
| 8 | WebGPU vertex binding size too small | Fixed: binds the whole buffer |
| 9 | No instanced drawing in `renderer_renderbuffer_draw` | Still so, by choice: batched quads are enough |
| 10 | Glyph lookup was linear | Fixed for UI text: `ui_text_layout.c` has a glyph table |
| 11 | Vulkan uploads might be slow | Avoided: the box buffer is `RENDERBUFFER_TYPE_VERTEX_DYNAMIC`, with a region per frame in flight |
| 12 | The test build step was commented out | Fixed: `zig build test` |

## What tied the engine to this UI

All of it is gone (M9, M10).

| Coupling | Where | Change |
|---|---|---|
| The UI is always registered | `systems_manager.c` | Register the UI host; it loads the plugins asked for |
| The frame loop calls `ui_system_*` directly | `engine.c` | Call the host |
| `UI_SYSTEM_CONFIG` is in `APPLICATION_CONFIG` | `engine.h` | A list of plugin names, each with its own config pointer |
| The game passes `UI_DRAW_LIST` into the render packet | `render_scene.h`, `testbed_main.c` | The host gives the draw data to the UI view |
| The UI view knows this UI's vertex format and shader | `render_view_ui.c` | Draw neutral `UI_DRAW_DATA` |
| Picking calls `ui_wants_pointer` | `render_view_pick.c` | Call `ui_host_wants_pointer` |
| The old `ui_text` is used by the font system, the engine loop, picking and the HUD | `ui_text.c` | Move its users to UI labels, then remove it. Without this, "no UI" still contains UI code |
| Text layout and drawing use engine font types | `ui_text_layout.c`, `ui_draw.c` | Get fonts through the host's services |

`ui_core`, `ui_layout` and the widgets already need only the engine's basics (memory, logging, strings, math), so most of the UI code can move without changes.

## Compared with Kohi

Read from Kohi's GitHub mirror at `0f24557` (2026-12-17). Kohi's UI (KUI) is already a plugin, loaded by a general plugin system that also loads its renderer and audio.

| | Kohi | This plan |
|---|---|---|
| Loading | By name from the app's config; the game also links the library | The same |
| Widget API | The game calls KUI directly | The same, plus optional common widgets that work with any UI |
| Interface | One generic lifecycle for every kind of plugin | The same lifecycle, plus what a UI needs: input, draw data, GPU release and rebuild |
| Drawing | The plugin has its own renderer and calls the engine's renderer; the game creates it and calls it every frame | The plugin returns neutral draw data, and the engine draws it |
| Input | The plugin registers for engine events itself | The host hands out input by layer, so several UIs can share it |
| Engine independence | KUI includes the renderer, font, shader, texture and asset systems, and `frame_data` in the runtime has a KUI field | Only `UI_HOST_API`, so it can be left out or used on a microcontroller |

Borrowed from Kohi:
- **One plugin loader for everything.** The renderer, UIs and later audio share the same loading, configuration and lifecycle code. `UI_PLUGIN` is what a UI plugin provides on top.
- **Entry points named after the plugin**, such as `ywmaa_ui_create`, instead of `plugin_create` in every library. Web builds link everything into one program, where two functions called `plugin_create` would clash.
- **Optional hooks.** Only create and destroy are required.
- **Each plugin owns its assets.** Shaders and fonts live with the UI plugin, so leaving it out leaves them out too.
