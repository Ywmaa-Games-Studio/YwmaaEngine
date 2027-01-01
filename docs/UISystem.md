# YwmaaEngine UI System: Design

Status (2026-12-25): milestones M0-M13 and M15 are done, see [ui-history.md](ui-history.md). **M14, embedded, is done except for the board (14.5), which is postponed.** Section 10 has what remains.
Sections 1 and 3-9 describe the design. Where the code differs, the text says so.

**After each finished step:** update this file (move the step and its results to the history), commit, and say whether the next step fits in the same session.

## 1. Summary

Build an in-house UI system for the engine, in C, without Clay or any other layout library.

- **Write UI once.** Game and tool code calls an immediate-style API (`ui_button("Play")`) every frame.
- **Retained underneath.** The engine keeps boxes between frames, keyed by hashed ID, so it can track focus, animation and changes.
- **Composition, not inheritance.** There is one `UI_BOX` struct. Widgets are functions that configure boxes.
- **Two backends, chosen per panel:**
  - `RENDERED`: engine layout, then batched quads through Vulkan or WebGPU. Works everywhere, including XR and in-world panels.
  - `HTML`: web builds only. Boxes become real DOM elements and the browser does layout, text, scrolling and text input.

The backends split **before layout**:

```
UI code -> box tree -+- RENDERED: layout -> draw list -> batched quads
                     +- HTML:     diff -> command buffer -> DOM + CSS flexbox
```

Reason: browser text measurement differs from the engine's. Absolutely positioned elements from engine layout would overflow or wrap wrongly.

### Goals

1. The same UI code gives a native panel, a real HTML panel, and an XR panel.
2. Low dependency count, matching the engine's stated goal.
3. Arabic and right-to-left text are supported from the start.
4. An idle HTML panel does no DOM work.
5. The UI is optional and replaceable, like the renderer: a build can have no UI, this one, another one such as Dear ImGui, or several at once (section 9).

### Non-goals for now

- Pixel-identical output between backends. Close is enough.
- A visual UI editor, a CSS parser, or rich text.
- HTML in immersive WebXR. Normal DOM isn't shown there, so use `RENDERED`.

## 2. Current state

### In place

This UI is the library `ywmaa_ui`. Its files are in `ywmaa_ui/src/ui/`, and are still included as `<ui/...>`.

| What | Where |
|---|---|
| Box pool, IDs, hit-testing, focus, popups, drag and drop | `ui_core.{h,c}` |
| Flexbox-subset layout | `ui_layout.{h,c}` |
| Widgets and theme; menus, tables, windows | `ui_widgets.{h,c}`; `ui_menu.c`, `ui_table.c`, `ui_window.c`, `ui_controls.c` |
| Text shaping, bidi, wrapping; editing | `ui_text_layout.{h,c}`; `ui_text_edit.{h,c}`, `ui_text_input.c`, `ui_text_history.{h,c}` |
| The inspector for developers | `ui_inspector.{h,c}` |
| Choosing files, and the dialog made of it | `ui_file_picker.{h,c}`, `ywmaa_ui_file_dialog.{h,c}` |
| Custom painting, docking, node graph, colour picker | `ui_paint`, `ui_dock`, `ui_graph`, `ui_color_picker` |
| RENDERED: one batched vertex stream per frame | `ui_draw.{h,c}`, `uibox_shader.wgsl` |
| HTML: diff, command buffer, DOM | `ui_html.{h,c}`, `web/ui_dom.js` |
| Fonts: sizes, glyphs, fallback, fonts inside the program | `ui_font.{h,c}`, `ui_font_data.h` |
| Font files: TrueType, `.fnt`, distance fields, atlas pages | `ui_font_files.c` |
| A font as a C file: `zig build ui-font` | `ywmaa_ui/tools/ui_font_tool.c` |
| Without a GPU: painting into a small buffer, pixel formats | `ui_paint_software.{h,c}`, `ui_pixels_*.c` |
| A window that shows it: `zig build ui-window` | `ywmaa_ui/tools/ui_window.c` |
| The plugin: lifecycle, input, config | `ywmaa_ui/src/ywmaa_ui_plugin_main.{h,c}` |
| UI host, plugin interface, common widgets | `engine/src/ui/ui_host.{h,c}`, `ui_plugin.h`, `gui.{h,c}` |
| Panels in the world | `engine/src/ui/ui_world_panel.{h,c}`, `render_view_ui_panels.{h,c}`, `uipanel_shader.wgsl` |
| Other windows of the system | `engine/src/ui/ui_host_window.{h,c}`, the engine's side in `systems/ui_host_system.c` |
| Drawing any UI's geometry, on the screen or to a picture | `engine/src/renderer/render_ui_draw.{h,c}` |
| Dear ImGui plugin | `imgui_ui/` |
| Texts in several languages (in the engine, and in the UI's library) | `engine/src/core/language*.{h,c}`, `assets/languages/`, `engine/tools/language_tool.c` |
| Unit tests | `test/src/ui/` |
| Picture tests: the screens; drawing them; comparing them | `test/ui_pictures/screens.c`; `painter.{h,c}`; `main.zig` |
| Picture tests of the editor | `test/editor_pictures/screens.c` |

## 3. Architecture

### Files

```
engine/src/ui/          always in the engine
  ui_plugin.h         what a UI plugin provides, and what the host offers it
  ui_host.{h,c}       runs the plugins in layers, hands out input
  ui_gamepad.{h,c}    gamepad buttons to navigation events
  gui.{h,c}           common widgets, built by any plugin
  ui_world_panel.{h,c} panels in the 3D world
engine/src/platform/platform_access.{h,c} nodes for screen readers to Windows and Linux, through AccessKit
engine/thirdparty/accesskit/  the library, cut down to what we call; its README.md says how to update it
engine/src/systems/ui_host_system.{h,c}   connects the host to the engine
imgui_ui/               Dear ImGui as a plugin, with cimgui in thirdparty/
ywmaa_ui/src/ywmaa_ui_plugin_main.{h,c}   this UI as a plugin
ywmaa_ui/src/ui/
  ui_types.h          UI_BOX, sizes, styles, events
  ui_core.{h,c}       IDs, box pool, tree building, pruning, interaction
  ui_layout.{h,c}     flexbox-subset layout; no renderer or platform includes
  ui_widgets.{h,c}    ui_button, ui_label, ui_checkbox, ...
  ui_text_layout.{h,c} shaping, measuring, line breaking
  ui_text_edit.{h,c}  UTF-8 editing, selection, word movement
  ui_paint.{h,c}      backend-independent 2D paint command list (UI_ROLE_CUSTOM)
  ui_dock.{h,c}       binary split docking tree, resizable splitters, tabs, serialization
  ui_graph.{h,c}      pan/zoom node graph, off-screen culling, bezier wires
  ui_color_picker.{h,c} RGB/HSV picker, inline or in a window
  ui_file_picker.{h,c} choosing files or a folder; where they come from is a UI_FILE_SOURCE
  ui_inspector.{h,c}  the inspector for developers; left out by the linker if not used
  ui_memory.{h,c}     where the memory comes from: the engine, a block, or functions
  ui_capacities.h     how long every fixed list is; ui_capacities_small.h is for microcontrollers
  ui_font.{h,c}       families, sizes, glyphs and fallback, through UI_HOST_API
  ui_font_data.h      a font inside the program, written by ui_font_tool.c
  ui_font_files.c     TrueType and .fnt files, and their atlas; left out by the linker if not used
  ui_access.{h,c}     names, and the list of nodes for screen readers on the desktop
  ui_common.{h,c}     fills the common widgets table with ui_* widgets
  ui_draw.{h,c}       box tree -> batched quads (RENDERED)
  ui_paint_software.{h,c} quads -> pixels without a GPU, only what changed; left out by the linker if not used
  ui_pixels_*.c       how the pixels are written: RGB565, RGBA, grey
  ui_html.{h,c}       diff -> command buffer (HTML, YPLATFORM_WEB only)
ywmaa_ui/standalone/  what the UI needs from the engine, for programs without it
ywmaa_ui/tools/       ui_font_tool.c, which writes a font as a C file, and ui_window.c, which shows a panel without a GPU
web/ui_dom.js         reads the command buffer, owns DOM nodes
```

Follow the naming rules in `Readme.MD`: `STRUCT_NAMES`, `E_ENUM_NAMES`, `snake_case` functions, `YAPI` on public functions, and `//START` / `//END` blocks. Only the UI host is registered in `systems_manager`.

### Without the engine

`zig build ui-library` makes `libywmaa_ui_standalone.a`: everything in `ywmaa_ui/src/ui`, plus `ywmaa_ui/standalone/ui_standalone.c` in place of the engine. The plugin (`ywmaa_ui_plugin_main.c`) isn't in it.

- **What the UI needs from the engine** is 17 functions: logging, memory, strings, `ysin`, `ycos`, `ysqrt`, `yabs` and the linear allocator. The headers are the engine's own. If the UI needs another function, `zig build test` fails until it is in `ui_standalone.c` too, so add one only if it's worth it.
- **From the C library** it needs `malloc` (unless the program gives it memory, see below), `printf` with floats, and a few functions for strings and math. `ui_dock.c` also uses `sscanf`.
- **Program size:** a program only contains the files it uses, so docking or the HTML backend cost nothing until they are called.
- **Tests:** `zig build test` runs the UI's tests twice, with the engine and with this library (`test/ui_standalone/main.c`). Only with the engine: `ui_host_tests.c`, `ui_gui_tests.c` and the gamepad parts of `ui_nav_tests.c`, which test the engine's side, and `ui_browser_page_tests.c`, because two programs would write the same page. Leave out other engine parts of a test with `#ifndef YUI_STANDALONE`.
- **Log:** it goes to `printf`, or to the function given to `ui_standalone_log_set` (`ui_standalone.h`), such as one that writes to a serial port.
- **Microcontrollers:** Zig has no C library for them, so give the folder with its headers, such as newlib's:

```sh
zig build ui-library -Dtarget=thumb-freestanding-eabihf -Dcpu=cortex_m7 -Doptimize=ReleaseSmall -Dc-headers=<folder>
```

- **ARM's GCC makes enums smaller than Zig does.** A program built with `arm-none-eabi-gcc` needs `-fno-short-enums`, or its structs don't match the library's. The linker only warns about it, but `ui_context_create` notices it and fails.

### Sizes and memory
A desktop's sizes take about 11 MB on a 32-bit chip. The settings panel of the tests runs in 51.0 KB with a TrueType font and in 32.2 KB with one inside the program, drawn by the software painter, without an allocation after its start. The display's buffers come on top.

**Lists of fixed length** are set when compiling, in `ui_capacities.h`. A small program uses `ui_capacities_small.h` or its own copy of it, with another `UI_CAPACITIES_NAME`. Library and program need the same header, or they don't link:

```sh
zig build ui-library -Dui-capacities=ui/ui_capacities_small.h
<compiler> -DUI_CAPACITIES='"ui/ui_capacities_small.h"' ...
```

**Everything else** is in the configs, where 0 is the desktop's value:

| Config | Sizes |
| --- | --- |
| `UI_CONFIG` | boxes, texts of a frame, paste, undo |
| `UI_FONTS_CONFIG` | atlas page and how many, kerning pairs, glyphs per size |
| `ui_draw_list_create_in` | quads |
| `UI_SOFTWARE_CONFIG` | quads, what is drawn, what is compared |
| `ui_memory_arena_create` | scratch for laying out one text, about 85 bytes per byte of text, and Arabic letters have two |
| `UI_SYSTEM_CONFIG` | all of them, for the plugin |

**The memory** comes from one of three places, chosen in `UI_MEMORY_CONFIG`: the engine (or `malloc` without it), one block, or the program's functions. `ui_memory.h` has an example. `used` and `peak` say how much it is, so make the block generous first and then as big as `peak`.

- **No allocation after the start:** build the screens once, call `ui_text_box_prepare` for the letters that come later, then `ui_memory_lock`. From then on every allocation fails and is logged. The plugin needs memory for a moment to send new glyphs to the GPU, so lock it only if no new letters come.
- **When memory runs out,** the UI logs it (the 1st, 2nd, 4th, 8th time and so on) and leaves out what has no room: a box, a glyph, a text, or undo. It must never crash. The test stops the memory after each allocation in turn, so new code has to check every pointer it gets.
- **Drawing in parts:** with `UI_DRAW_LIST.flush` a list of 32 quads draws any UI. Each part comes in order.
- **The atlas without a copy:** `UI_FONTS_CONFIG.alpha_textures` gives one byte per pixel instead of RGBA, and the pixels stay where they are.
- **Still from the engine in the plugin:** `UI_CONTEXT` itself, the nodes for screen readers, and HTML.
- **TrueType files** (190 KB for the test's font) can stay in flash, but `stb_truetype` takes about 4 KB for a moment for each glyph, and the atlas stays in RAM. A font inside the program needs neither, see below. `engine/src/vendor/stb_truetype.h` has small changes for this, marked "YwmaaEngine": keep them when updating it.
- **Test:** `test/ui_standalone/memory.c`, as a 64-bit and a 32-bit program, each with a TrueType file and with a font inside the program. `zig build test-ui` runs only the tests without the engine. It replaces `malloc` to see every call, and fails above 64 KB on 32-bit. x86 needs `-malign-double` so that its structs are as big as those of ARM and RISC-V.

### Fonts inside the program
For devices without files: a font at one size as a C file, whose picture can stay in flash.

```sh
zig build ui-font -- assets/fonts/NotoSansArabic-Regular.ttf --size 18 --characters latin,arabic --name my_font -o my_font.c
```

```c
extern const UI_FONT_DATA my_font;  // compile my_font.c with the include folders engine/src and ywmaa_ui/src
ui_fonts_data_family_add(fonts, (const UI_FONT_DATA*[]){&my_font}, 1);
```

- **It looks as from the file:** the tool draws, measures and shapes with the UI itself. Only the pixels are coarser, with 16 levels. `--bits` chooses 1, 2, 4 (the default) or 8 bits per pixel.
- **Size at 18 pixels, 4 bits:** 22 KB for English and Arabic (252 characters), 8 KB for English.
- **Characters:** `--characters` takes sets (`latin`, `latin1`, `arabic`), characters and ranges, and adds all joined forms of Arabic letters. `--text <file>` adds what a text needs, only in the forms it needs. The space, "…" and a sign for missing characters are always there. Widgets also draw `v ^ < > x *` and similar signs when there is no icon font, so include `latin` if you use them.
- **Several fonts in one:** more font files give what the first lacks. A `.fnt` works too.
- **Several sizes:** give them all to `ui_fonts_data_family_add`. A text gets the nearest one, or two, three... times a smaller one, with square pixels. Large digits for a clock can be a font of their own.
- **The picture:** `UI_FONTS_CONFIG.data_texture_create` gets the `UI_FONT_DATA`, and what it returns comes back as the texture of the glyphs. `ui_font_data_pixel` reads a pixel. Without that function, `texture_create` gets an unpacked copy.
- **Missing characters** are drawn as the font's own sign, usually a box, also when the memory is locked. Each is logged once, up to 8.
- **Memory:** about 75 bytes for each character a program shows. `ui_text_box_prepare` gets them before `ui_memory_lock`. Give it whole texts, because letters by themselves aren't joined, and one at a time, because of the scratch memory.
- **No `stb_truetype`:** only `ui_fonts_family_add` and `ui_fonts_fallback_add` lead to `ui_font_files.c`, through a table of functions. A program that doesn't call them doesn't contain it. Never call into that file from another one directly: `zig build test` reads the symbols of the linked program and fails.
- **License:** a font in a program is a copy of that font. The tool puts the copyright and license named in the TTF into `UI_FONT_DATA.license`, and warns if there is none or if the font forbids it. That names the license but isn't its text: the SIL Open Font License of Noto and others wants its text and the copyright shipped with the product. A font with a "Reserved Font Name" must not be called by that name once it is changed.
- **Not covered:** the plugin has no config for such fonts, and colour fonts (`keeps_colors`) don't work. A GPU that draws a small font two times bigger blurs it and mixes in neighbouring glyphs.

### Core data

This is the original sketch. The current definitions are in `ui_types.h`.

```c
typedef u64 UI_ID;

typedef enum E_UI_ROLE {        // meaning: drives the HTML tag and accessibility
    UI_ROLE_NONE,               // <div>
    UI_ROLE_TEXT,               // <span>
    UI_ROLE_BUTTON,             // <button>
    UI_ROLE_CHECKBOX,           // <input type="checkbox">
    UI_ROLE_SLIDER,             // <input type="range">
    UI_ROLE_TEXT_INPUT,         // <input type="text">
    UI_ROLE_IMAGE,              // <img>
    UI_ROLE_CUSTOM,             // <canvas>, painted from a UI_PAINT list
    UI_ROLE_VIEWPORT            // transparent hole showing the engine canvas
} E_UI_ROLE;

typedef enum E_UI_BOX_FLAGS {   // behaviour and drawing
    UI_BOX_FLAG_CLICKABLE  = 0x01,
    UI_BOX_FLAG_FOCUSABLE  = 0x02,
    UI_BOX_FLAG_SCROLL_X   = 0x04,
    UI_BOX_FLAG_SCROLL_Y   = 0x08,
    UI_BOX_FLAG_CLIP       = 0x10,
    UI_BOX_FLAG_FLOATING   = 0x20,
    UI_BOX_FLAG_DISABLED   = 0x40
} E_UI_BOX_FLAGS;

typedef enum E_UI_SIZE_KIND { UI_SIZE_FIXED, UI_SIZE_FIT, UI_SIZE_GROW } E_UI_SIZE_KIND;

typedef struct UI_SIZE { E_UI_SIZE_KIND kind; f32 value; f32 min; f32 max; } UI_SIZE;

typedef struct UI_BOX {
    UI_ID id;
    u32 parent, first_child, last_child, next_sibling;  // pool indices
    u64 last_frame_touched;

    E_UI_ROLE role;
    u32 flags;
    UI_SIZE size[2];            // x, y
    UI_LAYOUT layout;           // axis, gap, padding, main/cross alignment, direction
    UI_STYLE style;             // colours, border, radius, shadow, font, text align
    const char* text;           // frame allocator; valid this frame only

    // Retained between frames
    f32 rect[4];                // from the last completed layout
    f32 scroll[2];
    f32 hot_t, active_t;        // animation 0..1
    u64 property_hash;          // used by the HTML diff
} UI_BOX;
```

Rules:

- Boxes live in one fixed-capacity pool and refer to each other by index. Use a hashtable from `UI_ID` to index.
- Strings and temporary data come from the frame allocator. Copy anything that must outlive the frame.
- Boxes not touched in a frame are removed at the end of it.
- `float_offset` is relative to the parent box, not the window, unless `float_anchor` says otherwise (section 4). Anything placed from the pointer's position must not use it directly from inside a panel.
- `ui_overlay_begin` / `ui_overlay_end` make a box in window coordinates that is drawn last, isn't clipped by any ancestor, and is ignored by the pointer. Tooltips use it. It is RENDERED-only: HTML panels use the browser's own tooltip.

### IDs

- An ID is the hash of the parent's ID plus the widget's label or explicit key.
- `"Delete##row"` shows `Delete`, and hashes the whole string.
- **A text that can change**, such as a translated one, needs a key of its own: `ui_button_key("delete", text)`. Every widget that shows its label has such a `_key` function, and all of `gui_*`; windows have `UI_WINDOW_CONFIG.key`. `ui_slider`, `ui_text_input` and `ui_dropdown` don't show their label, so it already is a key. The key `"delete"` gives the same ID as the label `"delete"`. Items of tabs and dropdowns don't need one: they go by their place in the list.
- In loops, use `ui_push_id_u64(item_id)` / `ui_pop_id()`. Use a stable item ID, not the loop index, or state will jump when rows move.
- A duplicate ID in one frame is an error, logged with the label.

### API sketch

```c
ui_panel_begin("settings", &(UI_PANEL_CONFIG){ .backend = UI_BACKEND_AUTO });
    ui_column_begin(&(UI_LAYOUT){ .gap = 8, .padding = 16 });
        ui_label("Volume");
        ui_slider("##volume", &settings->volume, 0.0f, 1.0f);
        if (ui_button("Apply")) {
            settings_apply(settings);
        }
    ui_column_end();
ui_panel_end();
```

`UI_BACKEND_AUTO` means HTML for screen panels on web, and RENDERED everywhere else. XR and in-world panels must always be RENDERED.

### Frame order

1. `ui_host_system_update` calls each UI's `frame_begin`: read input and queued DOM events, then hit-test against **last frame's** rectangles.
2. Application code builds the UI, from the game's `update` or a `LAYER` update.
3. `ui_host_system_end_frame` calls each UI's `frame_end`: prune old boxes, run layout for RENDERED panels, and diff and flush HTML panels.
4. The UI view draws the result.

Step 3 must run after the game's `update` and before its `render`, so call it from `render_loop` in `engine.c`. `input_update` already runs at the end of the frame, which fits.

Games and tools ask `ui_host_wants_pointer()` and `ui_host_wants_keyboard()` to ignore input that a UI has used.

### Without a GPU
`ui_paint_software.h` draws the UI into a small buffer, some rows at a time, and sends only what changed. It is for microcontrollers with a display, and for pictures. The header has an example.

```sh
zig build ui-window    # the settings panel in a window: L language, O outlines what is painted, S size, Q quits
```

- **A frame:** `ui_draw_build` gives a few quads at a time, which are packed into commands of 12 bytes per glyph and about 50 per box. Each box and line of text is a part with a hash and a rectangle. Parts that differ from the last frame give up to 8 areas, and each area is painted in strips and sent.
- **Changes are found without the widgets' help**, also moved, removed and restacked boxes. Call `ui_software_invalidate` only for what the UI can't know: new pixels in an image, or a display that was off. Changed areas grow to rectangles, so a small change under a shadow paints a little more.
- **The display:** `send` gets a rectangle and its pixels without gaps. With `wait` and a second buffer, one strip is painted while DMA sends the other. `area_alignment` is for displays that only take even positions.
- **The buffer** needs at least one row. 320x16 pixels in RGB565 are 10 KB. More rows mean fewer passes over the commands, never other pixels.
- **Pixels:** `ui_pixels_rgb565`, `ui_pixels_rgb565_swapped` (high byte first, for most SPI displays), `ui_pixels_rgba` and `ui_pixels_grey`. For black and white, paint grey and turn each strip into bits with `ui_pixels_grey_to_bits`. Another format is one more `UI_PIXEL_FORMAT`.
- **It looks like the GPU:** the formulas are those of `uibox_shader.wgsl`, so change both together. In RGB565, gradients, shadows and photos are dithered. Everything per pixel uses whole numbers, only the setup of a box uses floats.
- **Textures** are `UI_PICTURE`s, which may stay in flash. The host given to `ui_fonts_create` needs `ui_software_texture_*`, also for fonts inside the program, and `alpha_textures` has to be set.
- **Too little `command_memory`** isn't an error: the UI is drawn again for halves of the area, through `UI_DRAW_CONFIG.clip`, which is only slower: `UI_SOFTWARE_STATS.build_count` is above 1 then. Only if a single place still has too much on top of each other is something left out, and logged. With more boxes and lines than `parts`, everything is painted in each frame, which is logged too.
- **What costs time** is large shadows. A theme without them helps on slow chips.
- **The plugin's `UI_DRAW_DATA`** is drawn by `ui_software_draw_data`, but not Dear ImGui's triangles.
- **Test:** `test/ui_standalone/paint.c`, part of `zig build test-ui`, compares pixels with the shader's formulas, strips of all heights with a whole picture, and partial with full painting. `--pictures <folder>` writes what it draws, `--time` measures.

## 4. Layout: a strict subset of flexbox

Every feature must work in both backends. **Don't add a native layout feature that has no direct CSS equivalent.**

| Engine | CSS |
|---|---|
| Row / column | `display:flex; flex-direction:row` / `column` |
| `FIXED(n)`, main axis | `flex: 0 0 auto; width: <n>px` (or `height`) |
| `FIT`, main axis | `flex: 0 0 auto` |
| `GROW(w)`, main axis | `flex: <w> 1 0; min-width:0` (or `min-height:0`) |
| `GROW`, cross axis | `align-self: stretch`; with a min or max width, `width: 100%` |
| `FIT`, cross axis | the parent's `align-items`, with `max-width: 100%` (or `max-height`) |
| Wrapping row (`UI_LAYOUT.wrap`) | `flex-wrap: wrap; align-content: flex-start`, `line_gap` is `row-gap` |
| Grid (`UI_BOX.columns`) | `display: grid; grid-template-columns: ...; grid-auto-rows: max-content; place-content: start` |
| Grid columns `FIXED(n)`, `FIT`, `GROW(w)` with a min | `<n>px`, `max-content`, `minmax(<min>px, <w>fr)` |
| `columns_repeat` | `repeat(auto-fill, ...)` around the columns |
| `column_span` | `grid-column: span <n>`, or `1 / -1` for `UI_COLUMN_SPAN_ALL` |
| Child of a grid, `GROW` or `FIT` | `width: 100%`, or `max-width: 100%` |
| Gap, padding, min/max | the same properties |
| Floating in its parent | `position:absolute`, with `left`, `right`, `top` and `bottom` |
| ... in the middle | the same distance on both sides, and `margin: auto` |
| ... at `UI_FLOAT_START` or `UI_FLOAT_END` | `inset-inline-start` or `inset-inline-end` |
| Floating with another anchor | `position:fixed` in the browser's top layer, placed by `web/ui_dom.js` |
| Right-to-left | `direction: rtl`, which also reverses rows |
| `UI_STYLE.shadow`, `ui_box_gradient_set` (no layout) | `box-shadow`, `linear-gradient` |
| `ui_box_opacity_set` (no layout) | `opacity` |

All boxes use `box-sizing: border-box`, and borders take up layout space.

Behaviour to match:

- `FIT` on the main axis doesn't shrink. Text that should wrap inside a row must use `GROW`.
- `FIT` on the cross axis is its natural size, limited to the available space, unless the parent scrolls or wraps.
- `GROW` children share what remains after fixed and fit children and gaps, by weight, respecting min and max. The result is never below zero. Padding and borders come first, so with different padding, equal weights give different widths, as in CSS.
- A `GROW` child that stops at its max width follows the parent's `cross_align`, so a page can be centred. One that stops at its max height stays at the top.
- **Wrapping rows** (`row->layout.wrap = true`): lines break before anything grows, so a `GROW` child counts with its min width, or only its padding. Give it a min. Each line shares its own space, and is as high as its highest child. Lines stay at the top of a higher row. Columns don't wrap.
- **Grids** (`ui_grid_begin`, or `ui_box_columns_set` on any box): children fill the columns row by row, and a child that doesn't fit in the rest of a row starts the next one. `axis` doesn't matter.
  - A `FIT` column is as wide as its widest child. `GROW` columns share the rest by weight, but not less than their min. Columns have no max, and only `GROW` ones a min. A child over several columns widens the `FIT` ones, unless there is a `GROW` column among them.
  - In its cell, a `GROW` child is as wide as its columns, and a `FIT` one at most that wide. `main_align` and `cross_align` place smaller children. Rows are as high as their highest child, `line_gap` apart, and stay at the top.
  - `layout.columns_repeat` repeats the list as often as it fits, at least once. Every column has to be `FIXED`, or `GROW` with a min of at least 1, and the grid may not be `FIT` wide. Otherwise the list is used once. Empty columns at the end keep their place.
  - A span is limited to the columns listed, not to those after repeating, because CSS can't know that number. `UI_COLUMN_SPAN_ALL` always takes the whole row.
  - Limits: 16 columns in the list. The engine stops at 64 after repeating, the browser doesn't.
- **Floating boxes** (`UI_BOX_FLAG_FLOATING`): `float_anchor` says what the box is placed in, `float_x` and `float_y` at which side of it, or in the middle.
  - `UI_FLOAT_PARENT` is the space inside the parent's border, also over its padding. The box scrolls and is clipped with the parent. `UI_FLOAT_WINDOW` is the whole window: nothing clips the box, and it is kept inside. `BELOW` and `BESIDE` are for menus, and don't use the sides.
  - `float_offset` is the distance inwards from the side, like CSS's `right: 10px`. A negative one sticks out: a badge at a button's corner has `UI_FLOAT_RIGHT`, `UI_FLOAT_TOP` and -7, -7. From the middle it goes right and down.
  - **Right to left:** `LEFT` and `RIGHT` stay left and right, as in CSS and like `padding`, so the offsets of older code mean the same in every language. Use `UI_FLOAT_START` and `UI_FLOAT_END` for what should change sides. They follow the direction of the floating box, which is its parent's unless it sets one.
  - A `FIT` box is as big as its content, also when the parent is smaller. A `GROW` box is as big as the parent without its padding. For a dialog use `GROW` with a max, so it shrinks with the window.
  - A dialog is best a window with `UI_WINDOW_CONFIG.is_centered`. A box with `UI_FLOAT_WINDOW` is above all windows and modals in HTML, but drawn with the box it is in by the engine.
  - A button can't hold a badge itself, because an HTML button with text has no children. Put both in a box, and give the badge `UI_BOX_FLAG_PASS_THROUGH`, so that a press on it reaches the button.
- `GROW` inside a `FIT` parent on the main axis is ambiguous. It is treated as `FIT` in **both** backends, and the engine logs a debug warning.

Native passes:

1. Fit widths, bottom-up.
2. Grow widths, top-down.
3. Wrap text at the final widths.
4. Fit heights, bottom-up.
5. Grow heights, top-down.
6. Positions, top-down, including scroll offset and RTL mirroring.

`ui_layout.c` takes text measurement as a function pointer, so tests can run it without a GPU or fonts.

## 5. RENDERED backend

- Produce one draw list per frame, in tree order, with floating boxes last. What floats in a floating box is drawn with it, so the next one covers all of it, as in a browser.
- Start with **batched quads in one dynamic vertex/index buffer**. This works with the existing `renderer_renderbuffer_draw`. Add instancing later, only if profiling justifies changing both renderers.
- Break a batch only when the texture or scissor rectangle changes.
- Use one shader for solid boxes, rounded corners, borders, shadows, images and glyphs. Compute box edges with a rounded-rectangle distance function in the fragment shader.
- Add a new shader, such as `shader.builtin.uibox`, rather than changing `shader.builtin.ui`, which the debug console uses.
- Write it once in WGSL. Both renderers use the same file: WebGPU loads it directly and Vulkan converts it to SPIR-V with naga at runtime. Use the `WEBGPU` and `VULKAN` preprocessor names where the two must differ.
- Don't create GPU geometries, materials or buffers per box or per frame.
- Give each frame in flight its own region of the dynamic buffer, so the CPU never overwrites data the GPU is reading.

### Shadows and gradients

`UI_STYLE.shadow` is CSS's `box-shadow`, and `ui_box_gradient_set` a `linear-gradient` of two colours as background. Both are looks only: they take no space and get no input.

- **Shadow:** one more quad in the same draw call, or four around the hidden part under a large box. The blur is a Gaussian with half of `blur` as its standard deviation, as in CSS. The parents clip it like the box, but the box's own `CLIP` doesn't.
- **Not under the box:** a translucent box doesn't show its own shadow through it, as in CSS.
- **Order:** a shadow falls on everything drawn before its box, so a window's falls on the windows behind it.
- **Large layers cost time on phones:** a panel over most of the screen, with cards on it, takes about 2 ms of GPU time on the Mali-G610. Each layer that covers the screen adds to it, also a translucent one or one that is hidden by the next.
- **Theme:** `window_shadow` for windows and modals, `popup_shadow` for menus, dropdowns, tooltips and toasts. Panels have none.
- **Gradient:** covers the box with its border, and colours are mixed with their alpha multiplied in, so a gradient to nothing doesn't turn grey. `RIGHT` stays right in right-to-left layouts, as in CSS.
- **Gradient on a button:** the theme's hover and press colours are for one colour, so a gradient replaces them: both its colours get 1.25 times brighter under the pointer and 0.85 times when pressed. HTML does the same with a CSS filter, which also changes the text, border and shadow. Call `ui_box_gradient_set` after `ui_button`, every frame.
- **Borders** are drawn over the background, so it shows through a translucent one, as in CSS.
- **Without either:** checkboxes and sliders, which use their colours for their parts. Images have shadows, but no gradient.
- **Panels in the world:** shadows end at the edge of the panel's picture.

### Themes and opacity for a part

What is built between `ui_theme_push` and `ui_theme_pop` has the pushed theme. `ui_box_opacity_set` fades a box with everything in it.

- **Only here and now:** a push belongs to one UI instance and one frame. A push without a pop is reported at the end of the frame, and the next frame starts without it.
- **`ui_theme_set`** changes the program's theme for all instances, also when it is called inside a push. What is built inside the push keeps the pushed theme.
- **`ui_theme_follow_system`** sets it to a light or a dark theme, as the user chose for the desktop, and turns on `ui_motion_reduce_set` if the user wants less motion. Animations of your own ask `ui_motion_is_reduced`; `ui_box_animate` knows it.
- **Pointers from `ui_theme_get`** stay valid through pushes and pops. One to a pushed theme is valid until the end of the frame, because it is a copy in frame memory. The same theme pushed again is not copied again.
- **Each box keeps the theme it was made with** (`UI_BOX.theme`): its focus ring, scrollbars and the speed of its transitions come from there.
- **Popups:** menus and dropdowns have the theme they are built in, and a tooltip that of its widget. A toast has the theme that was current at `ui_toast`, and a drag preview that of the box being dragged. In HTML, tooltips are the browser's own and have no theme.
- **HTML:** an element whose theme differs from its parent's gets its own CSS variables, once. What is in it inherits them, also popups in the browser's top layer.
- **Opacity in the engine** multiplies the alpha of every color, so it costs no draw calls, passes or memory. Where boxes overlap, the lower one shows through: at 50%, a dropdown in a light panel over a dark background gets lighter than the panel instead of darker. Browsers fade the finished picture. Use it for short fades and for parts that are dimmed. For a panel that is always translucent, give it a translucent background instead.
- **Popups fade with the box** they are opened from, in both backends.
- **Input:** a faded box still takes it, also at opacity 0.

### Density: Compact and Touch

How large everything is, apart from how it looks. `ui_theme_density_set` writes the sizes of a density into a theme and leaves its colors, corners, borders and shadows:

```c
UI_THEME theme = ui_theme_default_dark();
ui_theme_density_set(&theme, UI_DENSITY_TOUCH);
ui_theme_set(&theme);  // or ui_theme_push for a part
```

| `UI_THEME` | None | Compact | Touch | For |
|---|---|---|---|---|
| `font_size` | 18 | 13 | 16 | text |
| `font_size_small` | 0 | 11 | 14 | shortcuts, tooltips, titles of tables |
| `font_size_heading` | 0 | 16 | 20 | `ui_heading`, titles of dialogs |
| `control_height` | 0 | 24 | 44 | the least height of what can be pressed: buttons, checkboxes, switches, sliders, text fields, tabs, and rows of menus, dropdowns, tables and trees |
| `control_padding` | 0 | 8, 1 | 16, 8 | left and right, above and below the text in them |
| `icon_size` | 0 | 16 | 24 | icons, checkboxes, radio buttons, switches, thumbs of sliders |
| `icon_button_size` | 0 | 24 | 44 | buttons with only an icon, docking tabs |
| `indent` | 0 | 16 | 24 | inside a tree item or a section |
| `padding` | 12 | 8 | 16 | in panels and windows |
| `gap`, `gap_small` | 8, 0 | 6, 4 | 12, 8 | between widgets; between an icon and its text |
| `handle_size` | 0 | 6 | 24 | the area that takes hold of splitters and edges |

- **0** means that each widget has a size of its own, as before there were densities. A program that chooses nothing looks as it did. Single sizes can be changed after `ui_theme_density_set`; the testbed sets only `control_height` to 44.
- **The program chooses.** The UI never changes the density, also not when a finger touches the screen: what is pressed would jump away under it.
- **Several at once:** two windows, or a panel in the world and one on the screen, can have different ones, through `ui_theme_push`.
- **At least 44 units high in Touch** is everything that is pressed, with two exceptions: edges that are dragged (splitters, columns, windows) catch 24 units and look thin, and links in a text are as high as their line. `touch_sizes_check` in `test/ui_pictures/painter.c` fails if a widget is lower.
- **Widgets of your own** take their sizes from `ui_theme_get()` instead of numbers, and work without a density if 0 has a replacement.
- **The editor** has its own theme and density (View > Density: Automatic, Compact, Touch), also inside a game, which keeps its own. Automatic asks `platform_touch_is_main()` once: Touch on phones, tablets and headsets, and in browsers whose main pointer is a finger. Another program can do the same. The editor's panes in a program of its own ([edit_context.h](../editor_lib/src/edit_context.h)) take that program's theme, and the sizes of Compact if it has no density.
- **What stays the same in both:** scrollbars are 8 wide, because fingers scroll the content. The node graph has its own sizes, because it zooms.
- **HTML** has the same sizes, with one difference: the browser draws the thumb of a slider in its own size. What takes the press is 44 high there too.
- **To see both:** the Density window in the testbed (Settings > General > Windows) shows them beside each other, and changes the whole program.

**Chosen rows and buttons:** `theme.selected` is their background. With an alpha of 0, as in the default themes, it is made from `accent`. In the same way `number`, `choice`, `section`, `checkbox_on` and `item_hot` give number fields, dropdowns, headings, checked boxes and the row under the pointer a color of their own; with an alpha of 0 they look like the rest.

### Small screens and fingers

- **Least height:** see `control_height` above.
- **Windows stay on the screen:** a window is shown no wider than the screen and not beside it. Its top stays high enough that some of its content is visible. `UI_WINDOW_CONFIG.position` and `size` keep the program's values until the user drags or resizes, so the window goes back to its place when the screen gets bigger. Dragging starts where it is shown.
- **`ui_file_picker`** fills its parent, with files from a `UI_FILE_SOURCE`: `io/folder_view.h` for those of the disk. To only ask for a file, use `platform_file_dialog_open`, which prefers the system's dialog. On web and Android it always opens the system's one, and gives `picked://` addresses that `io/filesystem.h` opens.
- **`ui_modal_begin`** makes a dialog of at most 380 units. It gets narrower with the screen, and scrolls when it is too high.
- **`ui_tabs`** and the rows of `gui_*` wrap. A row of `ui_row_begin` only does with `layout.wrap`.
- **Scrollbars** are at the left in right-to-left layouts, as in browsers. Set the direction on a parent of the scroll box: the widgets leave room on the side that is right when they are built.
- **Browsers' own controls:** `--ui-color-scheme` follows the theme's text color, so empty checkboxes and slider tracks are dark in a dark theme.

#### Vibration

What a finger did is answered once, never a mouse, pen, gamepad or XR ray (`ui_haptic`):

| What | Vibration |
|---|---|
| A long press opens a context menu or selects a word | `UI_HAPTIC_LONG_PRESS` |
| Something is picked up: `ui_drag_source`, a docking tab | `UI_HAPTIC_LONG_PRESS` |
| It is dropped on something that takes it | `UI_HAPTIC_PRESS` |
| `ui_slider_steps` or a number field goes on by a step, or by several in one frame | `UI_HAPTIC_TICK` |
| A smooth slider moves, or a value stays at its end | none |
| It is dropped elsewhere, back where it was, or the drag is cancelled; a tab becomes a window; two fingers zoom | none |

- **The way to the device:** `ui_core` keeps the strongest of a frame and gives it to `UI_CONFIG.haptic` in `ui_end_frame`, the plugin to `UI_HOST_API.haptic`, the engine to `input_haptic`. Either may be 0: then nothing vibrates.
- **Switching it off:** `UI_SYSTEM_CONFIG.no_haptics`, or `ui_system_haptics_enable` while running, as in the testbed's Gestures window. Android's setting for touch vibration decides as well.
- **HTML panels:** the page says whether a finger pressed a tab, moved a slider or dragged a number. A screen reader or key that changes a value afterwards doesn't count as the finger. Chrome on Android vibrates by itself when a page handles a long press, and when it selects a word, so the UI doesn't do it again there, and can't switch that off.
- **Lists that scroll:** a finger that moves along the list scrolls it. It picks a `ui_drag_source` up by moving across, or after holding still if there is no context menu. It has to move 10 units, a mouse 4.
- **Hands in XR** (`UI_POINTER_TYPE_HAND`) do the same as a finger: pinching and moving scrolls lists and text areas and glides on, and pinching still for half a second opens a context menu, selects a word or picks something up. They have to move 24 units, as they shake while they pinch, and nothing vibrates. Custom widgets ask `ui_pointer_drags_content`. Dear ImGui doesn't scroll by dragging, so there hands use the scrollbar, as fingers do.

### Text

- **A line is 1.5 em high** (`UI_FONT_LINE_HEIGHT`) for every font, half of the rest above and half below, as with CSS's `line-height: 1.5`. The font's own height isn't used: Noto Sans Arabic's is 2.1 em, which made panels higher than in HTML.
- Put shaping behind one function: UTF-8 string and font in, positioned glyph run out. Measuring and drawing must use the same run.
- First version: reuse `arabic_utils.h`, but resolve text into directional runs so mixed text and line breaks work.
- Cache glyph runs by text, font, size and width. Replace the linear glyph search with a hashtable.
- For scalable text, use `stbtt_GetCodepointSDF`, which needs no new dependency. **Done differently (M11):** normal sizes use exact glyphs, sizes from 48 pixels up use distance fields made in `ui_font.c`.
- Known limit: presentation forms don't cover every Arabic font or mark position. If that becomes a problem, HarfBuzz plus SheenBidi can go behind the same function. That's the owner's decision, because it adds dependencies.

## 6. HTML backend

### Principles

- **The engine owns state and the DOM mirrors it.** The browser temporarily owns hover, scroll position, selection, and text being edited.
- **One JS call per frame at most.** C writes all changes to one command buffer, and JS reads it in one pass.
- If nothing changed, make no call at all.

### Commands and events

```
C -> JS:  CREATE(id, role)  REMOVE(id)  INSERT(id, parent, before)
          SET_TEXT(id)  SET_LAYOUT(id)  SET_STYLE(id)  SET_VALUE(id)  SET_FLAGS(id)

JS -> C:  CLICK(id)  VALUE_CHANGED(id, value)  TEXT_CHANGED(id, utf8)
          FOCUS(id)  BLUR(id)  SUBMIT(id)
```

For the inspector there is one more of each: `INSPECT(id, mode)` says which element to outline and whether it picks, and the page answers with `INSPECT(id, pressed)`, the element under the pointer (section 8, "Inspector").

JS queues events, and C reads them in `frame_begin`. So `ui_button()` returns true on the frame after the DOM click.

### Page structure

- Keep the canvas. Add `<div id="ui-root">` above it, fixed to the viewport, with `pointer-events:none`. Interactive panels set `pointer-events:auto`.
- Reset default browser styles in a base class, but keep a visible `:focus-visible` outline.
- Expose theme values as CSS custom properties, so a page can restyle the UI without recompiling.
- Give each element `data-ui-id`, and a debug label in debug builds.

### Rules that prevent likely bugs

- Set text with `textContent`, never `innerHTML`.
- Don't write a value back to an input while it has focus or is composing (IME), unless the application changed the value itself.
- Don't move a focused element in the DOM, because it loses focus.
- `UI_ID` is 64-bit. Pass it to JS as two `u32` values or as a small integer handle, not as a JS number.
- The build uses pthreads, so WASM memory is a `SharedArrayBuffer`. `TextDecoder` can't read shared memory, so copy the bytes first or use Emscripten's string helpers.
- `ALLOW_MEMORY_GROWTH` is on, so don't cache typed-array views between frames.
- Set `dir="auto"` on text unless a direction is given.
- Don't read element sizes during a flush. If the application needs one, report it from a `ResizeObserver` for the next frame.
- Use `transform` and `opacity` for animation.

### Screen readers

Every box carries a role, states, a position and a name (`UI_BOX.aria`, `aria_state`, `aria_index`, `aria_count`, `aria_label`), set by the widgets. `ui_html_diff` sends them as one `SET_ARIA` command when they change, and `web/ui_dom.js` turns them into ARIA attributes.

**On the desktop** (Windows and Linux, x86_64) the engine-drawn UI has no page to read, so `ui_access_nodes_build` (`ui_access.c`) makes a list of `UI_ACCESS_NODE` from the same fields. The host hands it to `platform_access.c`, which sends what changed to the system with [AccessKit](../engine/thirdparty/accesskit/README.md). What the reader wants done comes back as a `UI_FRAME_EVENT_ACCESS` event.

- **Without a reader** nothing is built: `accessibility_wanted()` is false until one asks.
- **Not read:** panels in the 3D world, Dear ImGui, and on macOS, Android and ARM computers anything the engine draws. `-Daccessibility=false` leaves AccessKit out.
- **On Linux** AccessKit can't yet pass on what a dropdown shows or whether something is open, so `platform_access.c` puts it in the description, with the words `ui.expanded` and `ui.collapsed` (section 13).
- **After calling another AccessKit function** run `engine/thirdparty/accesskit/trim.sh` again, or linking fails.
- **Text that changes all the time**, such as an FPS counter, should have `aria = UI_ARIA_HIDDEN`.

For both:

- **Names:** the text of the widget. A slider, field, dropdown, table or progress bar has none, so it takes the first of: `ui_accessible_name()`, the text right before it, its label, its label's key. If the key would be read out, call `ui_accessible_name("Country")` after the widget.
- **Icon-only buttons** are read by their tooltip. Icon characters are never read.
- **Canvases** need a readable label: a reader gets them as one picture.
- **Toasts** on web are announced through two hidden elements that are always in the page, because readers ignore a live region that appears together with its text.
- **A new widget** sets `aria` and `aria_state` every frame, like its style.
- **Scroll areas with nothing to focus** get a tab stop, so the arrow keys can scroll them.
- **Contrast:** text needs 4.5:1. Put what is chosen in a list on `ui_selected_background()`, not on the accent colour.
- The built-in names "Close", "Filter", "Hex color" and those of the colour presets are translated through `ui_words_set` (section 13).

### Input on the page (`platform_web.c`)

- Mousedown and wheel callbacks are on the canvas, not on the window, so HTML panels keep their own.
- **Pinches and Ctrl+wheel:** `web/ui_dom.js` cancels them over the whole UI, so the page never zooms. Over a widget with `UI_BOX_FLAG_ZOOM` it tells C which one it is (`UI_HTML_EVENT_ZOOM_OVER`) and sends the event on to the canvas, where `platform_web.c` handles it like its own. Viewports let the pointer through, so they are found by their rectangle.
- **The page's own zoom** stays for those who need it: by keyboard (Ctrl and +, -, 0), and on phones with two fingers on panels and lists. On the canvas, two fingers belong to the game. On a widget with `UI_BOX_FLAG_ZOOM` they zoom that: the page passes both on to the canvas until one lifts. If the browser already scrolls with the first finger, it keeps them.
- Mousemove and mouseup are on the window, so drags can finish outside the canvas. Coordinates are relative to the canvas.
- Key-down events are ignored while an HTML text input has focus. Key-up events are still passed, so keys don't get stuck.

## 7. Input and XR

One pointer type, `UI_POINTER` in `ui_plugin.h`, serves mouse, touch and XR rays:

```c
typedef struct UI_POINTER {
    u32 id;                     // stays the same while the pointer exists
    E_UI_POINTER_TYPE type;     // mouse, touch, ray
    Vector2 position;
    u32 buttons;                // held down
    Vector2 scroll;
    f32 zoom;  // of a touchpad pinch this frame: 2 is twice as large, 0: no pinch
} UI_POINTER;
```

- A frame can have several. The host sends each to one UI, so two fingers can use two UIs, or one the UI and one the game.
- Inside this UI, one pointer works the widgets at a time: the one that pressed first, until it is released. Dragging two sliders with two fingers is not supported. Two fingers only work together to zoom.
- Pen pressure, tilt and eraser are not in it yet: pen data still goes around the UI through `INPUT_PEN_SAMPLE`.

- UI units are CSS pixels on web, and logical pixels times a scale factor on native.
- **Whole pixels:** at every scale, `ui_draw.c` puts the edges of boxes on the nearest pixel and gives borders whole pixels, at least one, as browsers do. Layout, clicks and the wrapping of text don't know of that. New drawing code there should use `box_pixels`, `edge_pixels` and `border_pixels`, not `rect_scale`. Drawings of `UI_ROLE_CUSTOM` aren't rounded.
- Focus moves with Tab, and with a gamepad. RENDERED panels do this in the core; HTML panels get Tab from the browser.
- **After a click** with the mouse or a finger, the keys belong to the game again, as in RENDERED panels. In HTML, `web/ui_dom.js` takes the focus the browser gave. Only text and number fields keep it, and so does a widget that Tab, a key or a gamepad had focused before. A menu or dropdown opened by a click still takes arrows and Enter while it is open.

### Gamepads

A gamepad belongs to the game until the game hands it to a UI: `ui_host_nav_begin(name)`, or `ui_host_nav_next()`, which goes from the game to the topmost UI, then the next one, then back to the game. The testbed does that with the Back button.

| Control | Does |
|---|---|
| Directional pad, left stick | moves the focus to the nearest widget that way; left and right change a slider |
| South (A) | presses, opens, starts typing in a text field |
| East (B) | goes back: ends typing, closes the menu or modal, then gives the gamepad back to the game |
| North (Y) | context menu |
| Triggers | change a slider or number, otherwise the tab |
| Shoulders | previous and next tab |
| Right stick | scrolls the area around the focus |

- **Only one side gets it.** `engine/src/ui/ui_gamepad.c` turns buttons into `UI_FRAME_EVENT_NAV` events for one UI, and meanwhile `input_gamepads_suspend` keeps the game's actions from seeing them. The button that left the UI has to be released before it counts for the game. Direct reads (`input_is_gamepad_button_just_pressed`) still work, so ask `ui_host_wants_gamepad()` first.
- **It also ends** when a press lands elsewhere, or when the UI has nothing that can have focus (`UI_WANT_NAV`).
- **HTML:** `web/ui_dom.js` moves the page's own focus by the same rules as `ui_core.c`. Change both together.
- **Dear ImGui** gets its own gamepad keys. Shoulders switch windows there, and triggers work only on a slider that was pressed first.
- **Focus follows a place, not only an ID:** if the focused widget disappears, the nearest one takes over. Coming back starts where the player left.
- **Not reached:** panels in the world, and on web the panels the engine draws while an HTML panel has something to focus. Shoulders don't switch docked tabs.

### Panels in the world

Panels are UIs in the 3D world. They also work without a headset: on a PC or phone the mouse or a finger points at them.

- **A panel is one more instance of a UI plugin**, so ours and Dear ImGui both work, next to a UI on the screen. `ui/ui_world_panel.h` is engine-free; `systems/ui_host_system` connects it to the camera, the controllers and the renderer.
- **Building:** between `ui_world_panel_begin(panel)` and `ui_world_panel_end(panel)` the UI's own functions and `gui_*` build into the panel. A panel that isn't built this frame keeps its picture.
- **Memory:** all instances of a plugin share fonts, glyph atlas, images, geometry and text scratch. A panel's geometry is used up before the next panel is built, so one buffer is enough. A panel's own part is its box tree (512 boxes unless its config says otherwise) and its picture.
- **Drawn only when it changes:** the host compares the panel's draw data with the last one. Only a changed panel is copied and drawn to its picture again.
- **In the scene:** the quads are drawn after tonemapping, in the UI's pass, so colours stay exact and white text doesn't glow. Their shader compares with the world's depth picture, so things in front hide a panel. The depth picture is only stored when a panel is visible. Limit: transparent things in front of a panel are drawn over by it.
- **Pointers:** every controller is a pointer of its own (`UI_POINTER_TYPE_RAY`), and so are the mouse and fingers where no UI on the screen is. A press belongs to the panel it started on. The trigger presses, the thumbstick scrolls; while a ray is on a panel, the game shouldn't use them. A side without a controller points with the hand and presses by pinching, also while the other side holds one, and scrolls by pinching and moving.
- **OpenXR quad layers:** with `UI_WORLD_PANEL_CONFIG.xr_layer` (or `ui_world_panel_xr_layer_set`, at any time), the headset's compositor shows the panel itself. That is sharper, but the panel is over the whole scene and over panels without a layer. Its picture is copied to the layer only when it changed. The beam and dot of a controller on such a panel are layers, too, from one small picture that is never copied again, so pointing costs no copies. Without a headset, or if the runtime refuses, the panel is drawn like the others.
- **Limits:** a ray hits a panel also through a wall. Only a panel's front is shown and can be used. At most 64 panels.

### Other windows of the system

A docked tab dragged out of the main window becomes a window of the system, on Linux (Wayland and X11) and Windows. Elsewhere it floats inside the main window. The platform's side is in [Several windows](roadmap-engine.md#several-windows).

- **Each window is one more instance of a UI plugin**, as a panel in the world is, with its own scale, memory and input. `ui/ui_host_window.h` is engine-free; `systems/ui_host_system.c` opens the windows and hands out their input.
- **For a plugin:** `UI_HOST_API.windows` (0 where there can only be one). `begin(key, …)` and `end` build a window inside the frame of the instance on the screen. A window is open for as long as it is built in every frame, so one that isn't closes. At most 15.
- **Closing:** when the user closes one, `close_requested` is set for one frame. Docking then takes its panes back.
- **Title bar:** the system's where there is one. Where a Wayland compositor leaves it to programs (`needs_title_bar`, as on GNOME), the UI draws a slim bar with the title and a close button to move it by, and edges to resize it. A compositor that promises a bar but draws none, as niri does with `prefer-no-csd`, gets none: close such a window with its shortcut or the tab's close button.
- **Drags between windows** (`drag_begin`, `drag_get`) are the system's own on Wayland, because only the compositor knows which window is under the pointer. They carry a private type that other programs don't take, and for `ui_drag_out` also what those can take. On X11 and Windows the platform layer follows the pointer itself. A picture made by the software painter follows the pointer, and every window shows where the tab would land.
- **Drawn only when it changes:** the host keeps a copy of what a window shows and compares it. A window that contains a picture the renderer draws into (`ui_viewport`) is drawn in every frame.
- **Keyboard:** only one window has something to type into. A press in one takes that from the others.
- **Limits:**
  - Popups and menus can't reach outside their window.
  - Screen readers and gamepads only reach the main window.
  - A pane that moves to another window loses its scroll position, caret and undo steps. What the program owns, such as the text, stays.
  - Dear ImGui's own windows can't be dragged out.
  - On Wayland, a drag that is cancelled outside of the program's windows can't be told from a drop there, so the tab gets a window. Escape cancels only if the compositor passes keys on during a drag; Weston doesn't.
  - On Wayland, a pen can only drag tabs inside one window.
  - On X11 without a compositing manager, the see-through corners of the drag picture are black.

## 8. Complex tools (reference target: My-Touch)

[My-Touch](https://github.com/ywmaa/My-Touch) is the stress test: a painting app with dockable panels, a layer tree, a node graph, curve and gradient editors, colour pickers, rulers and touch/pen support. The system should be able to hold a UI like that. This needs the following beyond basic widgets. What else a port needs is in [roadmap-apps.md](roadmap-apps.md) (steps 10 to 15) and [roadmap-2d.md](roadmap-2d.md) (step 9).

### Custom-drawn widgets
- `UI_ROLE_CUSTOM` takes a `UI_PAINT` list: lines, beziers, filled shapes, gradients, images and text. It receives raw pointer events in local coordinates.
- RENDERED turns the list into geometry. HTML replays the same list on a `<canvas>` with the 2D API, only when its hash changes.
- Curve editors, gradients, rulers, colour wheels and node wires use this.
- Custom boxes need an accessible label and keyboard handling written by hand, even on HTML.

### Viewports
- `UI_ROLE_VIEWPORT` reserves a rectangle where the engine draws the document or a 3D preview.
- RENDERED draws a render-target texture there. HTML leaves the box transparent, so the main canvas behind it shows through. Report its rectangle to C through `ResizeObserver`.
- Small extra previews over HTML panels can't show through that hole. Copy those to a small `<canvas>` or make that panel RENDERED.

### Interaction
- Pointer capture: a pressed box keeps the pointer until release, even outside its rectangle.
- Drag and drop with a typed payload, a preview and drop targets, owned by the core. Don't use the browser's HTML5 drag API. In HTML, the page reports where the pointer is and which box it is over, and C does the rest; the preview is an HTML element beside the pointer.
- **Files from other programs:** `ui_file_target(box, &files)` makes any box take them.

  ```c
  UI_FILES files;
  u32 state = ui_file_target(box, &files);
  if (state == UI_FILES_DROPPED) image_open(files.paths[0]);  // files.count of them, valid in this frame
  ```
  - **Look:** a box they are over (`UI_FILES_OVER`) gets a border and a tint in the accent colour. Of boxes inside each other, the innermost takes them.
  - **What they are** is only known after the drop, on every platform, so a box can't refuse a kind of file while they are over it.
  - **The program** gets the events of `platform_file_drop.h` as before. If it opens files dropped anywhere, it should ask `ui_host_wants_files()` after building the UI, and leave those to the widget.
  - **By platform:** Wayland, X11, macOS and web report the position while dragging. Windows only reports the drop, so the box takes the files but isn't highlighted before. Android has no file drops.
  - **Not in the world:** only UIs on the screen get files, not panels in the world.
- **Into other programs:** `ui_drag_out(box, &content)` makes any box one that can be dragged out, in every frame as `ui_drag_source`.

  ```c
  const char* files[] = {"/home/me/a picture.png"};  // full paths
  u32 state = ui_drag_out(box, &(UI_DRAG_OUT_CONTENT){
      .files = files, .file_count = 1,                   // for other programs, and/or .text
      .payload_type = ASSET, .item_id = asset});         // for ui_drop_target in this program's windows
  if (state & UI_DRAG_OUT_COPIED) toast("Copied");       // or _DROPPED, _CANCELLED: told once. _ACTIVE while it lasts
  ```
  - **Without a `payload_type`** the program's own windows get the files as from a file manager (`ui_file_target`).
  - **To show that a box would take it:** `ui_drop_target_is_over(box, type)`.
  - **The content** is only read when it is picked up, but the files must exist when the other program reads them, so keep them after the drop.
  - **Where it can't leave the program** (web, Android, macOS, panels in the world, a finger or pen on Windows) it is the same as `ui_drag_source`.
- Popups, menus and modals: layer order, outside-click dismissal, focus trap and restore, and flipping at screen edges.
- Undo belongs to the application's command system, such as the engine's `core/yundo.h`. Widgets report edit begin, change and commit, so one slider drag is one undo step.

### Docking
- Split, tab, resize and float, with a serialisable layout. Tabs are dragged to other panes, to the sides of panes, or out into a window (`ui_dock_render_ex`). The tree of splits is data owned by the application and drawn with normal boxes.
- **Look of a dock** (`UI_DOCK_CONFIG`): `tabs` are boxed, flat or joined with their pane, `gap` is the distance between panes, and `hides_close` leaves out the X while the menu and the middle button still close.
- **Lists by keyboard:** `ui_list_key` gives a list the arrows, Home, End, Page Up, Page Down and Enter while it or a row in it has the focus, or already while the pointer is over it. `ui_list_step` says which row is next, also in a grid.
- **Keys of a program's own in a text area:** `ui_text_keys_filter(filter, user)` is asked for each key before the text area uses it, and may change the text and the caret. What it changes can be undone. It is for the text areas built after it, until it is set to 0.
- **Reroutes:** `ui_graph_wires_draw`, `ui_graph_reroutes_poll` and `ui_graph_reroutes_build` draw wires that go through dots, and let the user drag, select and add them. The program keeps the dots.
- **Node graphs by keyboard:** `ui_graph_keys` has G, X, A, F, Shift+A and Shift+D as in Blender, for the graph that the pointer is over.
- **Smaller:** `ui_text_focus_all` gives a text field the focus with everything in it selected, and a color window closes with a press outside of it.
- **Windows of the system:** where there can be several (section 7), a tab that is let go outside of all windows gets one. It can be dragged on to any of the others, or go back with its menu ("Back to the main window"). Closing the window puts its panes back where they came from, or wherever there is room. `ui_dock_float_system` opens one from code. Nothing else changes for a program: it calls `ui_dock_render_ex` as before, and its panes are built in whichever window they are.
- **Saved layouts** say which windows were the system's, with size and, on X11 and Windows, position. Where there can only be one window, they float inside it. Older layouts still load.

### Large content
- Virtualise long lists and trees: build only the visible rows.
- **Zooming:** a box with `UI_BOX_FLAG_ZOOM` asks `ui_box_zoom` each frame how much a touchpad pinch, the wheel or two fingers zoom and move it (`UI_ZOOM`), and around which point. The topmost such box under the pointer gets it. When a second finger lands on it, what the first one pressed is let go without a click, and the fingers do nothing else until both have lifted. `ui_viewport` has the flag, so that pinches over it reach the game (`INPUT_GESTURES`) in HTML panels, too. A custom canvas can set it: `canvas->flags |= UI_BOX_FLAG_ZOOM`.
- The node graph is a pan/zoom container. Skip off-screen nodes, and draw all wires in one custom layer.

### Pen input
- On web, Pointer Events bring pressure, tilt and `getCoalescedEvents()`, through a small JS listener. Android brings the same from its motion events and Wayland from its tablet protocol; the other native platforms only make samples from the mouse so far, see [roadmap-input.md](roadmap-input.md).
- Send brush input directly to the tool, with every sample and its timestamp. Don't reduce it to one position per UI frame.

### Inspector
A window for developers that shows the tree of boxes, and the bounds, ID, key, text, size rules, style and state of one of them (`ui_inspector.h`). It only shows, it changes nothing. In the testbed F8 opens it, also while a popup is open or something has the keyboard, and so does the switch in the settings.

- **In a program with the plugin:** `ui_system_inspector_set(true)`. It then shows the screen and all panels in the world; panels need no code for it. Without the plugin: `ui_inspector_create`, then `ui_inspector_update` as the last thing before `ui_end_frame`, and `ui_inspector_window` in the instance that shows the window.
- **Picking** is on when it opens. The box under the pointer is outlined and shown. A click keeps it and doesn't press the widget; another click at the same place takes the box below, and after the last one the first again. "Pick" turns picking off, and the UI works as usual, with the values going on. Pointing at a row of the tree outlines its box, a click keeps it, also one that is scrolled away.
- **What it picks:** the topmost box, but one that shows nothing itself only if it is in the topmost one that does. Otherwise an empty layer for the whole screen would be in the way of everything.
- **Popups, modals and the focus stay** as they are while it is used (`UI_CONTEXT.tool_id`, `tool_takes_pointer`). Its window is `UI_WINDOW_CONFIG.is_tool`: above everything, and always in English and from left to right.
- **Pushed IDs:** a box knows its key, but not what was pushed around it. For a kept box, numbers up to 4096 are tried; anything else is shown as "not a small number".
- **In HTML** the page finds the element, outlines it and reports its rectangle. Such boxes have no "Visible" and "Content" lines, because only the browser knows that.
- **Closed, it costs nothing:** no boxes, no memory and no commands to the page. `UI_CONTEXT` is 24 bytes bigger. Open it takes about 6 KB, up to about 200 boxes of the screen's instance, and draws at least 10 frames per second, so that the values are those of now.
- **Limits:** the window is only on the screen, so in a headset it can't be seen. What another UI such as Dear ImGui draws in a higher layer covers it. It shows nothing of Dear ImGui.

### Idle rendering
- `engine_idle_rendering_set` sleeps until there is input or an `engine_request_redraw`.
- The UI asks for frames itself: all the time while a transition runs, and once for each caret blink (`ui_next_frame_delay`, `UI_HOST_API.redraw_request`, `ui_host_system_needs_frame`).

## 9. Plugins: an optional, replaceable UI

**Status: built (M9, M10).** The UI is a plugin, like the renderer, so a project can choose:

| Setup | Example |
|---|---|
| No UI | Dedicated server, robot controller, headless AI training |
| This UI only | Games, apps, web |
| Another UI only | A tool written with Dear ImGui |
| Several at once | Game UI made with this system, with an ImGui debug overlay on top |

### How it differs from the renderer plugin

There is one renderer, and the game never calls it directly. UIs differ on both counts: several can be active, and each has its own widget API. So a plugin has two parts:

- **Required:** what every UI needs from an engine: lifecycle, input, drawing and a few services.
- **Optional:** a table of common widgets, so the same code can build its UI with any plugin (see "Common widgets" below).

The game can always call `ui_button` or `ImGui::Button` directly as well. A common API alone would reduce every UI to what they all share.

```
            game / tools
     ui_button()     ImGui::Button()
          |                |
     [ywmaa_ui]       [imgui_ui]          optional plugins, zero or more
          |                |
          +--- UI_PLUGIN --+              lifecycle, input in, draw data out
                  |
              UI host                     always in the engine, very small
           /      |       \
       input   services   render view "ui" -> Vulkan / WebGPU
```

### Interface

Defined in `engine/src/ui/ui_plugin.h`; the host is `engine/src/ui/ui_host.{h,c}`, and `systems/ui_host_system.{h,c}` connects it to the engine.

```c
typedef struct UI_PLUGIN {
    u32 api_version;            // the host refuses a plugin built for another version
    const char* name;
    void* state;
    b8 is_panel;                // set by the host: this instance is a panel in the world or another window

    b8 (*init)(struct UI_PLUGIN* self, const UI_HOST_API* host, const void* config);
    void (*shutdown)(struct UI_PLUGIN* self);
    void (*frame_begin)(struct UI_PLUGIN* self, const UI_FRAME_INPUT* input);
    void (*frame_end)(struct UI_PLUGIN* self);
    // What to draw this frame, or 0. A UI that shows itself (HTML) has nothing to draw.
    const UI_DRAW_DATA* (*draw_data_get)(struct UI_PLUGIN* self);
    u32 (*wants)(struct UI_PLUGIN* self);       // pointer, keyboard, Tab, files
    b8 (*contains_point)(struct UI_PLUGIN* self, Vector2 point);  // who a new press belongs to
    void (*keyboard_release)(struct UI_PLUGIN* self);
    // Around a renderer rebuild or a Vulkan/WebGPU swap. UI state survives; GPU resources don't.
    void (*gpu_release)(struct UI_PLUGIN* self);
    b8 (*gpu_rebuild)(struct UI_PLUGIN* self);

    const UI_COMMON_WIDGETS* common;  // 0: gui_* does nothing with this plugin
} UI_PLUGIN;
```

- **`UI_HOST_API`** holds the services a UI may use: allocate, log, clipboard, create/update/destroy a texture, load font files, mouse cursor shape, request a redraw, the on-screen keyboard or input method, nodes for screen readers (`accessibility_wanted`, `accessibility_set`), vibration (`haptic`, optional) and more windows (`windows`, section 7). A plugin uses these instead of including engine systems, so it can also run outside this engine.
- **`UI_FRAME_INPUT`** is one frame's pointers (`UI_POINTER`, section 7), key and character events, size, scale and delta time. It must have several pointers from the start, because XR and multi-touch need them. `files` are the ones dragged over the window or dropped, for the topmost UI under them. HTML is above all that the engine draws, so a UI says with `UI_WANT_PAGE` that the pointer is over its HTML.
- **`UI_DRAW_DATA`** is vertices, indices and a list of commands (texture handle, scissor, index range). It supports two vertex formats: `UI_VERTEX` for this UI's rounded boxes, and position + texture coordinate + colour, which is what ImGui produces. Textures are opaque handles, never `TEXTURE_MAP*`.

### Common widgets

There are two ways to build UI, and one screen can mix them:

| | Common API (`gui_*`) | Direct API (`ui_*`, `ImGui::*`) |
|---|---|---|
| Works with | Any plugin that fills the table, or no UI | That one UI |
| Offers | Basic widgets | Everything: exact layout, styling, docking, node graph, HTML output |
| The game links | Only the engine | That UI's library |
| Best for | Settings, debug panels, simple tools, engine code | Game UI, apps, the editor |

```c
if (gui_window_begin("Settings", &open)) {   // built by the plugin chosen for this code
    gui_label("Volume");
    gui_slider("##volume", &settings->volume, 0.0f, 1.0f);
    if (gui_button("Apply")) settings_apply(settings);

    if (gui_is("imgui")) {                   // direct calls in the middle of a common window
        igPlotLines_FloatPtr(...);
    }
}
gui_window_end();
```

- **How it works:** each `gui_*` function calls the current plugin's `UI_COMMON_WIDGETS` table. `gui_target_push("imgui")` / `gui_target_pop()` choose the plugin; the default comes from the config.
- **Why the two fit together:** both UIs build every frame, leave values with the caller, and use `##` for hidden IDs.
- **First set:** window, row, label, wrapped text, button, checkbox, slider, text input, dropdown, tabs, scroll area, tree item, tooltip, separator, image, push/pop ID.
- **What gets in:** only widgets that every plugin can build with its own normal widgets. Sizes are hints. Anything more belongs in the direct API.
- **Same content, not the same look.** ImGui has no flexbox, no Arabic shaping or right-to-left layout, and no HTML output. Text that needs those must use this UI.
- **Translated texts:** `gui_button_key(key, text)` and the like. In Dear ImGui they become `"text###key"`.
- **No UI:** with no plugin, `gui_window_begin` and every widget return false and change nothing. So a dedicated server can use the same game code with `-Dui=none`.

### Rules

- **Loading:** the engine loads plugins by name from the application's config, or from `--ui=ywmaa,imgui` / `--ui=none`, and keeps them loaded while the game library hot-reloads. The game links the UI libraries whose widgets it calls. On web and on targets without dynamic libraries, plugins are compiled in and listed in a table. A library that is already loaded is used again, never loaded a second time from another folder: the game and the engine must share one instance.
- **Leaving it out:** a build option (`-Dui=ywmaa`, `imgui`, `ywmaa,imgui` or `none`; default `ywmaa`) leaves out the other plugins, and their shaders and fonts. It defines `YUI_YWMAA` and `YUI_IMGUI`. Code that uses only `gui_*` still builds and does nothing. Code that calls `ui_*` or ImGui directly needs those switches.
- **No UI costs nothing:** with no plugins, the host does no work per frame. The "ui" render view still exists, because it also draws the game's own quads, such as a logo.
- **Order:** plugins have a layer order. Drawing goes from bottom to top, and input from top to bottom. When the pointer is over a UI, the ones below it get none. A press stays with the UI it started in until release, and no other UI sees it. A press on no UI is the game's, and no UI sees it.
- **Keyboard:** only one UI has keyboard focus at a time. Taking it in one clears it in the others, and so does a press anywhere else.
- **Game input:** the game and keymaps ask the host (`ui_host_wants_pointer`, `ui_host_wants_keyboard`, `ui_host_wants_gamepad`), never one particular UI.
- **Several instances:** a plugin can run once on the screen, and in any number of panels and other windows. Its functions build into the instance whose `frame_begin` was called last. Entry points are named after the plugin (`ywmaa_ui_create`), because web builds link everything into one program.
- **HTML stays inside this UI's plugin.** It is one of its two backends, not a separate UI system.

### Who benefits

These are the use cases from [roadmap-engine.md](roadmap-engine.md), "Directions".

| Use case | Benefit |
|---|---|
| **Dedicated servers, headless simulation, AI training** | No UI code, fonts or memory at all. It completes `RENDER_SCENE`'s `attach_gpu = false`: no GPU and no UI. |
| **Raspberry Pi / Jetson robots** | Headless in normal use. The same program can load a UI for a control screen or for debugging. |
| **Microcontrollers (ESP32, Arduino)** | `ui_core` and `ui_layout` can be used as a library without the engine, with small fixed capacities and a software painter for small displays (M14). A UI made for microcontrollers, such as LVGL, can be used instead. |
| **Networked games** | Client and server are built from the same game library, and only the client loads a UI. UI code written with `gui_*` does nothing on the server. |
| **Apps (Telegram / Flutter class)** | An app can use only the UI and a 2D view, without the 3D passes. Native, GPU and HTML output stay behind one API. |
| **Renderer rebuild and swap** | `gpu_release` / `gpu_rebuild` give every UI the same rule for surviving a rebuild, a backend swap or a lost device. |
| **XR** | Panels use the same `UI_DRAW_DATA`, drawn to a texture, so an ImGui window can be an XR panel too. |
| **Engine tools and AI tooling** | ImGui and its add-ons (plots, profilers) can be used for quick internal tools without entering the shipped game. |

## 10. Plan

Each step fits in one session. Finish and check it before starting the next, and finish a whole milestone before asking the owner to try it. Finished milestones are in [ui-history.md](ui-history.md).

**Order:** M14.

**Every step is also checked with:** the unit tests, the builds listed in "Building and checking" below, and both backends (engine-drawn and HTML), unless it says otherwise.

### M14: Embedded
**Milestone done when:** the M2 settings panel runs from the static library in a small window without a GPU, with its memory use reported, and then on a real board.

#### 14.5 On a board (postponed)
- **Postponed by the owner (2026-12-25)**, until there is a board. Nothing else waits for it.
- **Start from:** `ywmaa_ui/tools/ui_window.c` shows the whole setup. A board replaces its window with `send` and `wait` for the display, and its mouse with the touch controller.
- **Scope:** the M2 panel on a real board with touch. Needs the owner's choice of board (section 11).
- **Files:** a new example folder.
- **Done when:** it runs there, with frame time and memory use written down here.

### Smaller, any time
- Input methods on macOS: the UI's side is done, the platform is a step in [roadmap-input.md](roadmap-input.md). Wayland, X11, Windows, Android and the browser work.

### Notes on Current Implementation
- **Windows on Vulkan and Wayland:** `vulkan_window.c` waits up to 1 ms for an image. With no wait at all, NVIDIA's driver never takes images back there, and the window kept its first picture. It takes about 0.01 ms.
- **Multi-context safety:** Widget drag state (scrollbar, window) and the virtualised-list stack live inside `UI_CONTEXT` (no file-scope mutable statics).
- **HTML z-index tiers & popups:** `UI_BOX_FLAG_POPUP` and `UI_BOX_FLAG_MODAL` are forwarded to `ui_dom.js` (`data-ui-popup`, `data-ui-modal`). Z-index order: non-clickable custom overlay `1`, floating nodes `10`, windows/panels `50`, popups `200`, modals `300`. Popups anchored to their parent or the window (`float_anchor`) go in the browser's top layer instead, above every tier.
- **Native pen/tablet input roadmap:** `INPUT_PEN_SAMPLE` and `input_process_pen_sample()` are in place. Web uses Pointer Events with `getCoalescedEvents()`, Android its motion events with their history, Wayland the tablet protocol; the other native platforms synthesize full-pressure mouse samples. Their backends are steps in [roadmap-input.md](roadmap-input.md).
- **Stencil clipping (deferred):** Clipping currently uses axis-aligned scissor on both Vulkan and WebGPU because `renderpass.builtin.ui` has no depth/stencil attachment and neither backend exposes stencil state yet. M6 didn't need it: panels are cut to their rounded corners by alpha. It waits until something needs clips that aren't rectangles.
- **Labels are IDs:** a button whose label changes ("Show" / "Hide") is another widget each time and loses its press and focus. `"text##key"` doesn't help, because the whole string is hashed. Use `ui_button_key("key", text)` (section 3, "IDs").
- **Several instances:** what instances share, such as the glyph atlas, may only be thrown away when `UI_FRAME_INPUT.frame_index` changes. `draw_data_get` is valid until any instance of the plugin begins or ends a frame.

#### Panels and the renderer
- **Pass order:** world → bloom → tonemapping, UI and panels in one pass. No other pass may come between tonemapping and the UI, and the viewport and scissor are set again before the UI draws.
- **Depth:** the panel shader compares with the world's depth picture (`textureLoad`). It is stored only while a panel is visible, because that costs time on phones and headsets. Without a scene, the world view still runs when there are panels.
- **Alpha:** UI pipelines blend alpha with ONE / ONE_MINUS_SRC_ALPHA on both renderers. Otherwise a panel's picture would have wrong alpha.
- **`shader_system_use_by_id` skips a shader it believes is current**, also after a new pass began. WebGPU then stops with "Render pipeline must be set". `render_ui_draw.c` calls `renderer_shader_use` itself.
- **Texture IDs:** the renderer's own pictures use IDs from 0x7B000000 (depth copies) and 0x7C000000 (panels), which the texture system never gives out.
- **Coordinates:** matrices multiply row vectors (`v * m`). A panel's front looks along +Z of its orientation. In XR the tracking space starts at the engine's camera: world = tracking × inverse(view).
- **Pointers:** a controller's pointer ID is 0xFFFFFF00 + hand. The trigger presses at 0.6 and releases at 0.35. A pressed ray stays with its panel, also outside it.
- **Hands and controllers** share those pointers. When one takes over from the other, the ray is away for a frame, so a press ends without a click. A hand that comes into view pinching has to open first (`ui_xr_ray.c`). Gaps under a quarter of a second don't get here: `xr_hand_keep` fills them.
- **Keyboard:** panels ask for it while they are built, so the host system clears the request at the end of the frame, after using it. In XR it asks only when the trigger is up: the Quest takes a release right after its keyboard opened as a click beside it, and closes it. The manifest needs `oculus.software.overlay_keyboard` and `com.oculus.vr.focusaware`.
- **Quad layers:** `renderer_xr_layer_*` in `renderer_frontend.h`, made in `vulkan_xr.c`. A panel's picture holds display-ready values, so its bytes are copied to an sRGB image (`vkCmdCopyImage`); drawing it there would convert it twice. An image may only be released after the copy is submitted, in `vulkan_xr_frame_end`. The first eye that sees a panel shows its layer for both. Poses are in the tracking space: world × the camera's view (`ui_world_rectangle_pose`). At most 11 panels with 16 layers, the least a runtime has to offer: one is the eyes', four are kept for beams and dots.
- **Budget:** Sponza on the Quest 3S takes 16.4 ms with GPU culling, and 72 FPS needs 13.9 ms. Panels must stay cheap: no passes while nothing changes.

#### Known problems
- **Colours in XR are too bright**, for the UI and the scene: the eye images are sRGB, but the shaders write colours that are ready for the display. It belongs to the renderer. Panels in a quad layer have the right colours, so they look darker than the same panel in the eyes.
- **Translucent panels in a quad layer** show a little more of the scene than on the screen, and their half-transparent edges are a little darker, because the compositor blends linear light.
- **Validation messages in XR when a scene is loaded** ("VkDescriptorSet was destroyed or updated"): the second eye updates a set that the first eye uses in the same command buffer. It also happens with `--ui=none`, so panels don't cause it. It belongs to the renderer.
- In XR the UI of the screen is drawn flat into both eyes. The testbed hides its windows while the panels are open.

### Building and checking
Run these inside `nix-shell`. `-Dui=ywmaa,imgui` builds both UIs, `-Dui=none` none.

```sh
zig build test -Dui=ywmaa,imgui      # also the UI's tests without the engine
zig build test-ui                    # only those, which is much faster
zig build ui-pictures                # only the picture tests, which are part of both above
zig build editor-pictures            # those of the editor, which are part of `test`
zig build language                   # only checks the language files, which is part of `test` too
zig build ui-window                  # a panel without a GPU, runs until it is closed
zig build test install -Dui=none
zig build -Daccessibility=false
zig build -Dui=ywmaa,imgui -Dtarget=wasm32-emscripten
zig build -Dui=ywmaa,imgui -Dtarget=x86_64-windows -Doptimize=ReleaseFast
zig build -Dui=ywmaa,imgui -Dtarget=aarch64-linux-android [-Dopenxr=true]   # true: for headsets
./testbed --renderer=VULKAN|WEBGPU [--vulkan-legacy] --ui=ywmaa,imgui [--stress-rebuild=50]
```

**Picture tests:** `test/ui_pictures` draws 60 screens with the software painter, without a GPU or a window, and compares them with `test/ui_pictures/saved`. A screen fails if more than 4 of its pixels differ by more than 2 of 255 in a colour.
- **If one fails:** `zig-out/ui-pictures/<name>-difference.png` has the saved picture, the new one, and what differs in red.
- **After a wanted change:** look at those pictures, then save the new ones and commit them. The tests themselves never save anything.

  ```sh
  zig build ui-pictures -- --update              # all that changed
  zig build ui-pictures -- --update menu text    # only these
  ```
- **A new widget or look** gets a screen in `screens.c`: a function that builds it, if needed one that points, clicks and types, and a line in the list. Everything it changes belongs in `STATE`. Each screen is drawn twice in different orders and has to look the same.
- **The editor's panes** have the same tests in `test/editor_pictures`, with `zig build editor-pictures`. Its real code runs there with a small project in `.zig-cache/editor_pictures`, in four processes at once because the engine is a debug build. What differs on every computer or in every run, such as folders, log lines and times, is replaced by fixed texts. Some screens show panes in a program without the editor, such as the testbed's level builder.
- **Not covered:** the GPU. The painter doesn't run `uibox_shader.wgsl`, so blending, uploads and the shader itself still need a look at the testbed on Vulkan and WebGPU. `paint.c` compares the painter with a copy of the shader's formulas, so change that copy with the shader. `zig build pictures` draws the scene with the UI off. HTML isn't covered either.

In the testbed, R rebuilds the renderer and B swaps it. Do both with the changed UI visible, and look in the log whether they really ran: they don't while a text field has the keyboard.

**The same layout in a browser:** with `UI_LAYOUT_PAGE` set, the tests also write a page with 1200 random layouts, grids from scene 400 and floating boxes from scene 800, and the engine's rectangles. Open it in a browser: the top lists every layout the browser does differently. Do this after each change to `ui_layout.c` or `ui_html_css_build`, and add new features to `ui_browser_page_tests.c`.

```sh
UI_LAYOUT_PAGE=/tmp/layout.html zig build test
```

The page doesn't run `web/ui_dom.js`, so check boxes with another anchor than `UI_FLOAT_PARENT` in the web build.

19 of the 1200 differ, known and rare:
- Scenes 157, 235, 278, 356, 888, 1006, 1084 and 1104 have boxes higher than the row around their row, which the engine limits and the browser doesn't.
- Scenes 296, 536, 608, 648, 819, 835, 969, 993, 1135, 1161 and 1162 have a box narrower than its own padding and border, which the browser doesn't allow.

**Several windows without a real screen:** run Xvfb, and in it a window manager such as openbox (X11), or a Wayland compositor. Unset `WAYLAND_DISPLAY` for X11, and `DISPLAY` for Wayland, and use another `XDG_RUNTIME_DIR` than the desktop's. Otherwise the testbed opens on the real screen.

```sh
weston --backend=x11 --renderer=gl --width=1600 --height=1000 --socket=wl-test   # draws no title bars, so ours show
WLR_BACKENDS=x11 sway                                                            # draws its own
```

- In the testbed: General > Editor mockup, then drag its Notes tab out.
- For Windows, the same in Wine, with a `WINEPREFIX` of its own. `wine reg add 'HKCU\Software\Wine\X11 Driver' /v Managed /d N` lets Wine draw and move the windows itself, as Windows does. Then a second window opened with N doesn't get the keys.
- Without a window manager, X11 has nobody to ask a window to close or to minimize it.
- NVIDIA's Vulkan can't present on a sway in Xvfb. Use WebGPU there, or a software driver with `VK_ICD_FILENAMES`.
- A path to the socket must stay under about 100 characters.

**XR without a headset** (Vulkan only), with Monado from nixpkgs:

```sh
QWERTY_ENABLE=1 XRT_DEBUG_GUI=1 XRT_COMPOSITOR_FORCE_XCB=1 monado-service
XR_RUNTIME_JSON=<monado>/share/openxr/1/openxr_monado.json ./testbed --xr --renderer=VULKAN --ui=ywmaa,imgui
```

- Both need the same `XDG_RUNTIME_DIR`, with a short path: Monado aborts with a "buffer overflow" if its socket's path is over about 100 characters.
- Keys go to the "Monado!" window. Hold Ctrl for the left controller or Alt for the right one. Arrow keys turn it, the left mouse button is the trigger, and T, F, G, H move the thumbstick.
- For small movements, drag with the right mouse button instead of using the arrow keys. R with Ctrl or Alt held puts that controller back.
- Its input has to be a pipe or a terminal: with `/dev/null` it doesn't start. If it doesn't stop on a plain `kill`, a later start fails.
- It pretends to be a Windows Mixed Reality controller, so it has no A/B/X/Y buttons, and it has no hands: see "Gotchas" in [roadmap-input.md](roadmap-input.md).
- One validation message about `VkPhysicalDeviceTimelineSemaphoreFeatures` at the start comes from Monado.

## 11. Decisions for the owner

1. **Shaping libraries.** Stay with the in-house Arabic code, or add HarfBuzz and SheenBidi. Needed for scripts such as Devanagari and Thai, and for full emoji support.
2. **Dear ImGui: approved (2026-12-24).** Added in M10 as an optional plugin with the `cimgui` bindings, because a second real UI is the best test of the interface. It brings C++ into the repository, so it must stay out of builds that do not ask for it.
3. **Milestone order: decided (2026-12-24).** M12 (widgets) came before M6 (XR). Then M13, which is done, M14 and M15.
4. **XR panels: decided (2026-12-24).** A panel is a separate instance of any UI plugin, with fonts and working memory shared to save memory.
5. **Postponed (2026-12-25): the board for step 14.5**, and its display.
6. **Screen readers on desktop: decided (2026-12-24).** AccessKit, with its libraries for x86_64 Linux and Windows in the repository, so that a build downloads nothing.
7. **Opacity: decided (2026-12-24).** The engine fades every color. A picture per faded box would look like HTML, but needs a render pass and memory for each, and a change to the plugin interface.
8. **Line height: decided (2026-12-24).** 1.5 em in the engine too, as in HTML.
9. **Sizes and memory on small devices: decided (2026-12-24).** Fixed lists are set when compiling, everything else in the config. The program chooses where the memory comes from. The settings panel has to fit in 64 KB, without the font file and the display's buffer.

10. **Fonts inside a program: decided (2026-12-25).** One packed picture per font and size, 4 bits per pixel unless asked otherwise, characters from sets, ranges and texts, a tool in C that uses the UI itself, and `stb_truetype` left out by the linker, not by an option.

11. **Drawing without a GPU: decided (2026-12-25).** Quads from `ui_draw_build`, packed into a short list; changes found by comparing hashes, with one optional call for what the UI can't know; whole numbers for all effects; RGB565 in both byte orders, RGBA and 8-bit grey, with black and white made from grey; the display through `send` and `wait`.

12. **Picture tests: decided (2026-12-25).** PNGs in the repository, renewed with `--update`; nearly exact, because the painter gives the same pixels everywhere; small screens built in the test instead of the testbed's windows; part of `zig build test-ui`. `zig build pictures` stays the renderer's and has no UI.

13. **Languages: decided (2026-12-25).** A key as an argument of its own, not `"text###key"`; tables in the engine's core as text files, or as C files for devices without files; short keys that fall back to English; named placeholders; plural rules by hand from CLDR; the program sets one direction; digits set in the language file, Latin ones in the testbed's Arabic; Dear ImGui stays English.

Web builds start with 256 MB of memory and grow (since 2026-12-25; it was 1.5 GB, which is likely to fail on many phones).

14. **Inspector: decided (2026-12-25).** One window on the screen that looks into every instance; picking with hover and click, where a click never presses the widget; only showing, no editing; in HTML the page is asked; keys and texts from the frame's memory, pushed numbers found by trying; in the library, but left out by the linker; F8 in the testbed, always English; it replaces the testbed's demo window of that name.

15. **Dropped files and focus after clicks: decided (2026-12-25).** Files travel in `UI_FRAME_INPUT` to the topmost UI on the screen; any box can take them, with a look of its own; the program still hears of every drop. In HTML, a click gives the keyboard back to the game, except from text and number fields.

16. **Several windows: decided (2026-12-25).** Wayland's own drag and drop with a private type, without `xdg_toplevel_drag_v1` for now; the system's title bar, and ours only where the compositor leaves it to programs; windows saved in the layout's text; only this UI's tabs can leave.

## 12. Instructions for Claude Code

- Read this file and `Readme.MD` first, then confirm a finding in the code before building on it.
- Take one step of section 10 at a time, with a short plan and tests in `test/src/ui/`.
- Don't add dependencies without asking.
- Keep `ui_core` and `ui_layout` free of renderer, platform and Emscripten includes.
- Every feature must work in both backends, or be clearly marked as RENDERED-only.
- Don't add calls from the engine to one particular UI. Go through the host.
- If the design turns out to be wrong, say so and propose a change to this file instead of working around it silently.

## 13. Languages

Texts come from a table per language and can change while the program runs. Nothing loses focus or state, because widgets are found by key. The API is `engine/src/core/language.h`. It has no memory of its own and needs only the log, so it is in the UI's library for small devices too.

```c
language_file_load("en");   // assets/languages/en.lang; the first one is used where another lacks a text
language_file_load("ar");
language_set("ar");

// Every frame, before building the UI:
ui_words_set(text_get_or);  // the UI's own words, such as "Close"
ui_direction_set(language_current()->is_rtl ? UI_DIRECTION_RTL : UI_DIRECTION_LTR);

if (ui_button_key(TEXT_KEY("settings.apply"))) ...
char text[128];
ui_label(TEXT_FORMAT(text, "settings.applied", TEXT_COUNT("count", count)));
```

```
language = ar
name = العربية
direction = rtl

settings.apply = تطبيق
settings.applied.two = طُبِّق مرتين.
settings.applied.few = طُبِّق {count} مرات.
```

- **Missing texts:** first English, then the key itself. Each is logged once.
- **Placeholders** have names, so a translation can order them freely: `{count}`, or `{volume:.2}` for two decimals. An unknown one is shown as it is and logged once. `{{` is a brace.
- **Plurals:** `TEXT_COUNT` chooses the form: `zero`, `one`, `two`, `few`, `many` or `other`. The rules of 81 languages are written by hand in `language_plural.c` after CLDR 49. Other languages always use `other`, which is logged once. A form may leave out the number.
- **Digits and the decimal sign** are set in the language file (`digits = arabic`, `decimal = ,`).
- **Direction:** `ui_direction_set` is for the whole program, like `ui_theme_set`. A box can still set its own.
- **A part in another language:** `language_push("en")` and `language_pop()`. The testbed does this around Dear ImGui, which can't join Arabic letters.
- **An icon in front of a text** counts as a left-to-right letter, in the engine and in browsers. Put U+200F before it in a right-to-left layout, or give the icon a box of its own.

### Checking
`zig build language`, also part of `zig build test`, compares every language with English: missing and unknown keys, placeholders and plural forms. It also finds keys that the code uses and English lacks, and keys that nobody uses. It looks for the key as a string in `text_get`, `text_format`, `TEXT_FORMAT`, `TEXT_KEY` and `TEXT_ID`, so mark keys in lists with `TEXT_ID("...")`.

### A new language
1. Copy `assets/languages/en.lang` to `<code>.lang`, change `language` and `name`, and translate.
2. Run `zig build language`, which names the plural forms it needs.
3. Add it to the list in `game_ui.c`, and check that the fonts have its characters.

### Without files
A language becomes a C file with a `const LANGUAGE`, for `language_add`:

```sh
zig build language -- assets/languages/ar.lang --name language_ar -o language_ar.c
```

### Known limits
- Only the testbed's settings are translated. Its other windows are English.
- **Right to left, everywhere:** a switch that is on has its knob at the right, as in left-to-right layouts. Checkboxes and sliders are mirrored.
- **Right to left, everywhere:** submenus open and are used with the arrow keys as in left-to-right layouts.
- Filled-in values aren't isolated from the text around them, so an English name at the edge of an Arabic text can end up on the wrong side of its punctuation. Direction marks (U+200E, U+200F) in the translation help.
- The page's `lang` attribute isn't set, so a screen reader on web may choose the wrong voice.
