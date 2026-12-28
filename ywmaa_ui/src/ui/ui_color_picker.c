#include "ui_color_picker.h"
#include "ui_widgets_internal.h"
#include "core/ymemory.h"
#include "core/ystring.h"

static f32 clamp01(f32 x) {
    if (x < 0.0f) return 0.0f;
    if (x > 1.0f) return 1.0f;
    return x;
}

static f32 abs_f32(f32 x) {
    return x < 0.0f ? -x : x;
}

static f32 wrap_hue(f32 h) {
    while (h < 0.0f) h += 360.0f;
    while (h >= 360.0f) h -= 360.0f;
    return h;
}

static b8 colors_close(Color a, Color b) {
    const f32 eps = 1e-4f;
    return abs_f32(a.r - b.r) <= eps &&
           abs_f32(a.g - b.g) <= eps &&
           abs_f32(a.b - b.b) <= eps &&
           abs_f32(a.a - b.a) <= eps;
}

static i32 hex_digit_value(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return 10 + (c - 'a');
    if (c >= 'A' && c <= 'F') return 10 + (c - 'A');
    return -1;
}

static char hex_digit_char(u32 v) {
    static const char digits[] = "0123456789ABCDEF";
    return digits[v & 0xFu];
}

static u32 float_to_byte(f32 x) {
    f32 c = clamp01(x) * 255.0f + 0.5f;
    u32 b = (u32)c;
    return b > 255u ? 255u : b;
}

//START Color conversion helpers
void ui_color_rgb_to_hsv(Color rgba, f32* out_h, f32* out_s, f32* out_v) {
    f32 r = clamp01(rgba.r);
    f32 g = clamp01(rgba.g);
    f32 b = clamp01(rgba.b);
    f32 max_c = r > g ? (r > b ? r : b) : (g > b ? g : b);
    f32 min_c = r < g ? (r < b ? r : b) : (g < b ? g : b);
    f32 delta = max_c - min_c;

    f32 h = 0.0f;
    if (delta > 1e-6f) {
        if (max_c == r) {
            h = 60.0f * ((g - b) / delta);
        } else if (max_c == g) {
            h = 60.0f * (((b - r) / delta) + 2.0f);
        } else {
            h = 60.0f * (((r - g) / delta) + 4.0f);
        }
        h = wrap_hue(h);
    }

    f32 s = max_c > 1e-6f ? (delta / max_c) : 0.0f;
    if (out_h) *out_h = h;
    if (out_s) *out_s = clamp01(s);
    if (out_v) *out_v = clamp01(max_c);
}

Color ui_color_hsv_to_rgb(f32 h, f32 s, f32 v, f32 a) {
    h = wrap_hue(h);
    s = clamp01(s);
    v = clamp01(v);
    a = clamp01(a);

    f32 c = v * s;
    f32 sector = h / 60.0f;
    f32 frac = sector;
    while (frac >= 2.0f) frac -= 2.0f;
    f32 x = c * (1.0f - abs_f32(frac - 1.0f));
    f32 m = v - c;

    f32 r = 0.0f, g = 0.0f, b = 0.0f;
    if (sector < 1.0f) {
        r = c; g = x; b = 0.0f;
    } else if (sector < 2.0f) {
        r = x; g = c; b = 0.0f;
    } else if (sector < 3.0f) {
        r = 0.0f; g = c; b = x;
    } else if (sector < 4.0f) {
        r = 0.0f; g = x; b = c;
    } else if (sector < 5.0f) {
        r = x; g = 0.0f; b = c;
    } else {
        r = c; g = 0.0f; b = x;
    }

    return (Color){{{r + m, g + m, b + m, a}}};
}

void ui_color_to_hex(Color rgba, char* out_buf, u32 capacity, b8 include_alpha) {
    if (!out_buf || capacity == 0) return;
    u32 needed = include_alpha ? 10u : 8u;  // "#RRGGBBAA\0" or "#RRGGBB\0"
    if (capacity < needed) {
        out_buf[0] = 0;
        return;
    }
    u32 r = float_to_byte(rgba.r);
    u32 g = float_to_byte(rgba.g);
    u32 b = float_to_byte(rgba.b);
    out_buf[0] = '#';
    out_buf[1] = hex_digit_char(r >> 4);
    out_buf[2] = hex_digit_char(r & 0xFu);
    out_buf[3] = hex_digit_char(g >> 4);
    out_buf[4] = hex_digit_char(g & 0xFu);
    out_buf[5] = hex_digit_char(b >> 4);
    out_buf[6] = hex_digit_char(b & 0xFu);
    if (include_alpha) {
        u32 a = float_to_byte(rgba.a);
        out_buf[7] = hex_digit_char(a >> 4);
        out_buf[8] = hex_digit_char(a & 0xFu);
        out_buf[9] = 0;
    } else {
        out_buf[7] = 0;
    }
}

b8 ui_color_from_hex(const char* hex, Color* out_rgba) {
    if (!hex || !out_rgba) return false;
    const char* p = hex;
    if (*p == '#') p++;
    u32 len = 0;
    while (p[len]) {
        if (hex_digit_value(p[len]) < 0) return false;
        len++;
    }
    if (len == 3) {
        i32 r = hex_digit_value(p[0]);
        i32 g = hex_digit_value(p[1]);
        i32 b = hex_digit_value(p[2]);
        *out_rgba = (Color){{{
            (f32)(r * 17) / 255.0f,
            (f32)(g * 17) / 255.0f,
            (f32)(b * 17) / 255.0f,
            1.0f
        }}};
        return true;
    }
    if (len == 6 || len == 8) {
        i32 r = (hex_digit_value(p[0]) << 4) | hex_digit_value(p[1]);
        i32 g = (hex_digit_value(p[2]) << 4) | hex_digit_value(p[3]);
        i32 b = (hex_digit_value(p[4]) << 4) | hex_digit_value(p[5]);
        i32 a = len == 8 ? ((hex_digit_value(p[6]) << 4) | hex_digit_value(p[7])) : 255;
        *out_rgba = (Color){{{
            (f32)r / 255.0f,
            (f32)g / 255.0f,
            (f32)b / 255.0f,
            (f32)a / 255.0f
        }}};
        return true;
    }
    return false;
}
//END Color conversion helpers

//START Color picker widget and window
static void sync_state_from_color(UI_COLOR_PICKER_STATE* state, Color c, b8 show_alpha) {
    f32 h = state->h, s = 0.0f, v = 0.0f;
    ui_color_rgb_to_hsv(c, &h, &s, &v);
    // Preserve hue when saturation or value drops to 0.
    if (s > 1e-4f && v > 1e-4f) {
        state->h = h;
    }
    state->s = s;
    state->v = v;
    state->a = clamp01(c.a);
    state->last_synced = (Color){{{clamp01(c.r), clamp01(c.g), clamp01(c.b), clamp01(c.a)}}};
    ui_color_to_hex(state->last_synced, state->hex_buf, sizeof(state->hex_buf), show_alpha);
    state->initialized = true;
}

static void draw_checkerboard(UI_PAINT_LIST* paint, f32 w, f32 h, f32 cell) {
    Color light = {{{0.72f, 0.72f, 0.72f, 1.0f}}};
    Color dark = {{{0.42f, 0.42f, 0.42f, 1.0f}}};
    ui_paint_rect(paint, 0.0f, 0.0f, w, h, 0.0f, light);
    u32 rows = (u32)(h / cell) + 1;
    u32 cols = (u32)(w / cell) + 1;
    for (u32 r = 0; r < rows; ++r) {
        for (u32 c = 0; c < cols; ++c) {
            if (((r + c) & 1u) == 0u) continue;
            f32 x = (f32)c * cell;
            f32 y = (f32)r * cell;
            f32 cw = x + cell > w ? w - x : cell;
            f32 ch = y + cell > h ? h - y : cell;
            if (cw > 0.0f && ch > 0.0f) {
                ui_paint_rect(paint, x, y, cw, ch, 0.0f, dark);
            }
        }
    }
}

void ui_color_picker_init(UI_COLOR_PICKER_STATE* state, Color initial) {
    if (!state) return;
    yzero_memory(state, sizeof(UI_COLOR_PICKER_STATE));
    sync_state_from_color(state, initial, true);
}

static b8 handle_canvas_drag(UI_BOX* canvas, b8* dragging, Vector2* out_lp) {
    Vector2 lp = {{{0.0f, 0.0f}}};
    b8 down = false, pressed = false, released = false;
    b8 has_ev = ui_custom_pointer(canvas, &lp, &down, &pressed, &released);
    b8 changed = false;

    if (has_ev) {
        if (pressed) {
            *dragging = true;
            ui_edit_begin(canvas->id);
            *out_lp = lp;
            changed = true;
        } else if (down && *dragging) {
            *out_lp = lp;
            changed = true;
        }
        if (released || !down) {
            if (*dragging) {
                *dragging = false;
                ui_edit_commit(canvas->id);
            }
        }
    } else if (*dragging) {
        UI_SIGNAL sig = ui_box_signal(canvas);
        if (!sig.pressed) {
            *dragging = false;
            ui_edit_commit(canvas->id);
        }
    }
    return changed;
}

// Of the square and the bars. Five of the colors below fit beside each other.
static f32 panel_width(const UI_THEME* theme) {
    const f32 swatches = theme->icon_button_size * 5.0f + theme->gap_small * 4.0f;
    return swatches > 224.0f ? swatches : 224.0f;
}

b8 ui_color_picker(const char* label, Color* color, UI_COLOR_PICKER_STATE* state, b8 show_alpha) {
    if (!color || !state) return false;
    const UI_THEME* theme = ui_theme_get();

    if (!state->initialized) {
        sync_state_from_color(state, *color, show_alpha);
    } else if (!state->dragging_sv && !state->dragging_hue && !state->dragging_alpha && !colors_close(*color, state->last_synced)) {
        sync_state_from_color(state, *color, show_alpha);
    }

    b8 changed = false;
    UI_BOX* root = ui_box_begin(label ? label : "color_picker", 0);
    if (!root) return false;
    root->layout.axis = UI_AXIS_Y;
    root->layout.gap = theme->gap * 0.75f;
    root->size[UI_AXIS_X] = UI_GROW(1);

    const f32 panel_w = panel_width(theme);
    const f32 sv_h = 156.0f;
    const f32 hue_h = ui_size_or(theme->icon_button_size, 18.0f);
    const f32 alpha_h = ui_size_or(theme->icon_button_size, 16.0f);

    //SV square: two layered gradients avoid 2-triangle diagonal interpolation artifacts.
    Color pure_hue = ui_color_hsv_to_rgb(state->h, 1.0f, 1.0f, 1.0f);
    Color white = {{{1.0f, 1.0f, 1.0f, 1.0f}}};
    Color clear_blk = {{{0.0f, 0.0f, 0.0f, 0.0f}}};
    Color solid_blk = {{{0.0f, 0.0f, 0.0f, 1.0f}}};

    UI_PAINT_LIST* sv_paint = ui_paint_list_begin(8);
    ui_paint_gradient_rect(sv_paint, 0.0f, 0.0f, panel_w, sv_h, white, pure_hue, pure_hue, white);
    ui_paint_gradient_rect(sv_paint, 0.0f, 0.0f, panel_w, sv_h, clear_blk, clear_blk, solid_blk, solid_blk);
    f32 rx = state->s * panel_w;
    f32 ry = (1.0f - state->v) * sv_h;
    ui_paint_circle(sv_paint, rx, ry, 7.0f, (Color){{{0.0f, 0.0f, 0.0f, 0.85f}}});
    ui_paint_circle(sv_paint, rx, ry, 5.0f, (Color){{{1.0f, 1.0f, 1.0f, 1.0f}}});
    ui_paint_circle(sv_paint, rx, ry, 3.0f, ui_color_hsv_to_rgb(state->h, state->s, state->v, 1.0f));

    UI_BOX* sv_canvas = ui_custom_canvas("##cp_sv", ui_word("ui.saturation_value", "Saturation and Value"), panel_w, sv_h, sv_paint);
    if (sv_canvas) {
        sv_canvas->style.border_width = 1.0f;
        sv_canvas->style.border_color = theme->input_border;
        Vector2 lp = {{{0.0f, 0.0f}}};
        if (handle_canvas_drag(sv_canvas, &state->dragging_sv, &lp)) {
            state->s = clamp01(lp.x / panel_w);
            state->v = clamp01(1.0f - (lp.y / sv_h));
            changed = true;
        }
    }

    // Hue bar: 6 rainbow gradient segments.
    static const Color hue_stops[7] = {
        {{{1.0f, 0.0f, 0.0f, 1.0f}}},
        {{{1.0f, 1.0f, 0.0f, 1.0f}}},
        {{{0.0f, 1.0f, 0.0f, 1.0f}}},
        {{{0.0f, 1.0f, 1.0f, 1.0f}}},
        {{{0.0f, 0.0f, 1.0f, 1.0f}}},
        {{{1.0f, 0.0f, 1.0f, 1.0f}}},
        {{{1.0f, 0.0f, 0.0f, 1.0f}}},
    };
    UI_PAINT_LIST* hue_paint = ui_paint_list_begin(12);
    f32 seg_w = panel_w / 6.0f;
    for (u32 i = 0; i < 6; ++i) {
        f32 sx = (f32)i * seg_w;
        ui_paint_gradient_rect(hue_paint, sx, 0.0f, seg_w + 0.5f, hue_h, hue_stops[i], hue_stops[i + 1], hue_stops[i + 1], hue_stops[i]);
    }
    f32 hx = (wrap_hue(state->h) / 360.0f) * panel_w;
    ui_paint_rect_outline(hue_paint, hx - 3.0f, 0.0f, 6.0f, hue_h, 1.0f, 2.0f, (Color){{{0.0f, 0.0f, 0.0f, 0.9f}}});
    ui_paint_rect_outline(hue_paint, hx - 2.0f, 1.0f, 4.0f, hue_h - 2.0f, 1.0f, 1.5f, (Color){{{1.0f, 1.0f, 1.0f, 1.0f}}});

    UI_BOX* hue_canvas = ui_custom_canvas("##cp_hue", ui_word("ui.hue", "Hue"), panel_w, hue_h, hue_paint);
    if (hue_canvas) {
        hue_canvas->style.border_width = 1.0f;
        hue_canvas->style.border_color = theme->input_border;
        Vector2 lp = {{{0.0f, 0.0f}}};
        if (handle_canvas_drag(hue_canvas, &state->dragging_hue, &lp)) {
            state->h = clamp01(lp.x / panel_w) * 359.999f;
            changed = true;
        }
    }

    // Alpha bar (optional).
    Color rgb_cur = ui_color_hsv_to_rgb(state->h, state->s, state->v, state->a);
    if (show_alpha) {
        UI_PAINT_LIST* alpha_paint = ui_paint_list_begin(128);
        draw_checkerboard(alpha_paint, panel_w, alpha_h, 8.0f);
        Color a0 = {{{rgb_cur.r, rgb_cur.g, rgb_cur.b, 0.0f}}};
        Color a1 = {{{rgb_cur.r, rgb_cur.g, rgb_cur.b, 1.0f}}};
        ui_paint_gradient_rect(alpha_paint, 0.0f, 0.0f, panel_w, alpha_h, a0, a1, a1, a0);
        f32 ax = state->a * panel_w;
        ui_paint_rect_outline(alpha_paint, ax - 3.0f, 0.0f, 6.0f, alpha_h, 1.0f, 2.0f, (Color){{{0.0f, 0.0f, 0.0f, 0.9f}}});
        ui_paint_rect_outline(alpha_paint, ax - 2.0f, 1.0f, 4.0f, alpha_h - 2.0f, 1.0f, 1.5f, (Color){{{1.0f, 1.0f, 1.0f, 1.0f}}});

        UI_BOX* alpha_canvas = ui_custom_canvas("##cp_alpha", ui_word("ui.alpha", "Alpha"), panel_w, alpha_h, alpha_paint);
        if (alpha_canvas) {
            alpha_canvas->style.border_width = 1.0f;
            alpha_canvas->style.border_color = theme->input_border;
            Vector2 lp = {{{0.0f, 0.0f}}};
            if (handle_canvas_drag(alpha_canvas, &state->dragging_alpha, &lp)) {
                state->a = clamp01(lp.x / panel_w);
                changed = true;
            }
        }
    }

    if (changed) {
        rgb_cur = ui_color_hsv_to_rgb(state->h, state->s, state->v, state->a);
        *color = rgb_cur;
        state->last_synced = rgb_cur;
        ui_color_to_hex(rgb_cur, state->hex_buf, sizeof(state->hex_buf), show_alpha);
    }

    // Preview swatch + hex input row.
    UI_BOX* preview_row = ui_row_begin("##cp_preview_row");
    if (preview_row) preview_row->size[UI_AXIS_X] = UI_GROW(1);
    UI_PAINT_LIST* swatch_paint = ui_paint_list_begin(32);
    const f32 swatch_h = ui_size_or(theme->icon_button_size, 28.0f), swatch_w = swatch_h > 38.0f ? swatch_h : 38.0f;
    draw_checkerboard(swatch_paint, swatch_w, swatch_h, swatch_h * 0.25f);
    ui_paint_rect(swatch_paint, 0.0f, 0.0f, swatch_w, swatch_h, 0.0f, rgb_cur);
    UI_BOX* swatch = ui_custom_canvas("##cp_swatch", ui_word("ui.selected_color", "Selected Color"), swatch_w, swatch_h, swatch_paint);
    if (swatch) {
        swatch->style.border_width = 1.0f;
        swatch->style.border_color = theme->panel_border;
    }

    u32 hex_res = ui_text_input("##hex", state->hex_buf, sizeof(state->hex_buf));
    UI_BOX* hex_box = ui_last_box();
    if (hex_box) hex_box->size[UI_AXIS_X] = UI_GROW(1);
    ui_accessible_name(ui_word("ui.hex_color", "Hex color"));
    if (hex_res & (UI_TEXT_INPUT_CHANGED | UI_TEXT_INPUT_SUBMITTED)) {
        Color parsed;
        if (ui_color_from_hex(state->hex_buf, &parsed)) {
            if (!show_alpha) parsed.a = color->a;
            *color = parsed;
            f32 nh = state->h, ns = 0.0f, nv = 0.0f;
            ui_color_rgb_to_hsv(parsed, &nh, &ns, &nv);
            if (ns > 1e-4f && nv > 1e-4f) state->h = nh;
            state->s = ns;
            state->v = nv;
            state->a = clamp01(parsed.a);
            state->last_synced = parsed;
            rgb_cur = parsed;
            changed = true;
            if (hex_res & UI_TEXT_INPUT_SUBMITTED) {
                ui_color_to_hex(parsed, state->hex_buf, sizeof(state->hex_buf), show_alpha);
            }
        }
    }
    ui_row_end();

    // RGB / HSV sliders.
    const char* mode_tabs[2] = {"RGB", "HSV"};
    ui_tabs("##cp_mode", &state->mode_tab, mode_tabs, 2);

    char val_buf[48];
    if (state->mode_tab == 0) {
        f32 r = rgb_cur.r, g = rgb_cur.g, b = rgb_cur.b;
        b8 rgb_changed = false;
        string_format(val_buf, "R: %.2f", r);
        ui_label(val_buf);
        if (ui_slider("##cp_r", &r, 0.0f, 1.0f)) rgb_changed = true;
        string_format(val_buf, "G: %.2f", g);
        ui_label(val_buf);
        if (ui_slider("##cp_g", &g, 0.0f, 1.0f)) rgb_changed = true;
        string_format(val_buf, "B: %.2f", b);
        ui_label(val_buf);
        if (ui_slider("##cp_b", &b, 0.0f, 1.0f)) rgb_changed = true;
        if (rgb_changed) {
            Color nc = {{{r, g, b, state->a}}};
            *color = nc;
            sync_state_from_color(state, nc, show_alpha);
            rgb_cur = nc;
            changed = true;
        }
    } else {
        f32 h = state->h, s = state->s, v = state->v;
        b8 hsv_changed = false;
        string_format(val_buf, "H: %.0f", h);
        ui_label(val_buf);
        if (ui_slider("##cp_h", &h, 0.0f, 359.999f)) hsv_changed = true;
        string_format(val_buf, "S: %.2f", s);
        ui_label(val_buf);
        if (ui_slider("##cp_s", &s, 0.0f, 1.0f)) hsv_changed = true;
        string_format(val_buf, "V: %.2f", v);
        ui_label(val_buf);
        if (ui_slider("##cp_v", &v, 0.0f, 1.0f)) hsv_changed = true;
        if (hsv_changed) {
            state->h = wrap_hue(h);
            state->s = clamp01(s);
            state->v = clamp01(v);
            rgb_cur = ui_color_hsv_to_rgb(state->h, state->s, state->v, state->a);
            *color = rgb_cur;
            state->last_synced = rgb_cur;
            ui_color_to_hex(rgb_cur, state->hex_buf, sizeof(state->hex_buf), show_alpha);
            changed = true;
        }
    }

    if (show_alpha) {
        f32 a = state->a;
        string_format(val_buf, "A: %.2f", a);
        ui_label(val_buf);
        if (ui_slider("##cp_a", &a, 0.0f, 1.0f)) {
            state->a = clamp01(a);
            rgb_cur = ui_color_hsv_to_rgb(state->h, state->s, state->v, state->a);
            *color = rgb_cur;
            state->last_synced = rgb_cur;
            ui_color_to_hex(rgb_cur, state->hex_buf, sizeof(state->hex_buf), show_alpha);
            changed = true;
        }
    }

    // Preset swatches row.
    static const Color presets[10] = {
        {{{1.00f, 1.00f, 1.00f, 1.0f}}},  // white
        {{{0.72f, 0.72f, 0.72f, 1.0f}}},  // light gray
        {{{0.30f, 0.30f, 0.32f, 1.0f}}},  // dark gray
        {{{0.05f, 0.05f, 0.06f, 1.0f}}},  // black
        {{{0.90f, 0.24f, 0.22f, 1.0f}}},  // red
        {{{0.96f, 0.54f, 0.18f, 1.0f}}},  // orange
        {{{0.96f, 0.82f, 0.20f, 1.0f}}},  // yellow
        {{{0.24f, 0.76f, 0.38f, 1.0f}}},  // green
        {{{0.25f, 0.54f, 0.96f, 1.0f}}},  // blue
        {{{0.64f, 0.34f, 0.90f, 1.0f}}},  // purple
    };
    const char* const preset_names[10] = {
        ui_word("ui.white", "White"), ui_word("ui.light_gray", "Light gray"), ui_word("ui.dark_gray", "Dark gray"), ui_word("ui.black", "Black"),
        ui_word("ui.red", "Red"), ui_word("ui.orange", "Orange"), ui_word("ui.yellow", "Yellow"), ui_word("ui.green", "Green"),
        ui_word("ui.blue", "Blue"), ui_word("ui.purple", "Purple")};
    UI_BOX* swatch_row = ui_box_begin("##cp_presets", 0);
    if (swatch_row) {
        swatch_row->layout.axis = UI_AXIS_X;
        swatch_row->layout.gap = ui_size_or(theme->gap_small, 4.0f);
        swatch_row->layout.wrap = true;
        swatch_row->size[UI_AXIS_X] = UI_GROW(1);
        for (u32 i = 0; i < 10; ++i) {
            ui_push_id_u64(i);
            UI_BOX* btn = ui_box_make("##preset", UI_BOX_FLAG_CLICKABLE | UI_BOX_FLAG_FOCUSABLE);
            if (btn) {
                UI_SIGNAL sig = ui_box_signal(btn);
                btn->role = UI_ROLE_BUTTON;
                btn->aria_label = preset_names[i];
                btn->size[UI_AXIS_X] = btn->size[UI_AXIS_Y] = UI_FIXED(ui_size_or(theme->icon_button_size, theme->control_height > 40.0f ? 40.0f : ui_control_row_height(18.0f)));
                btn->style.background = presets[i];
                btn->style.border_color = sig.hovered ? theme->accent : theme->panel_border;
                btn->style.border_width = sig.hovered ? 2.0f : 1.0f;
                btn->style.corner_radius = 3.0f;
                if (sig.clicked) {
                    Color nc = {{{presets[i].r, presets[i].g, presets[i].b, show_alpha ? state->a : 1.0f}}};
                    *color = nc;
                    sync_state_from_color(state, nc, show_alpha);
                    changed = true;
                }
            }
            ui_pop_id();
        }
        ui_box_end();
    }

    ui_box_end();
    return changed;
}

b8 ui_color_picker_window(const char* title, Vector2* position, b8* open, Color* color, UI_COLOR_PICKER_STATE* state, b8 show_alpha) {
    return ui_color_picker_window_key(title ? title : "Color Picker", title ? title : ui_word("ui.color_picker", "Color Picker"), position, open, color, state, show_alpha);
}

b8 ui_color_picker_window_key(const char* key, const char* title, Vector2* position, b8* open, Color* color, UI_COLOR_PICKER_STATE* state, b8 show_alpha) {
    const UI_THEME* theme = ui_theme_get();
    Vector2 size = {{{256.0f, 0.0f}}};
    if (ui_theme_has_density(theme)) size.x = panel_width(theme) + theme->padding + (theme->padding > UI_SCROLLBAR_PADDING ? theme->padding : UI_SCROLLBAR_PADDING) + (theme->border_width + 1.0f) * 2.0f;
    if (!ui_window_begin_ex(title, &(UI_WINDOW_CONFIG){.key = key, .position = position, .size = &size, .open = open})) return false;
    b8 changed = ui_color_picker("##picker", color, state, show_alpha);
    const UI_CONTEXT* context = ui_context_get_current();
    const UI_BOX* window = ui_box_parent();
    while (window && !(window->flags & UI_BOX_FLAG_WINDOW)) window = window->parent == UI_INDEX_NONE ? 0 : &context->boxes[window->parent];
    // Not with the press that opened it: then it wasn't there to be pressed beside.
    if (window && open && context->press_started && window->rect.w > 0.0f) {
        const UI_BOX* pressed = ui_box_from_id(context->active_id);
        while (pressed && pressed != window) pressed = pressed->parent == UI_INDEX_NONE ? 0 : &context->boxes[pressed->parent];
        const Vector2 at = ui_box_local_pointer(window);
        const b8 is_inside = at.x >= 0.0f && at.y >= 0.0f && at.x < window->rect.w && at.y < window->rect.h;
        if (!pressed && !is_inside) *open = false;
    }
    ui_window_end();
    return changed;
}
//END Color picker widget and window
