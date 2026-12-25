// Shows the settings panel as a small device would: 320x240 pixels in RGB565, painted without a GPU by
// ui_paint_software.h, with the UI's library for small programs and 64 KB of memory. Linux with X11 or XWayland.
//
//     zig build ui-window
//
// The mouse is the finger. L changes the language, O outlines what was painted, S changes the size, Q ends it.

#include "ui_standalone.h"

#include "ui/ui_paint_software.h"
#include "ui/ui_text_box.h"
#include "ui/ui_widgets.h"

#include <X11/Xlib.h>
#include <X11/Xutil.h>
#include <X11/keysym.h>
#include <dlfcn.h>
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#define WIDTH 320
#define HEIGHT 240
#define STRIP_ROWS 16
#define MAX_SCALE 4
#define OUTLINE_SECONDS 0.4

extern const UI_FONT_DATA test_font;

//START The display of the device
static u16 strips[2][WIDTH * STRIP_ROWS];
static u16 display[HEIGHT][WIDTH];

static void display_send(void* user_data, UI_PIXEL_RECT area, const void* pixels) {
    (void)user_data;
    const u32 w = (u32)(area.x1 - area.x0);
    for (i32 y = area.y0; y < area.y1; ++y) memcpy(&display[y][area.x0], (const u16*)pixels + (u32)(y - area.y0) * w, w * 2);
}
//END The display of the device

//START The UI
static UI_CONTEXT context;
static UI_MEMORY memory;
static LINEAR_ALLOCATOR scratch;
static UI_SOFTWARE_PAINTER painter;
static struct UI_FONTS* fonts;
static f32 volume = 0.5f;
static u32 clicks;
static b8 is_arabic;

static const char* const texts[2][5] = {
    {"Settings", "Volume##volume", "Apply", "This paragraph is long enough that it wraps to several lines on a small display.", 0},
    {"الإعدادات", "مستوى الصوت##volume", "تطبيق", "هذه الفقرة طويلة بما يكفي لتمتد على عدة أسطر في شاشة صغيرة، وفيها كلمة English أيضًا.", 0},
};

static Vector2 measure(void* user_data, const UI_TEXT_DESC* text, f32 max_width) {
    (void)user_data;
    return ui_text_box_measure(fonts, text, 1.0f, max_width, &scratch);
}

static b8 ui_start(void) {
    static _Alignas(16) u8 block[80 * 1024];  // 64-bit programs need a little more
    static const UI_HOST_API host = {.texture_create = ui_software_texture_create, .texture_update = ui_software_texture_update, .texture_destroy = ui_software_texture_destroy};
    if (!ui_memory_create(&(UI_MEMORY_CONFIG){.block = block, .block_size = sizeof(block)}, &memory)) return false;
    fonts = ui_fonts_create(&host, &(UI_FONTS_CONFIG){.memory = &memory, .kerning_capacity = 64, .glyph_capacity = 32, .alpha_textures = true, .data_texture_create = ui_software_font_texture_create});
    ui_fonts_data_family_add(fonts, (const UI_FONT_DATA*[]){&test_font}, 1);
    ui_memory_arena_create(&memory, 24 * 1024, &scratch);
    for (u32 language = 0; language < 2; ++language) {
        for (const char* const* text = texts[language]; *text; ++text) {
            ui_text_box_prepare(fonts, &(UI_TEXT_DESC){.text = *text, .length = (u32)strlen(*text), .font_size = ui_theme_get()->font_size}, 1.0f, &scratch);
        }
    }
    const UI_SOFTWARE_CONFIG config = {.memory = &memory, .width = WIDTH, .height = HEIGHT, .format = &ui_pixels_rgb565, .buffers = {strips[0], strips[1]}, .buffer_size = sizeof(strips[0]),
                                       .send = display_send, .command_memory = 2048, .parts = 32};
    if (!ui_context_create(&(UI_CONFIG){.max_boxes = 16, .frame_memory_size = 1024, .paste_capacity = UI_CAPACITY_NONE, .undo_capacity = UI_CAPACITY_NONE, .memory = &memory, .measure_text = measure}, &context) ||
        !ui_software_create(&config, &painter)) return false;
    ui_context_set_current(&context);
    ui_memory_lock(&memory, true);
    return true;
}

static void panel_build(void) {
    const char* const* text = texts[is_arabic];
    UI_BOX* panel = ui_panel_begin("settings", 0);
    panel->size[0] = UI_FIXED(WIDTH);
    panel->layout.direction = is_arabic ? UI_DIRECTION_RTL : UI_DIRECTION_LTR;
    ui_label(text[0]);
    ui_slider(text[1], &volume, 0.0f, 1.0f);
    if (ui_button(text[2])) clicks++;
    ui_paragraph(text[3]);
    ui_panel_end();
}

static void frame(const UI_INPUT* input) {
    ui_input_set(input);
    ui_fonts_frame_begin(fonts);
    ui_begin_frame(WIDTH, HEIGHT);
    panel_build();
    ui_end_frame();
    ui_software_draw(&painter, &context, &(UI_DRAW_CONFIG){.fonts = fonts, .text_arena = &scratch});
    ui_fonts_frame_end(fonts);
}
//END The UI

//START The window. X11 is loaded while running, so that nothing has to be installed for building
#define X11_FUNCTIONS(X) \
    X(XOpenDisplay) X(XCloseDisplay) X(XCreateSimpleWindow) X(XStoreName) X(XSelectInput) X(XMapWindow) X(XPending) X(XNextEvent) X(XLookupKeysym) X(XCreateImage) \
    X(XPutImage) X(XFlush) X(XInternAtom) X(XSetWMProtocols) X(XResizeWindow) X(XSetForeground) X(XDrawRectangle)
#define DECLARE(name) static __typeof__(&name) p_##name;
X11_FUNCTIONS(DECLARE)

static b8 x11_load(void) {
    void* library = dlopen("libX11.so.6", RTLD_NOW);
    b8 ok = library != 0;
#define LOAD(name) \
    if (ok) *(void**)&p_##name = dlsym(library, #name); \
    ok = ok && p_##name;
    X11_FUNCTIONS(LOAD)
    return ok;
}

static f64 seconds(void) {
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (f64)t.tv_sec + (f64)t.tv_nsec * 1.0e-9;
}
//END The window

int main(void) {
    Display* x = x11_load() ? p_XOpenDisplay(0) : 0;
    if (!x) {
        printf("ui-window needs X11 or XWayland.\n");
        return 1;
    }
    if (!ui_start()) return 1;
    i32 scale = 2;
    const int screen = DefaultScreen(x);
    Window window = p_XCreateSimpleWindow(x, RootWindow(x, screen), 0, 0, WIDTH * 2, HEIGHT * 2, 0, 0, 0);
    p_XStoreName(x, window, "Settings");
    p_XSelectInput(x, window, ExposureMask | KeyPressMask | ButtonPressMask | ButtonReleaseMask | PointerMotionMask | LeaveWindowMask);
    Atom closed = p_XInternAtom(x, "WM_DELETE_WINDOW", False);
    p_XSetWMProtocols(x, window, &closed, 1);
    p_XMapWindow(x, window);
    static u32 shown[HEIGHT * MAX_SCALE * WIDTH * MAX_SCALE];
    XImage* image = p_XCreateImage(x, DefaultVisual(x, screen), (unsigned)DefaultDepth(x, screen), ZPixmap, 0, (char*)shown, WIDTH * MAX_SCALE, HEIGHT * MAX_SCALE, 32, 0);
    if (!image || image->bits_per_pixel != 32) {
        printf("ui-window needs a screen with 32 bits per pixel.\n");
        return 1;
    }

    UI_POINTER mouse = {.id = 1};
    b8 is_inside = false, is_running = true, has_outlines = false, is_dirty = true;
    UI_SOFTWARE_STATS outlined = {0};
    f64 outlined_until = 0.0, last = seconds();
    while (is_running) {
        // Sleeps until there is input, or the UI moves by itself.
        const f64 delay = ui_next_frame_delay(), left = outlined_until - seconds();
        struct pollfd wait = {.fd = ConnectionNumber(x), .events = POLLIN};
        if (!p_XPending(x)) poll(&wait, 1, is_dirty ? 0 : delay <= 0.0 ? 16 : left > 0.0 ? (int)(left * 1000.0) + 1 : delay < 1000.0 ? (int)(delay * 1000.0) + 1 : -1);
        while (p_XPending(x)) {
            XEvent event;
            p_XNextEvent(x, &event);
            if (event.type == Expose) is_dirty = true;
            if (event.type == ClientMessage && (Atom)event.xclient.data.l[0] == closed) is_running = false;
            if (event.type == LeaveNotify) is_inside = mouse.buttons != 0;
            if (event.type == MotionNotify || event.type == ButtonPress || event.type == ButtonRelease) {
                is_inside = true;
                mouse.position = event.type == MotionNotify ? (Vector2){{{(f32)event.xmotion.x / (f32)scale, (f32)event.xmotion.y / (f32)scale}}} : (Vector2){{{(f32)event.xbutton.x / (f32)scale, (f32)event.xbutton.y / (f32)scale}}};
            }
            if ((event.type == ButtonPress || event.type == ButtonRelease) && event.xbutton.button == Button1) {
                mouse.buttons = event.type == ButtonPress ? UI_POINTER_BUTTON_LEFT : 0;
                break;  // a quick click needs a frame for each half
            }
            if (event.type != KeyPress) continue;
            const KeySym key = p_XLookupKeysym(&event.xkey, 0);
            if (key == XK_q || key == XK_Escape) is_running = false;
            if (key == XK_l) is_arabic = !is_arabic;
            if (key == XK_o) has_outlines = !has_outlines;
            if (key == XK_s) {
                scale = scale % MAX_SCALE + 1;
                p_XResizeWindow(x, window, (unsigned)(WIDTH * scale), (unsigned)(HEIGHT * scale));
            }
            is_dirty = true;
        }

        const f64 now = seconds();
        UI_INPUT input = {.pointer_count = is_inside, .delta_time = (f32)(now - last)};
        if (input.delta_time > 0.05f) input.delta_time = 0.05f;
        input.pointers[0] = mouse;
        last = now;
        frame(&input);
        if (painter.stats.area_count) {
            outlined = painter.stats;
            outlined_until = now + OUTLINE_SECONDS;
            char title[160];
            snprintf(title, sizeof(title), "Settings: %u of %u pixels painted, %u clicks, %u KB of memory", outlined.pixel_count, WIDTH * HEIGHT, clicks, (u32)((memory.peak + sizeof(context) + sizeof(painter)) / 1024));
            p_XStoreName(x, window, title);
            is_dirty = true;
        } else if (outlined_until > 0.0 && now >= outlined_until) {
            outlined_until = 0.0;
            is_dirty = true;
        }
        if (!is_dirty) continue;
        is_dirty = false;
        for (i32 y = 0; y < HEIGHT * scale; ++y) {
            for (i32 at = 0; at < WIDTH * scale; ++at) {
                const u32 v = display[y / scale][at / scale], r = v >> 11, g = v >> 5 & 63, b = v & 31;
                shown[y * WIDTH * MAX_SCALE + at] = (r << 3 | r >> 2) << 16 | (g << 2 | g >> 4) << 8 | (b << 3 | b >> 2);
            }
        }
        const GC gc = DefaultGC(x, screen);
        p_XPutImage(x, window, gc, image, 0, 0, 0, 0, (unsigned)(WIDTH * scale), (unsigned)(HEIGHT * scale));
        if (has_outlines && outlined_until > 0.0) {
            p_XSetForeground(x, gc, 0xFFD020);
            for (u32 i = 0; i < outlined.area_count; ++i) {
                const UI_PIXEL_RECT a = outlined.areas[i];
                p_XDrawRectangle(x, window, gc, a.x0 * scale, a.y0 * scale, (unsigned)((a.x1 - a.x0) * scale - 1), (unsigned)((a.y1 - a.y0) * scale - 1));
            }
        }
        p_XFlush(x);
    }
    p_XCloseDisplay(x);
    return 0;
}
