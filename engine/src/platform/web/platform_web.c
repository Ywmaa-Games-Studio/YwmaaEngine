/* PLATFORM WEB.c
 *   by Youssef Abdelkareem (ywmaa)
 *
 * Created:
 *   2025.04.15 -02:05
 * Last edited:
 *   2026.02.08 -09:22
 * Auto updated?
 *   Yes
 *
 * Description:
 *   Web Platform Layer
**/

#include "../platform.h"
#include "../platform_window.h"
#include "math/ysim_math.h"

// Web platform layer
#if defined(YPLATFORM_WEB)
#include <math.h>
#include <string.h>
#include <stdio.h>
#include <stdlib.h>
#include <emscripten.h>
#include <emscripten/html5.h>
#include <emscripten/key_codes.h>
#include <emscripten/threading.h>
#include "core/logger.h"
#include "core/event.h"
#include "input/input.h"
#include "data_structures/darray.h"
#include "core/ymemory.h"
#include "core/ystring.h"
#include <dlfcn.h>
#include "core/ythread.h"
#include "core/ymutex.h"
#include "platform/platform_clipboard.h"
#include "platform/platform_file_drop.h"
#include "platform/platform_pinch.h"
#include "math/ymath.h"
#include "platform/platform_touch.h"

// Look the canvas up by this id: the page starts the module without a Module["canvas"].
const char* web_canvas_name = "#RenderingSurface";
typedef struct PLATFORM_STATE {
    i32 width;
    i32 height;
    f64 pixel_ratio;  // canvas pixels per CSS pixel
    f64 canvas_left, canvas_top;  // the canvas's position in the viewport, CSS pixels
} PLATFORM_STATE;

// The canvas's top-left corner in the viewport, for events listened to on the window.
EM_JS(void, web_canvas_client_offset, (f64* out_left, f64* out_top), {
    const canvas = document.getElementById("RenderingSurface");
    const rect = canvas ? canvas.getBoundingClientRect() : { left: 0, top: 0 };
    HEAPF64[out_left >> 3] = rect.left;
    HEAPF64[out_top >> 3] = rect.top;
})

// What a phone's notch and bars cover, in CSS pixels. Only CSS can read these, so an element does.
EM_JS(void, web_safe_area_read, (f32* out_edges), {
    let probe = Module["ywSafeArea"];
    if (!probe) {
        probe = Module["ywSafeArea"] = document.createElement("div");
        probe.style.cssText = "position:fixed;visibility:hidden;pointer-events:none;" +
            "padding:env(safe-area-inset-top) env(safe-area-inset-right) env(safe-area-inset-bottom) env(safe-area-inset-left)";
        document.body.appendChild(probe);
    }
    const style = getComputedStyle(probe);
    const edges = [style.paddingLeft, style.paddingTop, style.paddingRight, style.paddingBottom];
    for (let i = 0; i < 4; ++i) HEAPF32[(out_edges >> 2) + i] = parseFloat(edges[i]) || 0;
})

// Keyboard focus is in an HTML UI panel (web/ui_dom.js): keys belong to the browser there.
EM_JS(int, web_ui_has_focus, (void), {
    return Module.uiDom && Module.uiDom.hasFocus() ? 1 : 0;
})

//START Web clipboard
// Pasted text arrives in the page's "paste" event (Ctrl+V), which needs no permission. A paste
// asked for any other way (a menu button) falls back to navigator.clipboard.readText().
EM_JS(void, web_clipboard_init, (void), {
    const clip = Module["ywClipboard"] = { pending: null, wanted: false, askedAt: 0, reading: false };
    document.addEventListener("paste", (e) => {
        // A focused HTML UI element takes its own pastes.
        if (Module.uiDom && Module.uiDom.hasFocus()) return;
        const text = e.clipboardData ? e.clipboardData.getData("text/plain") : "";
        clip.pending = text || "";
    });
})

EM_JS(void, web_clipboard_write, (const char* text, u32 length), {
    const value = new TextDecoder().decode(HEAPU8.slice(text, text + length));
    if (navigator.clipboard && navigator.clipboard.writeText) {
        navigator.clipboard.writeText(value).catch(() => {});
    }
})

EM_JS(void, web_clipboard_want, (void), {
    const clip = Module["ywClipboard"];
    clip.wanted = true;
    clip.askedAt = performance.now();
})

// Bytes of UTF-8 waiting to be delivered, or -1: none. -2: nothing came, use the own copy.
EM_JS(int, web_clipboard_pending_length, (void), {
    const clip = Module["ywClipboard"];
    if (!clip) return -1;
    if (clip.pending !== null) {
        if (!clip.wanted) { clip.pending = null; return -1; }  // not asked for: drop it
        return lengthBytesUTF8(clip.pending);
    }
    if (!clip.wanted || clip.reading) return -1;
    // No paste event shortly after asking: read the clipboard directly.
    if (performance.now() - clip.askedAt < 100) return -1;
    if (navigator.clipboard && navigator.clipboard.readText) {
        clip.reading = true;
        navigator.clipboard.readText()
            .then((text) => { clip.pending = text || ""; })
            .catch(() => { clip.pending = null; clip.wanted = false; clip.failed = true; })
            .finally(() => { clip.reading = false; });
        return -1;
    }
    clip.wanted = false;
    return -2;
})

EM_JS(int, web_clipboard_take_failed, (void), {
    const clip = Module["ywClipboard"];
    if (!clip || !clip.failed) return 0;
    clip.failed = false;
    return 1;
})

EM_JS(void, web_clipboard_take, (char* out, u32 capacity), {
    const clip = Module["ywClipboard"];
    stringToUTF8(clip.pending, out, capacity);
    clip.pending = null;
    clip.wanted = false;
})

static void web_clipboard_pump(void) {
    int length = web_clipboard_pending_length();
    if (length == -2 || web_clipboard_take_failed()) {
        clipboard_deliver_own();
        return;
    }
    if (length < 0) return;
    char* text = malloc((size_t)length + 1);
    if (!text) return;
    web_clipboard_take(text, (u32)length + 1);
    clipboard_deliver(text, (u32)length);
    free(text);
}

//START Web pen / pointer samples
EM_JS(void, web_pen_init, (void), {
    if (Module["ywPen"]) return;
    const pen = Module["ywPen"] = { queue: [] };
    const push = (e, isDown) => {
        const list = e.getCoalescedEvents ? e.getCoalescedEvents() : [e];
        for (let i = 0; i < list.length; i++) {
            const ev = list[i];
            if (pen.queue.length >= 256) break;
            pen.queue.push({
                x: ev.clientX,
                y: ev.clientY,
                p: ev.pressure !== undefined ? ev.pressure : (isDown ? 1.0 : 0.0),
                tx: ev.tiltX || 0,
                ty: ev.tiltY || 0,
                t: (ev.timeStamp || 0) * 0.001,
                d: isDown ? 1 : 0,
                pen: ev.pointerType === "pen" ? 1 : 0,
                er: ((ev.buttons || 0) & 32) ? 1 : 0,
            });
        }
    };
    window.addEventListener("pointerdown", (e) => { if (e.pointerType === "pen") push(e, true); }, { passive: true });
    window.addEventListener("pointermove", (e) => { if (e.pointerType === "pen" && (e.buttons & 1 || e.buttons & 32)) push(e, true); }, { passive: true });
    window.addEventListener("pointerup", (e) => { if (e.pointerType === "pen") push(e, false); }, { passive: true });
})

EM_JS(int, web_pen_pop, (f32* out_floats, f64* out_time, int* out_flags), {
    const pen = Module["ywPen"];
    if (!pen || pen.queue.length === 0) return 0;
    const s = pen.queue.shift();
    HEAPF32[(out_floats >> 2) + 0] = s.x;
    HEAPF32[(out_floats >> 2) + 1] = s.y;
    HEAPF32[(out_floats >> 2) + 2] = s.p;
    HEAPF32[(out_floats >> 2) + 3] = s.tx;
    HEAPF32[(out_floats >> 2) + 4] = s.ty;
    HEAPF64[(out_time >> 3)] = s.t;
    HEAP32[(out_flags >> 2) + 0] = s.d;
    HEAP32[(out_flags >> 2) + 1] = s.pen;
    HEAP32[(out_flags >> 2) + 2] = s.er;
    return 1;
})

static PLATFORM_STATE *state_ptr;

static void web_pen_pump(void) {
    f32 vals[5];
    f64 ts = 0.0;
    int flags[3];
    while (web_pen_pop(vals, &ts, flags)) {
        INPUT_PEN_SAMPLE sample = {0};
        // Relative to the canvas and in its pixels, like mouse positions.
        sample.position = (Vector2){{{(f32)((vals[0] - state_ptr->canvas_left) * state_ptr->pixel_ratio),
                                      (f32)((vals[1] - state_ptr->canvas_top) * state_ptr->pixel_ratio)}}};
        sample.pressure = vals[2];
        sample.tilt = (Vector2){{{vals[3], vals[4]}}};
        sample.timestamp = ts;
        sample.is_down = flags[0] != 0;
        sample.is_pen = flags[1] != 0;
        sample.is_eraser = flags[2] != 0;
        input_process_pen_sample(&sample);
    }
}
//END Web pen / pointer samples

// The canvas only: HTML panels have their own CSS cursors.
EM_JS(void, web_cursor_apply, (const char* css_name), {
    const canvas = document.getElementById("RenderingSurface");
    if (canvas) canvas.style.cursor = UTF8ToString(css_name);
})

static E_PLATFORM_CURSOR cursor_shape = PLATFORM_CURSOR_ARROW;  // as last asked for

void platform_cursor_set(E_PLATFORM_CURSOR cursor) {
    if (cursor == cursor_shape || (u32)cursor >= PLATFORM_CURSOR_COUNT) return;
    cursor_shape = cursor;
    static const char* const names[PLATFORM_CURSOR_COUNT] = {"default", "text", "pointer", "ew-resize", "ns-resize", "move", "crosshair", "not-allowed", "nwse-resize", "nesw-resize"};
    web_cursor_apply(names[cursor]);
}

//START Web mouse lock
// Browsers lock the pointer only shortly after a click or key, and unlock it when the user presses
// Escape. So the page asks when the lock is first wanted, and again on every press while it isn't
// there. Returns whether it is locked.
EM_JS(int, web_mouse_lock, (int lock), {
    const canvas = document.getElementById("RenderingSurface");
    if (!canvas || !canvas.requestPointerLock) return 0;
    const request = () => {
        const result = canvas.requestPointerLock();
        if (result && result.catch) result.catch(() => {});
    };
    if (!Module.mouseLock) {
        Module.mouseLock = { wanted: false };
        canvas.addEventListener("mousedown", () => {
            if (Module.mouseLock.wanted && document.pointerLockElement !== canvas) request();
        });
    }
    const locked = document.pointerLockElement === canvas;
    if (lock && !Module.mouseLock.wanted && !locked) request();
    if (!lock && locked) document.exitPointerLock();
    Module.mouseLock.wanted = !!lock;
    return lock && locked ? 1 : 0;
})

static b8 mouse_locked = false;

b8 platform_mouse_lock(b8 lock) {
    static b8 used = false;
    if (!used && !lock) return false;
    used = true;
    mouse_locked = web_mouse_lock(lock) != 0;
    return mouse_locked;
}
//END Web mouse lock

void platform_clipboard_set_text(const char* text, u32 length) {
    clipboard_own_set(text, length);
    web_clipboard_write(text ? text : "", text ? length : 0);
}

void platform_clipboard_request_text(void) {
    web_clipboard_want();
}
//END Web clipboard

//START Web files dragged onto the page
// The page gets the files' contents, not their paths: they are copied into its file system first.
EM_JS(void, web_drop_init, (void), {
    const drop = Module["ywDrop"] = { moved: false, inside: false, over_at: 0, x: 0, y: 0, ready: [], folder: 0 };
    const has_files = (e) => e.dataTransfer && Array.from(e.dataTransfer.types).includes("Files");
    // Without preventDefault the browser leaves the page and opens the file.
    window.addEventListener("dragover", (e) => {
        if (!has_files(e)) return;
        e.preventDefault();
        e.dataTransfer.dropEffect = "copy";
        drop.moved = true;
        drop.inside = true;
        drop.over_at = performance.now();
        drop.x = e.clientX;
        drop.y = e.clientY;
    });
    window.addEventListener("dragleave", (e) => {
        // It also comes when moving from one element to another.
        if (e.relatedTarget) return;
        drop.moved = true;
        drop.inside = false;
    });
    window.addEventListener("drop", async (e) => {
        if (!has_files(e)) return;
        e.preventDefault();
        drop.moved = true;
        drop.inside = false;
        const x = e.clientX;
        const y = e.clientY;
        const items = Array.from(e.dataTransfer.items || []);
        // Folders have no contents to read here.
        const files = Array.from(e.dataTransfer.files).filter((file, i) => {
            const entry = items.length === e.dataTransfer.files.length && items[i].webkitGetAsEntry ? items[i].webkitGetAsEntry() : null;
            if (!entry || entry.isFile) return true;
            console.warn("Dropped folders aren't supported on web: " + file.name);
            return false;
        });
        const folder = "/dropped/" + (++drop.folder);
        const paths = [];
        for (const file of files) {
            try {
                const bytes = new Uint8Array(await file.arrayBuffer());
                FS.mkdirTree(folder);
                const path = folder + "/" + file.name;
                FS.writeFile(path, bytes);
                paths.push(path);
            } catch (error) {
                console.error("Can't read the dropped file " + file.name + ": " + error);
            }
        }
        if (paths.length) drop.ready.push({ x: x, y: y, paths: paths, folder: folder });
    });
})

// 1: moved, 2: left, 0: neither since the last call. In CSS pixels.
EM_JS(int, web_drag_take, (f64* out_x, f64* out_y), {
    const drop = Module["ywDrop"];
    if (!drop) return 0;
    // Browsers repeat dragover while files are held still, and may miss a cancelled drag's end.
    if (drop.inside && performance.now() - drop.over_at > 1000) {
        drop.inside = false;
        drop.moved = true;
    }
    if (!drop.moved) return 0;
    drop.moved = false;
    HEAPF64[out_x >> 3] = drop.x;
    HEAPF64[out_y >> 3] = drop.y;
    return drop.inside ? 1 : 2;
})

// Bytes needed for the paths, each with its 0, or 0: nothing was dropped.
EM_JS(int, web_drop_length, (void), {
    const drop = Module["ywDrop"];
    if (!drop || !drop.ready.length) return 0;
    let length = 0;
    for (const path of drop.ready[0].paths) length += lengthBytesUTF8(path) + 1;
    return length;
})

// Also deletes the files of the drop before.
EM_JS(void, web_drop_take, (char* out, u32 capacity, f64* out_x, f64* out_y), {
    const drop = Module["ywDrop"];
    const taken = drop.ready.shift();
    for (const path of taken.paths) {
        const written = stringToUTF8(path, out, capacity) + 1;
        out += written;
        capacity -= written;
    }
    HEAPF64[out_x >> 3] = taken.x;
    HEAPF64[out_y >> 3] = taken.y;
    if (drop.last) {
        for (const path of drop.last.paths) {
            try { FS.unlink(path); } catch (error) {}
        }
        try { FS.rmdir(drop.last.folder); } catch (error) {}
    }
    drop.last = taken;
})

static f32 web_pixels(f64 position, f64 canvas_start) {
    return (f32)((position - canvas_start) * state_ptr->pixel_ratio);
}

static void web_drop_pump(void) {
    f64 x, y;
    const int moved = web_drag_take(&x, &y);
    if (moved == 1) platform_files_dragged(web_pixels(x, state_ptr->canvas_left), web_pixels(y, state_ptr->canvas_top));
    else if (moved == 2) platform_files_drag_ended();

    const int length = web_drop_length();
    if (length <= 0) return;
    char* paths = malloc((size_t)length);
    if (!paths) return;
    web_drop_take(paths, (u32)length, &x, &y);
    platform_files_drop_begin();
    for (const char* path = paths; path < paths + length; path += strlen(path) + 1) platform_files_drop_add(path, (u32)strlen(path));
    platform_files_drop_finish(web_pixels(x, state_ptr->canvas_left), web_pixels(y, state_ptr->canvas_top));
    free(paths);
}
//END Web files dragged onto the page

static E_KEYS translate_keycode(DOM_PK_CODE_TYPE keycode);
typedef enum E_WEB_KEY_STATE {
    WEB_KEY_PRESSED = 0x02,
    WEB_KEY_DOWN = 0x03,
    WEB_KEY_UP = 0x04
} E_WEB_KEY_STATE;
//static inline const char *emscripten_event_type_to_string(int eventType) {
//  const char *events[] = { "(invalid)", "(none)", "keypress", "keydown", "keyup", "click", "mousedown", "mouseup", "dblclick", "mousemove", "wheel", "resize",
//    "scroll", "blur", "focus", "focusin", "focusout", "deviceorientation", "devicemotion", "orientationchange", "fullscreenchange", "pointerlockchange",
//    "visibilitychange", "touchstart", "touchend", "touchmove", "touchcancel", "gamepadconnected", "gamepaddisconnected", "beforeunload",
//    "batterychargingchange", "batterylevelchange", "webglcontextlost", "webglcontextrestored", "mouseenter", "mouseleave", "mouseover", "mouseout", "(invalid)" };
//  ++eventType;
//  if (eventType < 0) eventType = 0;
//  if (eventType >= sizeof(events)/sizeof(events[0])) eventType = sizeof(events)/sizeof(events[0])-1;
//  return events[eventType];
//}

int interpret_charcode_for_keyevent(int eventType, const EmscriptenKeyboardEvent *e) {
  // Only KeyPress events carry a charCode. For KeyDown and KeyUp events, these don't seem to be present yet, until later when the KeyDown
  // is transformed to KeyPress. Sometimes it can be useful to already at KeyDown time to know what the charCode of the resulting
  // KeyPress will be. The following attempts to do this:
  if (eventType == EMSCRIPTEN_EVENT_KEYPRESS && e->which) return e->which;
  if (e->charCode) return e->charCode;
  if (strlen(e->key) == 1) return (int)e->key[0];
  if (e->which) return e->which;
  return e->keyCode;
}

int number_of_characters_in_utf8_string(const char *str) {
  if (!str) return 0;
  int num_chars = 0;
  while (*str) {
    if ((*str++ & 0xC0) != 0x80) ++num_chars; // Skip all continuation bytes
  }
  return num_chars;
}

int emscripten_key_event_is_printable_character(const EmscriptenKeyboardEvent *keyEvent) {
  // Not sure if this is correct, but heuristically looks good. Improvements on corner cases welcome.
  return number_of_characters_in_utf8_string(keyEvent->key) == 1;
}

static f32 safe_area[4];  // left, top, right, bottom, in framebuffer pixels

f32 platform_display_scale_get(void) {
    return state_ptr ? (f32)state_ptr->pixel_ratio : 1.0f;
}

void platform_safe_area_get(f32* out_left, f32* out_top, f32* out_right, f32* out_bottom) {
    *out_left = safe_area[0];
    *out_top = safe_area[1];
    *out_right = safe_area[2];
    *out_bottom = safe_area[3];
}

// Sizes the canvas's drawing buffer to its displayed size, so nothing is stretched and mouse
// positions (CSS pixels, scaled by pixel_ratio) match framebuffer pixels.
static void canvas_fit(i32 fallback_width, i32 fallback_height) {
    f64 css_width = 0.0, css_height = 0.0;
    state_ptr->pixel_ratio = emscripten_get_device_pixel_ratio();
    if (state_ptr->pixel_ratio <= 0.0) state_ptr->pixel_ratio = 1.0;
    if (emscripten_get_element_css_size(web_canvas_name, &css_width, &css_height) == EMSCRIPTEN_RESULT_SUCCESS && css_width >= 1.0 && css_height >= 1.0) {
        state_ptr->width = (i32)(css_width * state_ptr->pixel_ratio + 0.5);
        state_ptr->height = (i32)(css_height * state_ptr->pixel_ratio + 0.5);
    } else {
        state_ptr->width = fallback_width;
        state_ptr->height = fallback_height;
    }
    emscripten_set_canvas_element_size(web_canvas_name, state_ptr->width, state_ptr->height);
    // Through locals: HEAPF64 needs 8-byte alignment, which the state block doesn't promise.
    f64 left = 0.0, top = 0.0;
    web_canvas_client_offset(&left, &top);
    state_ptr->canvas_left = left;
    state_ptr->canvas_top = top;
    web_safe_area_read(safe_area);
    for (u32 i = 0; i < 4; ++i) safe_area[i] *= (f32)state_ptr->pixel_ratio;
}

// Listened to on the window, so drags still track outside the canvas; positions are made
// relative to the canvas. Returns EM_FALSE so HTML UI panels keep working normally.
static void mouse_position_set(f64 client_x, f64 client_y) {
    if (mouse_locked) return;
    input_process_mouse_move((i32)((client_x - state_ptr->canvas_left) * state_ptr->pixel_ratio), (i32)((client_y - state_ptr->canvas_top) * state_ptr->pixel_ratio));
}

static EM_BOOL mouse_move_callback(int eventType, const EmscriptenMouseEvent *e, void *userData) {
    if (mouse_locked) {
        input_process_mouse_motion((f32)(e->movementX * state_ptr->pixel_ratio), (f32)(e->movementY * state_ptr->pixel_ratio));
        return EM_FALSE;
    }
    mouse_position_set(e->clientX, e->clientY);
    return EM_FALSE;
}

static EM_BOOL emscripten_mouse_button_callback(int eventType,const EmscriptenMouseEvent* e,void* userData) {
    b8 pressed = (eventType == EMSCRIPTEN_EVENT_MOUSEDOWN);
    E_BUTTONS mouse_button = BUTTON_MAX_BUTTONS;

    switch (e->button) {
        case 0:
            mouse_button = BUTTON_LEFT;
            break;
        case 1:
            mouse_button = BUTTON_MIDDLE;
            break;
        case 2:
            mouse_button = BUTTON_RIGHT;
            break;
    }

    if (mouse_button == BUTTON_MAX_BUTTONS) return EM_FALSE;
    input_process_button(mouse_button, pressed);
    // Presses come from the canvas only, so a press on an HTML panel never reaches the game.
    // Releases come from the window and stay unhandled, so the browser still sees them.
    return pressed ? EM_TRUE : EM_FALSE;
}

// On the canvas. A finger keeps sending there until it lifts, wherever it goes.
static bool touch_callback(int eventType, const EmscriptenTouchEvent* e, void* userData) {
    for (int i = 0; i < e->numTouches; ++i) {
        const EmscriptenTouchPoint* point = &e->touches[i];
        if (!point->isChanged) continue;
        const u32 id = (u32)point->identifier;
        const i16 x = (i16)((point->clientX - state_ptr->canvas_left) * state_ptr->pixel_ratio);
        const i16 y = (i16)((point->clientY - state_ptr->canvas_top) * state_ptr->pixel_ratio);
        switch (eventType) {
            case EMSCRIPTEN_EVENT_TOUCHSTART: platform_touch_pressed(id, x, y); break;
            case EMSCRIPTEN_EVENT_TOUCHMOVE: platform_touch_moved(id, x, y); break;
            case EMSCRIPTEN_EVENT_TOUCHEND: platform_touch_released(id); break;
            case EMSCRIPTEN_EVENT_TOUCHCANCEL: platform_touch_cancelled(id); break;
        }
    }
    // Handled: no scrolling or zooming of the page, and no mouse events made from it.
    return true;
}

//START Web touchpad pinch
// Safari has its own events for it, which also tell the angle and the end. It sends them for
// fingers on a screen too: those arrive as touches already. Over HTML panels, web/ui_dom.js passes
// on what is for a widget that zooms, by sending the same events to the canvas.
EM_JS(void, web_pinch_init, (const char* selector), {
    const pinch = Module["ywPinch"] = { queue: [], scale: 1, rotation: 0, active: false };
    const canvas = document.querySelector(UTF8ToString(selector));
    if (!canvas || !("ongesturestart" in window)) return;
    const add = (type, e) => {
        e.preventDefault();
        if (navigator.maxTouchPoints > 0) return;
        if (type === 0) {
            pinch.scale = 1;
            pinch.rotation = 0;
        }
        pinch.active = type !== 2;
        const scale = e.scale > 0 ? e.scale : pinch.scale;
        pinch.queue.push([type, scale / pinch.scale, e.rotation - pinch.rotation, e.clientX, e.clientY]);
        pinch.scale = scale;
        pinch.rotation = e.rotation;
    };
    canvas.addEventListener("gesturestart", (e) => add(0, e));
    canvas.addEventListener("gesturechange", (e) => add(1, e));
    canvas.addEventListener("gestureend", (e) => add(2, e));
})

// The next event's type, or -1: none. The angle is in degrees, clockwise.
EM_JS(int, web_pinch_take, (f64* out_scale, f64* out_rotation, f64* out_x, f64* out_y), {
    const pinch = Module["ywPinch"];
    if (!pinch || !pinch.queue.length) return -1;
    const [type, scale, rotation, x, y] = pinch.queue.shift();
    HEAPF64[out_scale >> 3] = scale;
    HEAPF64[out_rotation >> 3] = rotation;
    HEAPF64[out_x >> 3] = x;
    HEAPF64[out_y >> 3] = y;
    return type;
})

EM_JS(int, web_pinch_is_active, (void), {
    return Module["ywPinch"].active ? 1 : 0;
})

static void web_pinch_pump(void) {
    f64 scale, rotation, x, y;
    int type;
    while ((type = web_pinch_take(&scale, &rotation, &x, &y)) >= 0) {
        mouse_position_set(x, y);
        if (type == 0) input_process_touchpad_pinch_began();
        input_process_touchpad_pinch_moved(0.0f, 0.0f, (f32)scale, deg_to_rad((f32)rotation));
        if (type == 2) input_process_touchpad_pinch_ended(false);
    }
    platform_pinch_update();
}
//END Web touchpad pinch

// The real key. The engine doesn't hear of it while an HTML UI element has focus.
static b8 control_held;

// On the canvas. web/ui_dom.js also sends it what is for a widget that zooms in an HTML panel.
static EM_BOOL wheel_callback(int eventType, const EmscriptenWheelEvent *e, void *userData) {
    mouse_position_set(e->mouse.clientX, e->mouse.clientY);
    // Other browsers send a touchpad pinch as a wheel with Ctrl: 100 times the logarithm of the zoom.
    if (e->deltaMode == DOM_DELTA_PIXEL && platform_pinch_is_wheel(e->mouse.ctrlKey && !control_held)) {
        // Safari's own events come first, should it send both.
        if (web_pinch_is_active()) return EM_TRUE;
        platform_pinch_zoomed(expf((f32)(-e->deltaY * 0.01)));
        return EM_TRUE;
    }

    // Browsers don't tell a wheel from a touchpad. A wheel's step is about 100 pixels or 3 lines.
    f64 step = e->deltaMode == DOM_DELTA_PIXEL ? 100.0 : e->deltaMode == DOM_DELTA_LINE ? 3.0 : 0.125;
    // Down is positive there.
    input_process_mouse_wheel((f32)(e->deltaX / step), (f32)(-e->deltaY / step));

    // Return EM_TRUE to prevent the browser from scrolling the whole page
    return EM_TRUE;
}

// The codepoint of a one-character UTF-8 string ("a", "ب"), or 0 for key names like "Enter".
static u32 single_codepoint(const char* s) {
    const u8* b = (const u8*)s;
    u32 cp, n;
    if (b[0] < 0x80) { cp = b[0]; n = 1; }
    else if ((b[0] & 0xE0) == 0xC0) { cp = b[0] & 0x1F; n = 2; }
    else if ((b[0] & 0xF0) == 0xE0) { cp = b[0] & 0x0F; n = 3; }
    else if ((b[0] & 0xF8) == 0xF0) { cp = b[0] & 0x07; n = 4; }
    else return 0;
    for (u32 i = 1; i < n; ++i) {
        if ((b[i] & 0xC0) != 0x80) return 0;
        cp = (cp << 6) | (b[i] & 0x3F);
    }
    return b[n] == 0 ? cp : 0;
}

bool key_callback(int eventType, const EmscriptenKeyboardEvent *e, void *userData) {
    int dom_pk_code = emscripten_compute_dom_pk_code(e->code);
    E_KEYS key = translate_keycode(dom_pk_code);
    b8 pressed = (eventType == EMSCRIPTEN_EVENT_KEYDOWN);
    control_held = e->ctrlKey;
    // While an HTML UI element has focus, key presses are its (typing, Enter on a button), except F1 to F24, which do
    // nothing there. Releases still go through, so no key stays held in the engine.
    if (pressed && web_ui_has_focus() && !(key >= KEY_F1 && key <= KEY_F24)) return 0;
    // Browser repeats are dropped: the engine times repeats itself.
    if (pressed && e->repeat) return 0;
    // Pass to the input subsystem for processing.
    input_process_key(key, pressed);
    // Text for engine-drawn text boxes. (HTML text boxes are real <input>s with the browser's
    // IME.) Ctrl/Meta shortcuts don't type; AltGr (Ctrl+Alt) does.
    if (pressed && (!e->ctrlKey || e->altKey) && !e->metaKey) {
        u32 codepoint = single_codepoint(e->key);
        if (codepoint) input_process_char(codepoint);
    }
  //printf("%s, key: \"%s\" (printable: %s), code: \"%s\" = %s (%d), location: %i,%s%s%s%s repeat: %d, locale: \"%s\", char: \"%s\", charCode: %u (interpreted: %d), keyCode: %s(%u), which: %u\n",
  //  emscripten_event_type_to_string(eventType), e->key, emscripten_key_event_is_printable_character(e) ? "true" : "false", e->code,
  //  emscripten_dom_pk_code_to_string(dom_pk_code), dom_pk_code, e->location,
  //  e->ctrlKey ? " CTRL" : "", e->shiftKey ? " SHIFT" : "", e->altKey ? " ALT" : "", e->metaKey ? " META" : "",
  //  e->repeat, e->locale, e->charValue, e->charCode, interpret_charcode_for_keyevent(eventType, e), emscripten_dom_vk_to_string(e->keyCode), e->keyCode, e->which);

    return 0;
}

// The page lost focus (another window or tab): key releases won't reach it.
static bool blur_callback(int eventType, const EmscriptenFocusEvent *e, void *userData) {
    control_held = false;
    platform_window_focus_changed(0, false);
    input_process_focus_lost();
    return false;
}

static bool focus_callback(int eventType, const EmscriptenFocusEvent *e, void *userData) {
    platform_window_focus_changed(0, true);
    input_process_focus_gained();
    return false;
}

bool resize_callback(int eventType, const EmscriptenUiEvent *e, void *userData) {
    //printf("%s, detail: %d, document.body.client size: (%d,%d), window.inner size: (%d,%d), scrollPos: (%d, %d)\n",
    //emscripten_event_type_to_string(eventType), e->detail, e->documentBodyClientWidth, e->documentBodyClientHeight,
    //e->windowInnerWidth, e->windowInnerHeight, e->scrollTop, e->scrollLeft);

    canvas_fit(state_ptr->width, state_ptr->height);
    platform_window_resized(0, (u32)state_ptr->width, (u32)state_ptr->height, platform_display_scale_get());

  return 0;
}

b8 platform_system_startup(u64 *memory_requirement, void *state, void *config) {
    PLATFORM_SYSTEM_CONFIG* typed_config = (PLATFORM_SYSTEM_CONFIG*)config;
    *memory_requirement = sizeof(PLATFORM_STATE);
    if (state == 0) {
        return true;
    }
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wpedantic"
    // For testing purposes, rename the canvas on the page to some arbitrary ID.
    EM_ASM(document.getElementById('canvas').id = "RenderingSurface");
#pragma clang diagnostic pop
    // in web it is started already
    state_ptr = state;
    platform_windows_start(0);
    web_clipboard_init();
    web_drop_init();
    // Get the canvas element
    PRINT_DEBUG("Web Platform system startup");
    canvas_fit(typed_config->width, typed_config->height);
    EMSCRIPTEN_RESULT result = emscripten_get_canvas_element_size(web_canvas_name, &state_ptr->width, &state_ptr->height);
    PRINT_INFO("canvas width: %i, height: %i", state_ptr->width, state_ptr->height);
    if (result != EMSCRIPTEN_RESULT_SUCCESS) {
        return false;
    }

    emscripten_set_keydown_callback(EMSCRIPTEN_EVENT_TARGET_WINDOW, 0, EM_TRUE, key_callback);
    emscripten_set_keyup_callback(EMSCRIPTEN_EVENT_TARGET_WINDOW, 0, EM_TRUE, key_callback);
    emscripten_set_blur_callback(EMSCRIPTEN_EVENT_TARGET_WINDOW, 0, false, blur_callback);
    emscripten_set_focus_callback(EMSCRIPTEN_EVENT_TARGET_WINDOW, 0, false, focus_callback);
    emscripten_set_resize_callback(EMSCRIPTEN_EVENT_TARGET_WINDOW, 0, false, resize_callback);

    // Moves and releases on the window, so drags that leave the canvas still track and end.
    emscripten_set_mousemove_callback(EMSCRIPTEN_EVENT_TARGET_WINDOW, 0, EM_TRUE, mouse_move_callback);
    emscripten_set_mouseup_callback(EMSCRIPTEN_EVENT_TARGET_WINDOW, NULL, EM_TRUE, emscripten_mouse_button_callback);

    // Presses and the wheel on the canvas only: over an HTML UI panel they belong to the panel
    // (clicks, text selection, scrolling).
    emscripten_set_wheel_callback(web_canvas_name, 0, EM_TRUE, wheel_callback);
    emscripten_set_touchstart_callback(web_canvas_name, NULL, true, touch_callback);
    emscripten_set_touchmove_callback(web_canvas_name, NULL, true, touch_callback);
    emscripten_set_touchend_callback(web_canvas_name, NULL, true, touch_callback);
    emscripten_set_touchcancel_callback(web_canvas_name, NULL, true, touch_callback);
    emscripten_set_mousedown_callback(web_canvas_name, NULL, EM_TRUE, emscripten_mouse_button_callback);
    web_pinch_init(web_canvas_name);
    web_pen_init();

    // Fire initial resize event
    platform_window_resized(0, (u32)state_ptr->width, (u32)state_ptr->height, platform_display_scale_get());
    return true;
}

void platform_system_shutdown(void* platform_state){
    platform_windows_stop();
}

b8 platform_pump_messages(void){
    web_clipboard_pump();
    web_drop_pump();
    web_pinch_pump();
    web_pen_pump();
    return true;
}

void* platform_allocate(u64 size, b8 aligned) {
    return malloc(size);
}
void platform_free(void* block, b8 aligned) {
    free(block);
}
void* platform_zero_memory(void* block, u64 size) {
    return memset(block, 0, size);
}
void* platform_copy_memory(void* dest, const void* source, u64 size) {
    return memcpy(dest, source, size);
}
void* platform_set_memory(void* dest, i32 value, u64 size) {
    return memset(dest, value, size);
}

void platform_console_write(const char* message, u8 colour) {
    // ERROR,WARN,INFO,DEBUG,TRACE
    const char* colour_strings[] = {"1;31", "1;33", "1;32", "1;34", "1;30"};
    printf("\033[%sm%s\033[0m", colour_strings[colour], message);
}

f64 platform_get_absolute_time(void){
    ysim_tick_guard_check("platform_get_absolute_time", "the fixed tick index or fixed_dt");
    return emscripten_get_now() * 0.001;
}

void platform_sleep(u64 ms){
    PRINT_WARNING("platform_sleep is not supported!");
    //emscripten_sleep(ms);
}

i32 platform_get_processor_count(void) {
    // Returns the number of logical processors (navigator.hardwareConcurrency)
    return emscripten_num_logical_cores();
}

// Key translation
static E_KEYS translate_keycode(DOM_PK_CODE_TYPE keycode) {
    switch (keycode) {
        case DOM_PK_BACKSPACE:
            return KEY_BACKSPACE;
        case DOM_PK_ENTER:
            return KEY_ENTER;
        case DOM_PK_TAB:
            return KEY_TAB;
            //case XK_Shift: return KEY_SHIFT;
            //case XK_Control: return KEY_CONTROL;

        case DOM_PK_PAUSE:
            return KEY_PAUSE;
        case DOM_PK_CAPS_LOCK:
            return KEY_CAPITAL;

        case DOM_PK_ESCAPE:
            return KEY_ESCAPE;

            // Not supported
            // case : return KEY_CONVERT;
            // case : return KEY_NONCONVERT;
            // case : return KEY_ACCEPT;

        //case XK_Mode_switch:
        //    return KEY_MODECHANGE;

        case DOM_PK_SPACE:
            return KEY_SPACE;
        //case XK_Prior:
        //    return KEY_PRIOR;
        //case XK_Next:
        //    return KEY_NEXT;
        case DOM_PK_END:
            return KEY_END;
        case DOM_PK_HOME:
            return KEY_HOME;
        case DOM_PK_ARROW_LEFT:
            return KEY_LEFT;
        case DOM_PK_ARROW_UP:
            return KEY_UP;
        case DOM_PK_ARROW_RIGHT:
            return KEY_RIGHT;
        case DOM_PK_ARROW_DOWN:
            return KEY_DOWN;
        case DOM_PK_MEDIA_SELECT:
            return KEY_SELECT;
        case DOM_PK_PRINT_SCREEN:
            return KEY_PRINT;
        //case XK_Execute:
        //    return KEY_EXECUTE;
        // case XK_snapshot: return KEY_SNAPSHOT; // not supported
        case DOM_PK_INSERT:
            return KEY_INSERT;
        case DOM_PK_DELETE:
            return KEY_DELETE;
        case DOM_PK_HELP:
            return KEY_HELP;

        case DOM_PK_META_LEFT:
            return KEY_LSUPER;
        case DOM_PK_META_RIGHT:
            return KEY_RSUPER;
        case DOM_PK_CONTEXT_MENU:
            return KEY_APPS;

            // case XK_sleep: return KEY_SLEEP; //not supported

        case DOM_PK_NUMPAD_0:
            return KEY_NUMPAD0;
        case DOM_PK_NUMPAD_1:
            return KEY_NUMPAD1;
        case DOM_PK_NUMPAD_2:
            return KEY_NUMPAD2;
        case DOM_PK_NUMPAD_3:
            return KEY_NUMPAD3;
        case DOM_PK_NUMPAD_4:
            return KEY_NUMPAD4;
        case DOM_PK_NUMPAD_5:
            return KEY_NUMPAD5;
        case DOM_PK_NUMPAD_6:
            return KEY_NUMPAD6;
        case DOM_PK_NUMPAD_7:
            return KEY_NUMPAD7;
        case DOM_PK_NUMPAD_8:
            return KEY_NUMPAD8;
        case DOM_PK_NUMPAD_9:
            return KEY_NUMPAD9;
        case DOM_PK_NUMPAD_MULTIPLY:
            return KEY_MULTIPLY;
        case DOM_PK_NUMPAD_ADD:
            return KEY_ADD;
        //case XK_KP_Separator:
        //    return KEY_SEPARATOR;
        case DOM_PK_NUMPAD_SUBTRACT:
            return KEY_SUBTRACT;
        case DOM_PK_NUMPAD_DECIMAL:
            return KEY_DECIMAL;
        case DOM_PK_NUMPAD_DIVIDE:
            return KEY_DIVIDE;
        case DOM_PK_F1:
            return KEY_F1;
        case DOM_PK_F2:
            return KEY_F2;
        case DOM_PK_F3:
            return KEY_F3;
        case DOM_PK_F4:
            return KEY_F4;
        case DOM_PK_F5:
            return KEY_F5;
        case DOM_PK_F6:
            return KEY_F6;
        case DOM_PK_F7:
            return KEY_F7;
        case DOM_PK_F8:
            return KEY_F8;
        case DOM_PK_F9:
            return KEY_F9;
        case DOM_PK_F10:
            return KEY_F10;
        case DOM_PK_F11:
            return KEY_F11;
        case DOM_PK_F12:
            return KEY_F12;
        case DOM_PK_F13:
            return KEY_F13;
        case DOM_PK_F14:
            return KEY_F14;
        case DOM_PK_F15:
            return KEY_F15;
        case DOM_PK_F16:
            return KEY_F16;
        case DOM_PK_F17:
            return KEY_F17;
        case DOM_PK_F18:
            return KEY_F18;
        case DOM_PK_F19:
            return KEY_F19;
        case DOM_PK_F20:
            return KEY_F20;
        case DOM_PK_F21:
            return KEY_F21;
        case DOM_PK_F22:
            return KEY_F22;
        case DOM_PK_F23:
            return KEY_F23;
        case DOM_PK_F24:
            return KEY_F24;

        case DOM_PK_NUM_LOCK:
            return KEY_NUMLOCK;
        case DOM_PK_SCROLL_LOCK:
            return KEY_SCROLL;

        case DOM_PK_NUMPAD_EQUAL:
            return KEY_NUMPAD_EQUAL;

        case DOM_PK_SHIFT_LEFT:
            return KEY_LSHIFT;
        case DOM_PK_SHIFT_RIGHT:
            return KEY_RSHIFT;
        case DOM_PK_CONTROL_LEFT:
            return KEY_LCONTROL;
        case DOM_PK_CONTROL_RIGHT:
            return KEY_RCONTROL;
        case DOM_PK_ALT_LEFT:
            return KEY_LALT;
        case DOM_PK_ALT_RIGHT:
            return KEY_RALT;

        case DOM_PK_SEMICOLON:
            return KEY_SEMICOLON;
        //case XK_plus:
        //    return KEY_PLUS;
        case DOM_PK_COMMA:
            return KEY_COMMA;
        case DOM_PK_MINUS:
            return KEY_MINUS;
        case DOM_PK_PERIOD:
            return KEY_PERIOD;
        case DOM_PK_SLASH:
            return KEY_SLASH;
        case DOM_PK_BACKQUOTE:
            return KEY_GRAVE;

        case DOM_PK_A:
            return KEY_A;
        case DOM_PK_B:
            return KEY_B;
        case DOM_PK_C:
            return KEY_C;
        case DOM_PK_D:
            return KEY_D;
        case DOM_PK_E:
            return KEY_E;
        case DOM_PK_F:
            return KEY_F;
        case DOM_PK_G:
            return KEY_G;
        case DOM_PK_H:
            return KEY_H;
        case DOM_PK_I:
            return KEY_I;
        case DOM_PK_J:
            return KEY_J;
        case DOM_PK_K:
            return KEY_K;
        case DOM_PK_L:
            return KEY_L;
        case DOM_PK_M:
            return KEY_M;
        case DOM_PK_N:
            return KEY_N;
        case DOM_PK_O:
            return KEY_O;
        case DOM_PK_P:
            return KEY_P;
        case DOM_PK_Q:
            return KEY_Q;
        case DOM_PK_R:
            return KEY_R;
        case DOM_PK_S:
            return KEY_S;
        case DOM_PK_T:
            return KEY_T;
        case DOM_PK_U:
            return KEY_U;
        case DOM_PK_V:
            return KEY_V;
        case DOM_PK_W:
            return KEY_W;
        case DOM_PK_X:
            return KEY_X;
        case DOM_PK_Y:
            return KEY_Y;
        case DOM_PK_Z:
            return KEY_Z;

        default:
            return 0;
    }
}

#include <pthread.h>
#include <errno.h>
#include <stdlib.h>

// Assuming these types are defined in your headers:
// b8, i32, u64, PFN_THREAD_START, YTHREAD, YMUTEX

// -------------------------------------------------------------------------
// THREADS
// -------------------------------------------------------------------------

b8 ythread_create(PFN_THREAD_START start_function_ptr, void* params, b8 auto_detach, YTHREAD* out_thread) {
    if (!start_function_ptr || !out_thread) {
        return false;
    }

    pthread_attr_t attr;
    pthread_attr_init(&attr);

    if (auto_detach) {
        // Better than manual detach: the thread cleans itself up immediately on exit.
        pthread_attr_setdetachstate(&attr, PTHREAD_CREATE_DETACHED);
    }

    // Emscripten uses a 32-bit integer for pthread_t in wasm32
    i32 result = pthread_create((pthread_t*)&out_thread->thread_id, &attr, (void* (*)(void*))start_function_ptr, params);
    pthread_attr_destroy(&attr);

    if (result != 0) {
        switch (result) {
            case EAGAIN:
                PRINT_ERROR("Failed to create thread: insufficient resources (check -s PTHREAD_POOL_SIZE).");
                break;
            default:
                PRINT_ERROR("Failed to create thread: errno=%i", result);
                break;
        }
        return false;
    }

    PRINT_DEBUG("Starting process on thread id: %lu", (unsigned long)out_thread->thread_id);

    // If joinable, we store the ID in internal_data so we can join/cancel later.
    if (!auto_detach) {
        out_thread->internal_data = platform_allocate(sizeof(pthread_t), false);
        *(pthread_t*)out_thread->internal_data = (pthread_t)out_thread->thread_id;
    } else {
        out_thread->internal_data = 0;
    }

    return true;
}

void ythread_destroy(YTHREAD* thread) {
    // In Emscripten, "destroying" a thread usually means joining or canceling.
    // If it's joinable, we should cancel and free.
    ythread_cancel(thread);
}

b8 ythread_join(YTHREAD* thread) {
    if (!thread || !thread->internal_data) {
        return false;
    }
    pthread_t t = *(pthread_t*)thread->internal_data;
    i32 result = pthread_join(t, 0);
    platform_free(thread->internal_data, false);
    thread->internal_data = 0;
    thread->thread_id = 0;
    if (result != 0) {
        PRINT_ERROR("Failed to join thread. errno=%i", result);
        return false;
    }
    return true;
}

void ythread_detach(YTHREAD* thread) {
    if (thread && thread->internal_data) {
        pthread_t t = *(pthread_t*)thread->internal_data;
        i32 result = pthread_detach(t);
        if (result != 0) {
            PRINT_ERROR("Failed to detach thread. errno=%i", result);
        }
        platform_free(thread->internal_data, false);
        thread->internal_data = 0;
    }
}

void ythread_cancel(YTHREAD* thread) {
    if (thread && thread->internal_data) {
        pthread_t t = *(pthread_t*)thread->internal_data;
        // Note: Emscripten support for pthread_cancel can be limited depending on sync points.
        pthread_cancel(t);

        platform_free(thread->internal_data, false);
        thread->internal_data = 0;
        thread->thread_id = 0;
    }
}

b8 ythread_is_active(YTHREAD* thread) {
    if (!thread) return false;
    // For joinable threads, internal_data exists.
    // For detached threads, we check if the ID is non-zero (though this is less reliable).
    return thread->internal_data != 0 || thread->thread_id != 0;
}

void ythread_sleep(YTHREAD* thread, u64 ms) {
    double start = emscripten_get_now();
    while (emscripten_get_now() - start < (double)ms) {
        // Do nothing, just loop.
        // This does NOT require Asyncify/JSPI.
    }
}

u64 platform_current_thread_id(void) {
    return (u64)pthread_self();
}

// -------------------------------------------------------------------------
// MUTEXES
// -------------------------------------------------------------------------

b8 ymutex_create(YMUTEX* out_mutex) {
    if (!out_mutex) return false;

    pthread_mutex_t* mutex = platform_allocate(sizeof(pthread_mutex_t), false);

    // Using default attributes. For recursion, use pthread_mutexattr_settype.
    i32 result = pthread_mutex_init(mutex, 0);
    if (result != 0) {
        PRINT_ERROR("Mutex creation failure! errno=%i", result);
        platform_free(mutex, false);
        return false;
    }

    out_mutex->internal_data = mutex;
    return true;
}

void ymutex_destroy(YMUTEX* mutex) {
    if (mutex && mutex->internal_data) {
        i32 result = pthread_mutex_destroy((pthread_mutex_t*)mutex->internal_data);
        if (result == EBUSY) {
            PRINT_ERROR("Unable to destroy mutex: mutex is locked.");
        }
        platform_free(mutex->internal_data, false);
        mutex->internal_data = 0;
    }
}

b8 ymutex_lock(YMUTEX* mutex) {
    if (!mutex || !mutex->internal_data) return false;

    i32 result = pthread_mutex_lock((pthread_mutex_t*)mutex->internal_data);
    if (result != 0) {
        // EDEADLK is common in Emscripten if you try to lock on the main thread
        // while a worker holds the lock.
        PRINT_ERROR("Mutex lock failed: errno=%i", result);
        return false;
    }
    return true;
}

b8 ymutex_unlock(YMUTEX* mutex) {
    if (!mutex || !mutex->internal_data) return false;

    i32 result = pthread_mutex_unlock((pthread_mutex_t*)mutex->internal_data);
    if (result != 0) {
        PRINT_ERROR("Mutex unlock failed: errno=%i", result);
        return false;
    }
    return true;
}

const char* platform_dynamic_library_extension(void) {
    return ".wasm";
}

const char* platform_dynamic_library_prefix(void) {
    return "";
}

b8 platform_dynamic_library_load(const char *name, DYNAMIC_LIBRARY *out_library) {
    if (!out_library) {
        return false;
    }
    yzero_memory(out_library, sizeof(DYNAMIC_LIBRARY));
    if (!name) {
        return false;
    }

    char filename[260];  // NOTE: same as Windows, for now.
    yzero_memory(filename, sizeof(char) * 260);

    const char *extension = platform_dynamic_library_extension();
    const char *prefix = platform_dynamic_library_prefix();

    string_format(filename, "%s%s%s", prefix, name, extension);

    void* library = dlopen(filename, RTLD_NOW | RTLD_GLOBAL);  // "libtestbed_lib_loaded.dylib"

    // try ../lib/ path
    if (!library) {
        yzero_memory(filename, sizeof(char) * 260);
        string_format(filename, "../lib/%s%s%s", prefix, name, extension);
        library = dlopen(filename, RTLD_NOW | RTLD_GLOBAL);  // "libtestbed_lib_loaded.dylib"
    }
    if (!library) {
        PRINT_ERROR("Error opening library: %s", dlerror());
        return false;
    }

    out_library->name = string_duplicate(name);
    out_library->filename = string_duplicate(filename);

    out_library->internal_data_size = 8;
    out_library->internal_data = library;

    out_library->functions = darray_create(DYNAMIC_LIBRARY_FUNCTION);

    return true;
}

b8 platform_dynamic_library_open(const char* path, DYNAMIC_LIBRARY* out_library, char* out_error, u64 error_size) {
    (void)path;
    *out_library = (DYNAMIC_LIBRARY){0};
    if (out_error) snprintf(out_error, error_size, "not on the web");
    return false;
}

b8 platform_dynamic_library_unload(DYNAMIC_LIBRARY *library) {
    if (!library) {
        return false;
    }

    if (!library->internal_data) {
        return false;
    }

    i32 result = dlclose(library->internal_data);
    if (result != 0) {  // Opposite of Windows, 0 means success.
        return false;
    }

    library->internal_data = 0;

    if (library->name) {
        yfree((void *)library->name);
    }

    if (library->filename) {
        yfree((void *)library->filename);
    }

    if (library->functions) {
        u32 count = darray_length(library->functions);
        for (u32 i = 0; i < count; ++i) {
            DYNAMIC_LIBRARY_FUNCTION *f = &library->functions[i];
            if (f->name) {
                yfree((void *)f->name);
            }
        }

        darray_destroy(library->functions);
        library->functions = 0;
    }

    yzero_memory(library, sizeof(DYNAMIC_LIBRARY));

    return true;
}

b8 platform_dynamic_library_load_function(const char *name, DYNAMIC_LIBRARY *library) {
    if (!name || !library) {
        return false;
    }

    if (!library->internal_data) {
        return false;
    }

    void *f_addr = dlsym(library->internal_data, name);
    if (!f_addr) {
        return false;
    }

    DYNAMIC_LIBRARY_FUNCTION f = {0};
    f.pfn = f_addr;
    f.name = string_duplicate(name);
    darray_push(library->functions, f);

    return true;
}

E_PLATFORM_ERROR_CODE platform_copy_file(const char *source, const char *dest, b8 overwrite_if_exists) {
    return PLATFORM_ERROR_UNSUPPORTED;
}

b8 platform_watch_file(const char *file_path, u32 *out_watch_id) {
    if (out_watch_id) *out_watch_id = INVALID_ID;
    return false;
}

b8 platform_unwatch_file(u32 watch_id) {
    return false;
}

// static void platform_update_watches(void) {

// }

#endif // defined(YPLATFORM_WEB)
