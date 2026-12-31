#include "ui_core.h"
#include "ui_layout.h"
#include "ui_widgets_internal.h"

#include "core/logger.h"
#include "core/ymemory.h"
#include "core/ystring.h"
#include "math/ymath.h"

#define UI_DEFAULT_MAX_BOXES 4096
#define UI_DEFAULT_FRAME_MEMORY (1024 * 1024)
#define UI_DEFAULT_PASTE_CAPACITY (64 * 1024)
#define UI_ZOOM_STEP 1.12f     // per wheel step
#define UI_ZOOM_MAX_STEPS 8.0f  // per frame
#define UI_ZOOM_MIN_DISTANCE 16.0f  // UI units between two fingers; closer ones would give wild values
#define UI_SCROLL_STEP 48.0f    // UI units per wheel step
#define UI_NAV_SCROLL_SPEED 900.0f  // UI units per second, with the stick all the way
#define UI_DRAG_START 4.0f           // UI units the mouse moves before ui_drag_source picks something up
#define UI_TOUCH_SCROLL_START 10.0f  // UI units a finger moves before a press becomes a scroll
#define UI_HAND_SCROLL_START 24.0f   // the same for a hand in XR, which shakes while it pinches
#define UI_FLING_START_SPEED 80.0f  // UI units per second of a finger that lets go
#define UI_FLING_MIN_SPEED 15.0f
#define UI_FLING_FRICTION 3.0f     // the part of the speed lost per second
#define UI_ANIMATION_RATE 15.0f  // hot_t/active_t approach speed, per second
#define UI_ANIMATION_MAX_DELTA 0.05f  // seconds
#define UI_DOUBLE_CLICK_TIME 0.4  // seconds
#define UI_DOUBLE_CLICK_DISTANCE 6.0f
#define UI_LONG_PRESS_TIME 0.5  // seconds

static UI_CONTEXT* g_ui_context = 0;

// What ui_drag_out has picked up. The program's and not a context's, because it can be dropped in any window.
static struct {
    const UI_CONTEXT* from;
    UI_ID source;  // UI_ID_NONE: nothing
    UI_DRAG_PAYLOAD payload;
    b8 is_inside;     // the system doesn't drag it, from does
    b8 is_seen;       // the system does, as last says
    b8 is_taken;      // by something of the program
    UI_HOST_DRAG last;
    u32 result;       // E_UI_DRAG_OUT, 0: not known yet
} drag_out;
static E_UI_DIRECTION g_direction = UI_DIRECTION_LTR;  // the program's
static b8 g_motion_is_reduced = false;                 // the program's

//START Hashing
static u64 hash_mix(u64 x) {  // splitmix64 finalizer
    x += 0x9E3779B97F4A7C15ull;
    x = (x ^ (x >> 30)) * 0xBF58476D1CE4E5B9ull;
    x = (x ^ (x >> 27)) * 0x94D049BB133111EBull;
    return x ^ (x >> 31);
}

static u64 hash_string(const char* str) {  // FNV-1a
    u64 hash = 0xCBF29CE484222325ull;
    for (const u8* c = (const u8*)str; *c; ++c) {
        hash ^= *c;
        hash *= 0x100000001B3ull;
    }
    return hash;
}

static UI_ID hash_combine(UI_ID seed, u64 value) {
    UI_ID id = hash_mix(seed ^ hash_mix(value));
    return id == UI_ID_NONE ? 1 : id;
}
//END Hashing

//START ID map
static u32 map_slot(const UI_ID_MAP* map, UI_ID id) {
    return (u32)hash_mix(id) & (map->capacity - 1);
}

static u32 map_find(const UI_ID_MAP* map, UI_ID id) {
    u32 mask = map->capacity - 1;
    for (u32 slot = map_slot(map, id);; slot = (slot + 1) & mask) {
        if (map->keys[slot] == id) return map->values[slot];
        if (map->keys[slot] == UI_ID_NONE) return UI_INDEX_NONE;
    }
}

static void map_insert(UI_ID_MAP* map, UI_ID id, u32 index) {
    u32 mask = map->capacity - 1;
    u32 slot = map_slot(map, id);
    while (map->keys[slot] != UI_ID_NONE && map->keys[slot] != id) {
        slot = (slot + 1) & mask;
    }
    map->keys[slot] = id;
    map->values[slot] = index;
}

// Backward-shift deletion: no tombstones, so lookups stay short.
static void map_remove(UI_ID_MAP* map, UI_ID id) {
    u32 mask = map->capacity - 1;
    u32 slot = map_slot(map, id);
    while (map->keys[slot] != id) {
        if (map->keys[slot] == UI_ID_NONE) return;
        slot = (slot + 1) & mask;
    }
    u32 hole = slot;
    for (u32 next = (hole + 1) & mask; map->keys[next] != UI_ID_NONE; next = (next + 1) & mask) {
        u32 home = map_slot(map, map->keys[next]);
        // Move the entry back if its home is not in (hole, next], walking around the table.
        b8 home_between = hole <= next ? (home > hole && home <= next) : (home > hole || home <= next);
        if (!home_between) {
            map->keys[hole] = map->keys[next];
            map->values[hole] = map->values[next];
            hole = next;
        }
    }
    map->keys[hole] = UI_ID_NONE;
    map->values[hole] = UI_INDEX_NONE;
}
//END ID map

//START Context
static u32 capacity_or(u32 capacity, u32 fallback) {
    return capacity == 0 ? fallback : capacity == UI_CAPACITY_NONE ? 0 : capacity;
}

b8 ui_context_create_checked(const UI_CONFIG* config, UI_CONTEXT* out_context, u64 context_size, u64 box_size) {
    if (!out_context) return false;
    if (context_size != sizeof(UI_CONTEXT) || box_size != sizeof(UI_BOX)) {
        PRINT_ERROR("UI: the program was compiled with other capacities or enum sizes than the UI library (UI_CONTEXT has %u bytes, not %u).",
                    (u32)context_size, (u32)sizeof(UI_CONTEXT));
        return false;
    }
    yzero_memory(out_context, sizeof(UI_CONTEXT));
    if (config) out_context->config = *config;
    UI_CONFIG* own = &out_context->config;
    if (own->max_boxes == 0) own->max_boxes = UI_DEFAULT_MAX_BOXES;
    if (own->frame_memory_size == 0) own->frame_memory_size = UI_DEFAULT_FRAME_MEMORY;
    own->paste_capacity = capacity_or(own->paste_capacity, UI_DEFAULT_PASTE_CAPACITY);
    UI_MEMORY* memory = own->memory;

    out_context->box_capacity = own->max_boxes + 1;
    out_context->boxes = ui_memory_allocate(memory, sizeof(UI_BOX) * out_context->box_capacity);
    u32 map_capacity = 16;
    while (map_capacity < own->max_boxes * 2) map_capacity <<= 1;
    out_context->map.capacity = map_capacity;
    out_context->map.keys = ui_memory_allocate(memory, sizeof(UI_ID) * map_capacity);
    out_context->map.values = ui_memory_allocate(memory, sizeof(u32) * map_capacity);
    b8 ok = out_context->boxes && out_context->map.keys && out_context->map.values;
    ok = ok && ui_memory_arena_create(memory, own->frame_memory_size, &out_context->frame_memory);
    out_context->draw_order = ok ? ui_memory_allocate(memory, sizeof(UI_DRAW_ITEM) * out_context->box_capacity) : 0;
    ok = ok && out_context->draw_order;
    for (u32 i = 0; i < 2 && ok && own->paste_capacity; ++i) {
        out_context->key_queues[i].text = ui_memory_allocate(memory, own->paste_capacity);
        ok = out_context->key_queues[i].text != 0;
    }
    ok = ok && ui_text_history_create(memory, capacity_or(own->undo_capacity, UI_TEXT_HISTORY_MAX_BYTES), capacity_or(own->undo_changes, UI_TEXT_HISTORY_MAX_CHANGES), &out_context->history);
    if (!ok) {
        PRINT_ERROR("UI: not enough memory for a context with %u boxes.", own->max_boxes);
        ui_context_destroy(out_context);
        return false;
    }
    // Free list in ascending order, so the first box made is index 1.
    for (u32 i = 1; i < out_context->box_capacity; ++i) {
        out_context->boxes[i].next_sibling = i + 1 < out_context->box_capacity ? i + 1 : UI_INDEX_NONE;
    }
    out_context->free_head = 1;
    return true;
}

void ui_context_destroy(UI_CONTEXT* context) {
    if (!context) return;
    if (g_ui_context == context) g_ui_context = 0;
    if (drag_out.from == context) drag_out.source = UI_ID_NONE;
    UI_MEMORY* memory = context->config.memory;
    ui_memory_free(memory, context->frame_memory.memory);
    ui_memory_free(memory, context->map.keys);
    ui_memory_free(memory, context->map.values);
    ui_memory_free(memory, context->boxes);
    ui_memory_free(memory, context->draw_order);
    ui_text_history_destroy(&context->history);
    for (u32 i = 0; i < 2; ++i) ui_memory_free(memory, context->key_queues[i].text);
    yzero_memory(context, sizeof(UI_CONTEXT));
}

void ui_context_set_current(UI_CONTEXT* context) { g_ui_context = context; }
UI_CONTEXT* ui_context_get_current(void) { return g_ui_context; }
//END Context

// How far a box's animations go this frame, 0..1.
static f32 animation_step_get(const UI_CONTEXT* context, const UI_BOX* box) {
    if (g_motion_is_reduced) return 1.0f;
    f32 rate = box->transition_rate > 0.0f ? box->transition_rate : context->transition_rate > 0.0f ? context->transition_rate : UI_ANIMATION_RATE;
    f32 step = context->animation_delta * rate;
    return step > 1.0f ? 1.0f : step;
}

// Moves value towards target. False once it is there.
static b8 animate(f32* value, f32 target, f32 step) {
    if (*value == target) return false;
    *value += (target - *value) * step;
    if (yabs(target - *value) < 0.01f) *value = target;  // it would never quite arrive
    return *value != target;
}

//START Boxes
static UI_ID current_seed(const UI_CONTEXT* context) {
    return context->id_depth ? context->id_stack[context->id_depth - 1] : 0;
}

static u32 current_parent(const UI_CONTEXT* context) {
    return context->parent_depth ? context->parent_stack[context->parent_depth - 1] : UI_INDEX_NONE;
}

static UI_ID id_for_label(const UI_CONTEXT* context, const char* label) {
    if (label) return hash_combine(current_seed(context), hash_string(label));
    // Anonymous: keyed by position among the siblings made so far.
    u32 parent = current_parent(context);
    u32 sibling_index = parent ? context->boxes[parent].child_count : 0;
    return hash_combine(current_seed(context), 0xA5A5A5A500000000ull | sibling_index);
}

static const char* frame_string_copy_n(UI_CONTEXT* context, const char* str, u64 length, u32* out_length) {
    char* copy = linear_allocator_allocate(&context->frame_memory, length + 1);
    if (!copy) {
        if (out_length) *out_length = 0;
        return 0;
    }
    ycopy_memory(copy, str, length);
    copy[length] = 0;
    if (out_length) *out_length = (u32)length;
    return copy;
}

static const char* frame_string_copy(UI_CONTEXT* context, const char* str, u32* out_length) {
    return frame_string_copy_n(context, str, string_length(str), out_length);
}

void* ui_frame_allocate(u64 size) {
    UI_CONTEXT* context = g_ui_context;
    u8* memory = context ? linear_allocator_allocate(&context->frame_memory, size + 15) : 0;
    if (!memory) return 0;
    memory += (16 - ((u64)memory & 15)) & 15;
    yzero_memory(memory, size);
    return memory;
}

// Starts a fresh frame for a box: links and per-frame properties are cleared, retained state kept.
static void box_reset_for_frame(UI_BOX* box) {
    UI_BOX retained = *box;
    yzero_memory(box, sizeof(UI_BOX));
    box->id = retained.id;
    box->rect = retained.rect;
    box->prev_text = retained.prev_text;
    box->content_size[0] = retained.content_size[0];
    box->content_size[1] = retained.content_size[1];
    box->scroll[0] = retained.scroll[0];
    box->scroll[1] = retained.scroll[1];
    box->hot_t = retained.hot_t;
    box->active_t = retained.active_t;
    box->focus_t = retained.focus_t;
    box->value_t = retained.value_t;
    box->has_value_t = retained.has_value_t;
    box->scroll_set_by_app = false;
    box->property_hash = retained.property_hash;
}

//START Scroll positions of boxes that are gone
void ui_scroll_keep_begin(void) {
    if (g_ui_context) g_ui_context->keep_scroll_depth++;
}

void ui_scroll_keep_end(void) {
    if (g_ui_context && g_ui_context->keep_scroll_depth) g_ui_context->keep_scroll_depth--;
}

static void kept_scroll_add(UI_CONTEXT* context, const UI_BOX* box) {
    const u32 i = context->kept_scroll_next;
    context->kept_scroll_next = (i + 1) % UI_MAX_KEPT_SCROLLS;
    context->kept_scrolls[i].id = box->id;
    context->kept_scrolls[i].scroll[0] = box->scroll[0];
    context->kept_scrolls[i].scroll[1] = box->scroll[1];
}

// True if the new box got its scroll position back.
static b8 kept_scroll_take(UI_CONTEXT* context, UI_BOX* box) {
    for (u32 i = 0; i < UI_MAX_KEPT_SCROLLS; ++i) {
        if (context->kept_scrolls[i].id != box->id) continue;
        context->kept_scrolls[i].id = UI_ID_NONE;
        box->scroll[0] = context->kept_scrolls[i].scroll[0];
        box->scroll[1] = context->kept_scrolls[i].scroll[1];
        return true;
    }
    return false;
}
//END Scroll positions of boxes that are gone

static UI_BOX* box_touch(UI_CONTEXT* context, const char* label, u32 flags, u32* out_index) {
    UI_ID id = id_for_label(context, label);
    u32 index = map_find(&context->map, id);

    if (index && context->boxes[index].last_frame_touched == context->frame_index) {
        context->duplicate_id_count++;
        PRINT_ERROR("UI: duplicate ID for label '%s' in one frame; use a ## suffix or ui_push_id.", label ? label : "(anonymous)");
        // Find an unused ID so the tree stays valid; this box's state will not be stable.
        u64 salt = context->duplicate_id_count;
        do {
            id = hash_combine(id, salt++);
            index = map_find(&context->map, id);
        } while (index && context->boxes[index].last_frame_touched == context->frame_index);
    }

    b8 is_scrolled_again = false;
    if (!index) {
        index = context->free_head;
        if (!index) {
            PRINT_ERROR("UI: out of boxes (max_boxes = %u); '%s' not created.", context->config.max_boxes, label ? label : "(anonymous)");
            UI_BOX* scratch = &context->boxes[0];
            yzero_memory(scratch, sizeof(UI_BOX));
            scratch->last_frame_touched = context->frame_index;
            *out_index = UI_INDEX_NONE;
            return scratch;
        }
        context->free_head = context->boxes[index].next_sibling;
        yzero_memory(&context->boxes[index], sizeof(UI_BOX));
        context->boxes[index].id = id;
        map_insert(&context->map, id, index);
        context->live_count++;
        is_scrolled_again = context->keep_scroll_depth && kept_scroll_take(context, &context->boxes[index]);
    }

    UI_BOX* box = &context->boxes[index];
    box_reset_for_frame(box);
    box->keeps_scroll = context->keep_scroll_depth && !(flags & UI_BOX_FLAG_POPUP);
    box->scroll_set_by_app = is_scrolled_again;
    box->flags = flags;
    box->last_frame_touched = context->frame_index;
    if (label) box->label = frame_string_copy(context, label, 0);
    if (context->theme_depth) {
        box->theme = context->theme_stack[(context->theme_depth < UI_MAX_THEMES ? context->theme_depth : UI_MAX_THEMES) - 1];
        box->transition_rate = box->theme->transition_rate;
    }

    u32 parent_index = current_parent(context);
    if (parent_index != UI_INDEX_NONE) {
        UI_BOX* parent = &context->boxes[parent_index];
        box->parent = parent_index;
        if (parent->last_child) {
            context->boxes[parent->last_child].next_sibling = index;
        } else {
            parent->first_child = index;
        }
        parent->last_child = index;
        parent->child_count++;
    }

    *out_index = index;
    context->last_box = index;
    return box;
}

static void parent_push(UI_CONTEXT* context, u32 index, UI_ID id) {
    if (context->parent_depth >= UI_MAX_DEPTH || context->id_depth >= UI_MAX_ID_STACK) {
        PRINT_ERROR("UI: boxes nested deeper than %u.", UI_MAX_DEPTH);
        return;
    }
    context->parent_stack[context->parent_depth] = index;
    context->id_depth_at_parent[context->parent_depth] = context->id_depth;
    context->parent_depth++;
    context->id_stack[context->id_depth++] = id;
}

static void parent_pop(UI_CONTEXT* context) {
    if (context->parent_depth == 0) return;
    context->parent_depth--;
    u32 expected = context->id_depth_at_parent[context->parent_depth] + 1;
    if (context->id_depth != expected) {
        PRINT_ERROR("UI: ui_push_id/ui_pop_id not balanced inside a box.");
    }
    context->id_depth = context->id_depth_at_parent[context->parent_depth];
}

UI_BOX* ui_box_begin(const char* label, u32 flags) {
    UI_CONTEXT* context = g_ui_context;
    if (!context || !context->in_frame) return 0;
    u32 index;
    UI_BOX* box = box_touch(context, label, flags, &index);
    parent_push(context, index, box->id ? box->id : hash_combine(current_seed(context), context->frame_index));
    return box;
}

void ui_box_end(void) {
    UI_CONTEXT* context = g_ui_context;
    if (!context || !context->in_frame) return;
    if (context->parent_depth <= 1) {
        PRINT_ERROR("UI: ui_box_end without a matching ui_box_begin.");
        return;
    }
    parent_pop(context);
}

UI_BOX* ui_box_make(const char* label, u32 flags) {
    UI_CONTEXT* context = g_ui_context;
    if (!context || !context->in_frame) return 0;
    u32 index;
    return box_touch(context, label, flags, &index);
}

void ui_box_text_set(UI_BOX* box, const char* text) {
    UI_CONTEXT* context = g_ui_context;
    if (!context || !box) return;
    if (!text) {
        box->text = 0;
        box->text_length = 0;
        return;
    }
    box->text = frame_string_copy(context, text, &box->text_length);
}

void ui_box_text_set_n(UI_BOX* box, const char* text, u32 length) {
    UI_CONTEXT* context = g_ui_context;
    if (!context || !box) return;
    if (!text || length == 0) {
        box->text = 0;
        box->text_length = 0;
        return;
    }
    box->text = frame_string_copy_n(context, text, length, &box->text_length);
}

void ui_box_columns_set(UI_BOX* box, const UI_SIZE* columns, u32 count) {
    if (!g_ui_context || !box) return;
    if (count > UI_GRID_MAX_COLUMNS) {
        PRINT_WARNING("UI: grid '%s' has %u columns, only the first %u are used.", box->label ? box->label : "?", count, UI_GRID_MAX_COLUMNS);
        count = UI_GRID_MAX_COLUMNS;
    }
    UI_SIZE* copy = columns && count ? ui_frame_allocate(sizeof(UI_SIZE) * count) : 0;
    if (copy) ycopy_memory(copy, columns, sizeof(UI_SIZE) * count);
    box->columns = copy;
    box->column_count = copy ? count : 0;
}

static Color color_brighten(Color color, f32 brightness) {
    for (u32 i = 0; i < 3; ++i) {
        color.elements[i] *= brightness;
        if (color.elements[i] > 1.0f) color.elements[i] = 1.0f;
    }
    return color;
}

void ui_box_gradient_set(UI_BOX* box, E_UI_GRADIENT gradient, Color from, Color to) {
    if (!box) return;
    if (box->role == UI_ROLE_BUTTON && !ui_in_html_scope()) {
        // The same as .ui-button:hover and :active in web/ui_dom.js, where the browser does it.
        f32 brightness = 1.0f + 0.25f * box->hot_t;
        brightness += (0.85f - brightness) * box->active_t;
        from = color_brighten(from, brightness);
        to = color_brighten(to, brightness);
    }
    box->style.background = from;
    box->style.background_end = to;
    box->style.gradient = (u32)gradient;
}

b8 ui_box_has_gradient(const UI_BOX* box) {
    const UI_STYLE* style = &box->style;
    if (style->gradient == UI_GRADIENT_NONE || style->gradient > UI_GRADIENT_DOWN_RIGHT) return false;
    if (style->background.a <= 0.0f && style->background_end.a <= 0.0f) return false;
    return box->role != UI_ROLE_IMAGE && box->role != UI_ROLE_CHECKBOX && box->role != UI_ROLE_SLIDER;
}

b8 ui_box_has_shadow(const UI_BOX* box) {
    return box->style.shadow.color.a > 0.0f && box->role != UI_ROLE_CHECKBOX && box->role != UI_ROLE_SLIDER;
}

void ui_box_opacity_set(UI_BOX* box, f32 opacity) {
    if (box) box->style.transparency = opacity >= 1.0f ? 0.0f : opacity > 0.0f ? 1.0f - opacity : 1.0f;
}

void ui_redraw_after(f32 seconds) {
    UI_CONTEXT* context = g_ui_context;
    if (context && seconds < context->redraw_after) context->redraw_after = seconds > 0.0f ? seconds : 0.0f;
}

f32 ui_time_fraction(f32 period_seconds) {
    UI_CONTEXT* context = g_ui_context;
    if (!context || period_seconds <= 0.0f) return 0.0f;
    f64 periods = context->time / period_seconds;
    return (f32)(periods - (f64)(i64)periods);
}

f32 ui_box_animate(UI_BOX* box, f32 target) {
    UI_CONTEXT* context = g_ui_context;
    if (!context || !box) return target;
    if (!box->has_value_t) box->value_t = target;
    box->has_value_t = true;
    context->animating |= animate(&box->value_t, target, animation_step_get(context, box));
    return box->value_t;
}

void ui_icons_enable(b8 enable) {
    if (g_ui_context) g_ui_context->has_icons = enable;
}

const char* ui_icon(const char* icon, const char* letters) {
    return g_ui_context && g_ui_context->has_icons ? icon : letters;
}

UI_BOX* ui_box_parent(void) {
    UI_CONTEXT* context = g_ui_context;
    // Out of boxes, it is the scratch box, like the one ui_box_begin returned.
    return context && context->parent_depth ? &context->boxes[current_parent(context)] : 0;
}

UI_BOX* ui_box_from_id(UI_ID id) {
    UI_CONTEXT* context = g_ui_context;
    if (!context || id == UI_ID_NONE) return 0;
    u32 index = map_find(&context->map, id);
    return index ? &context->boxes[index] : 0;
}

UI_BOX* ui_box_root(void) {
    UI_CONTEXT* context = g_ui_context;
    if (!context || !context->root) return 0;
    return &context->boxes[context->root];
}

UI_BOX* ui_overlay_begin(const char* label) {
    UI_CONTEXT* context = g_ui_context;
    if (!context || !context->in_frame || !context->root) return 0;
    parent_push(context, context->root, context->boxes[context->root].id);
    return ui_box_begin(label, UI_BOX_FLAG_FLOATING | UI_BOX_FLAG_OVERLAY);
}

void ui_root_scope_begin(void) {
    UI_CONTEXT* context = g_ui_context;
    if (context && context->in_frame && context->root) parent_push(context, context->root, context->boxes[context->root].id);
}

void ui_root_scope_end(void) { ui_box_end(); }

void ui_overlay_end(void) {
    ui_box_end();  // the overlay box
    ui_box_end();  // the root pushed by ui_overlay_begin
}
//END Boxes

//START Backends
E_UI_BACKEND ui_backend_resolve(E_UI_BACKEND backend) {
    if (backend != UI_BACKEND_AUTO) return backend;
    UI_CONTEXT* context = g_ui_context;
    if (context && context->config.default_backend != UI_BACKEND_AUTO) return context->config.default_backend;
    return UI_BACKEND_RENDERED;
}

b8 ui_html_scope_begin(void) {
    UI_CONTEXT* context = g_ui_context;
    if (!context || !context->in_frame || !context->html_root) return false;
    if (current_parent(context) != context->root) return false;
    parent_push(context, context->html_root, context->boxes[context->html_root].id);
    return true;
}

void ui_html_scope_end(void) {
    UI_CONTEXT* context = g_ui_context;
    if (!context || !context->in_frame || !context->html_root) return;
    if (current_parent(context) == context->html_root) parent_pop(context);
}
//END Backends

//START Interaction
static b8 rect_contains(UI_RECT r, Vector2 p) {
    return p.x >= r.x && p.y >= r.y && p.x < r.x + r.w && p.y < r.y + r.h;
}

static UI_RECT rect_intersect(UI_RECT a, UI_RECT b) {
    f32 x0 = a.x > b.x ? a.x : b.x;
    f32 y0 = a.y > b.y ? a.y : b.y;
    f32 x1 = a.x + a.w < b.x + b.w ? a.x + a.w : b.x + b.w;
    f32 y1 = a.y + a.h < b.y + b.h ? a.y + a.h : b.y + b.h;
    return (UI_RECT){x0, y0, x1 > x0 ? x1 - x0 : 0.0f, y1 > y0 ? y1 - y0 : 0.0f};
}

// Blocks the pointer: interactive, or draws something.
static b8 box_is_opaque(const UI_BOX* box) {
    return (box->flags & (UI_BOX_FLAG_CLICKABLE | UI_BOX_FLAG_SCROLL_X | UI_BOX_FLAG_SCROLL_Y | UI_BOX_FLAG_CONTEXT_MENU)) ||
           box->style.background.a > 0.0f || (box->style.border_width > 0.0f && box->style.border_color.a > 0.0f);
}

static b8 box_can_scroll(const UI_BOX* box, E_UI_AXIS axis) {
    if (!(box->flags & (axis == UI_AXIS_X ? UI_BOX_FLAG_SCROLL_X : UI_BOX_FLAG_SCROLL_Y))) return false;
    const UI_EDGES* p = &box->layout.padding;
    f32 inner = (axis == UI_AXIS_X ? box->rect.w - p->left - p->right : box->rect.h - p->top - p->bottom) - box->style.border_width * 2.0f;
    return box->content_size[axis] > inner + 0.5f;
}

static b8 box_is_clickable(const UI_BOX* box) {
    return (box->flags & UI_BOX_FLAG_CLICKABLE) && !(box->flags & UI_BOX_FLAG_DISABLED);
}

static b8 is_in_subtree(const UI_CONTEXT* context, u32 box_index, UI_ID ancestor_id) {
    if (ancestor_id == UI_ID_NONE) return true;
    for (u32 b = box_index; b != UI_INDEX_NONE; b = context->boxes[b].parent) {
        if (context->boxes[b].id == ancestor_id) return true;
    }
    return false;
}

b8 ui_box_is_inside(UI_ID id, UI_ID ancestor_id) {
    UI_CONTEXT* context = g_ui_context;
    u32 index = context ? map_find(&context->map, id) : UI_INDEX_NONE;
    return index != UI_INDEX_NONE && is_in_subtree(context, index, ancestor_id);
}

static b8 box_is_rtl(const UI_CONTEXT* context, u32 index) {
    for (u32 b = index; b != UI_INDEX_NONE; b = context->boxes[b].parent) {
        if (context->boxes[b].layout.direction != UI_DIRECTION_INHERIT) return context->boxes[b].layout.direction == UI_DIRECTION_RTL;
    }
    return false;
}

void ui_direction_set(E_UI_DIRECTION direction) { g_direction = direction == UI_DIRECTION_RTL ? UI_DIRECTION_RTL : UI_DIRECTION_LTR; }

E_UI_DIRECTION ui_direction_get(void) { return g_direction; }

void ui_motion_reduce_set(b8 is_reduced) { g_motion_is_reduced = is_reduced; }

b8 ui_motion_is_reduced(void) { return g_motion_is_reduced; }

b8 ui_box_is_rtl(const UI_BOX* box) {
    return g_ui_context && box && box_is_rtl(g_ui_context, (u32)(box - g_ui_context->boxes));
}

static f32 ui_clamp_f(f32 value, f32 min, f32 max) {
    return value < min ? min : value > max ? max : value;
}

b8 ui_scrollbar_get(const UI_BOX* box, E_UI_AXIS axis, UI_SCROLLBAR* out_scrollbar) {
    UI_CONTEXT* context = g_ui_context;
    if (!context || !box || !box_can_scroll(box, axis)) return false;
    const f32 width = 8.0f, pad = 2.0f, min_thumb = 24.0f;
    const f32 border = box->style.border_width;
    const UI_EDGES* p = &box->layout.padding;
    const b8 is_rtl = box_is_rtl(context, (u32)(box - context->boxes));
    UI_RECT inner = {box->rect.x + border + pad, box->rect.y + border + pad, box->rect.w - (border + pad) * 2.0f, box->rect.h - (border + pad) * 2.0f};
    // Where both meet, neither covers the other.
    f32 corner = box_can_scroll(box, axis == UI_AXIS_X ? UI_AXIS_Y : UI_AXIS_X) ? width + pad : 0.0f;
    // Right to left, the vertical one is at the left, as in browsers.
    UI_RECT track = axis == UI_AXIS_X ? (UI_RECT){inner.x + (is_rtl ? corner : 0.0f), inner.y + inner.h - width, inner.w - corner, width}
                                      : (UI_RECT){is_rtl ? inner.x : inner.x + inner.w - width, inner.y, width, inner.h - corner};
    f32 length = axis == UI_AXIS_X ? track.w : track.h;
    f32 view = (axis == UI_AXIS_X ? box->rect.w - p->left - p->right : box->rect.h - p->top - p->bottom) - border * 2.0f;
    if (length <= 0.0f || view <= 0.0f) return false;
    f32 size = ui_clamp_f(length * view / box->content_size[axis], min_thumb < length ? min_thumb : length, length);
    out_scrollbar->track = out_scrollbar->thumb = track;
    out_scrollbar->travel = length - size;
    out_scrollbar->max_scroll = box->content_size[axis] - view;
    out_scrollbar->is_reversed = axis == UI_AXIS_X && is_rtl;
    f32 t = ui_clamp_f(box->scroll[axis] / out_scrollbar->max_scroll, 0.0f, 1.0f);
    f32 start = (out_scrollbar->is_reversed ? 1.0f - t : t) * out_scrollbar->travel;
    if (axis == UI_AXIS_X) {
        out_scrollbar->thumb.x += start;
        out_scrollbar->thumb.w = size;
    } else {
        out_scrollbar->thumb.y += start;
        out_scrollbar->thumb.h = size;
    }
    return true;
}

//START Windows
void ui_window_register(UI_BOX* box) {
    UI_CONTEXT* context = g_ui_context;
    if (!context || !box || box->id == UI_ID_NONE) return;
    box->flags |= UI_BOX_FLAG_FLOATING | UI_BOX_FLAG_WINDOW;
    for (u32 i = 0; i < context->window_count; ++i) {
        if (context->window_order[i] == box->id) return;
    }
    if (context->window_count < UI_MAX_WINDOWS) context->window_order[context->window_count++] = box->id;
}

static void window_raise(UI_CONTEXT* context, UI_ID id) {
    u32 at = 0;
    while (at < context->window_count && context->window_order[at] != id) at++;
    if (at >= context->window_count) return;
    for (; at + 1 < context->window_count; ++at) context->window_order[at] = context->window_order[at + 1];
    context->window_order[at] = id;
}

static void window_raise_at(UI_CONTEXT* context, u32 index) {
    for (u32 b = index; b != UI_INDEX_NONE; b = context->boxes[b].parent) {
        if (context->boxes[b].flags & UI_BOX_FLAG_WINDOW) window_raise(context, context->boxes[b].id);
    }
}

void ui_window_raise_id(UI_ID id) {
    UI_CONTEXT* context = g_ui_context;
    if (context) window_raise_at(context, map_find(&context->map, id));
}

// Forgets the windows that are gone and tells the others which is in front.
static void window_order_update(UI_CONTEXT* context) {
    u32 count = 0;
    for (u32 i = 0; i < context->window_count; ++i) {
        u32 index = map_find(&context->map, context->window_order[i]);
        if (!index) continue;
        context->window_order[count++] = context->window_order[i];
        context->boxes[index].layout.float_rank = count;
    }
    context->window_count = count;
}
//END Windows

static UI_ID active_modal_id(const UI_CONTEXT* context) {
    for (i32 i = (i32)context->popup_depth - 1; i >= 0; --i) {
        if (context->popup_stack[i].modal) return context->popup_stack[i].id;
    }
    return UI_ID_NONE;
}

static b8 box_is_in_tool(const UI_CONTEXT* context, u32 index) {
    return context->tool_id != UI_ID_NONE && is_in_subtree(context, index, context->tool_id);
}

// What the pointer does is for the inspector, so popups and the focus stay as they are.
static b8 pointer_is_for_tool(const UI_CONTEXT* context, u32 top) {
    return context->tool_takes_pointer || (top != UI_INDEX_NONE && box_is_in_tool(context, top));
}

// The topmost opaque box at a point, as last drawn. For the inspector, which can pick any, also one that shows nothing.
// `only_tips`: only a box that isn't clickable and has a tooltip, and none that is covered.
static u32 box_find_at_point(const UI_CONTEXT* context, Vector2 point, b8 only_tips) {
    UI_ID modal_id = active_modal_id(context);
    for (u32 i = context->draw_order_count; i > 0; --i) {
        const UI_DRAW_ITEM* item = &context->draw_order[i - 1];
        const UI_BOX* box = &context->boxes[item->box];
        if (item->box == context->root || box->id == UI_ID_NONE || (box->flags & UI_BOX_FLAG_OVERLAY)) continue;
        if (!rect_contains(box->rect, point) || !rect_contains(item->clip, point)) continue;
        if (modal_id != UI_ID_NONE && !is_in_subtree(context, item->box, modal_id) && !box_is_in_tool(context, item->box)) continue;
        if (only_tips && box->tooltip && !(box->flags & UI_BOX_FLAG_CLICKABLE)) return item->box;
        if (box_is_opaque(box) || (context->tool_takes_pointer && !(box->flags & UI_BOX_FLAG_PASS_THROUGH))) return only_tips ? UI_INDEX_NONE : item->box;
    }
    return UI_INDEX_NONE;
}

static u32 box_at_point(const UI_CONTEXT* context, Vector2 point) {
    return box_find_at_point(context, point, false);
}

// The innermost box that takes files at a point, or UI_ID_NONE. One that shows nothing itself counts, too.
static UI_ID file_target_find(const UI_CONTEXT* context, Vector2 point) {
    u32 index = UI_INDEX_NONE;
    if (context->files_on_page) {
        index = map_find(&context->map, context->files_page_id);
        if (!index) return UI_ID_NONE;
    } else {
        const UI_ID modal_id = active_modal_id(context);
        for (u32 i = context->draw_order_count; i > 0 && index == UI_INDEX_NONE; --i) {
            const UI_DRAW_ITEM* item = &context->draw_order[i - 1];
            const UI_BOX* box = &context->boxes[item->box];
            if (item->box == context->root || box->id == UI_ID_NONE || (box->flags & UI_BOX_FLAG_OVERLAY)) continue;
            if (!rect_contains(box->rect, point) || !rect_contains(item->clip, point)) continue;
            if (modal_id != UI_ID_NONE && !is_in_subtree(context, item->box, modal_id)) continue;
            if (box_is_opaque(box) || (box->flags & UI_BOX_FLAG_FILE_TARGET)) index = item->box;
        }
    }
    for (u32 b = index; b != UI_INDEX_NONE; b = context->boxes[b].parent) {
        const UI_BOX* box = &context->boxes[b];
        if ((box->flags & UI_BOX_FLAG_FILE_TARGET) && !(box->flags & UI_BOX_FLAG_DISABLED)) return box->id;
        if (box->flags & (UI_BOX_FLAG_POPUP | UI_BOX_FLAG_MODAL)) break;  // not what is behind it
    }
    return UI_ID_NONE;
}

b8 ui_contains_point(Vector2 point) {
    UI_CONTEXT* context = g_ui_context;
    return context && box_at_point(context, point) != UI_INDEX_NONE;
}

static f32 scroll_start_distance(const UI_CONTEXT* context) {
    return context->pointer.type == UI_POINTER_TYPE_HAND ? UI_HAND_SCROLL_START : UI_TOUCH_SCROLL_START;
}

// Boxes that use dragging themselves: sliders, text inputs, canvases, splitters, title bars.
static b8 box_uses_drag(const UI_BOX* box) {
    return (box->flags & UI_BOX_FLAG_DRAGGABLE) || box->role == UI_ROLE_SLIDER || box->role == UI_ROLE_CUSTOM;
}

// Which way scroll goes when a finger moves right or down.
static f32 scroll_drag_direction(const UI_CONTEXT* context, u32 index, E_UI_AXIS axis) {
    return axis == UI_AXIS_X && box_is_rtl(context, index) ? 1.0f : -1.0f;
}

// The finger let go while it was moving: the content goes on, slower and slower.
static void fling_update(UI_CONTEXT* context) {
    if (context->fling_id == UI_ID_NONE) return;
    u32 index = map_find(&context->map, context->fling_id);
    E_UI_AXIS axis = context->fling_axis;
    f32 dt = context->input.delta_time < UI_ANIMATION_MAX_DELTA ? context->input.delta_time : UI_ANIMATION_MAX_DELTA;
    UI_SCROLLBAR bar;
    b8 stopped = !index || context->pointer.scroll.x != 0.0f || context->pointer.scroll.y != 0.0f || !ui_scrollbar_get(&context->boxes[index], axis, &bar);
    if (!stopped) {
        UI_BOX* box = &context->boxes[index];
        f32 speed = context->fling_velocity * scroll_drag_direction(context, index, axis);
        box->scroll[axis] = ui_clamp_f(box->scroll[axis] + speed * dt, 0.0f, bar.max_scroll);
        context->fling_velocity -= context->fling_velocity * UI_FLING_FRICTION * dt;
        b8 at_end = speed < 0.0f ? box->scroll[axis] <= 0.0f : box->scroll[axis] >= bar.max_scroll;
        stopped = at_end || yabs(context->fling_velocity) < UI_FLING_MIN_SPEED;
    }
    if (stopped) context->fling_id = UI_ID_NONE;
}

// Turns a press into a scroll once a finger or an XR hand moves far enough. What was pressed is then released without a click.
static void touch_scroll_update(UI_CONTEXT* context, u32 top, b8 down) {
    Vector2 pointer = context->pointer.position;
    if (context->press_started) context->touch_scrolling = false;
    if (!down || !ui_pointer_drags_content(&context->pointer)) {
        if (down) context->fling_id = UI_ID_NONE;
        UI_ID scrolled = context->touch_scroll_ids[context->touch_scroll_axis];
        // Without input there are no frames: a long one means that the finger rested before it was lifted.
        // One that is gone, such as a hand in XR that is no longer seen, didn't let go.
        if (!down && context->pointer_present && scrolled != UI_ID_NONE && context->touch_scrolling && context->input.delta_time < 0.1f && yabs(context->touch_velocity) > UI_FLING_START_SPEED) {
            context->fling_id = scrolled;
            context->fling_axis = context->touch_scroll_axis;
            context->fling_velocity = context->touch_velocity;
        }
        context->touch_scroll_ids[UI_AXIS_X] = context->touch_scroll_ids[UI_AXIS_Y] = UI_ID_NONE;
        fling_update(context);
        return;
    }
    if (context->press_started) {
        context->touch_origin = pointer;
        context->touch_last = pointer;
        context->touch_velocity = 0.0f;
        // Decided by what is under the finger when it lands.
        for (u32 axis = 0; axis < 2; ++axis) {
            context->touch_scroll_ids[axis] = UI_ID_NONE;
            for (u32 b = top; b != UI_INDEX_NONE; b = context->boxes[b].parent) {
                const UI_BOX* box = &context->boxes[b];
                if (box_uses_drag(box)) break;
                if (box_can_scroll(box, (E_UI_AXIS)axis)) {
                    context->touch_scroll_ids[axis] = box->id;
                    break;
                }
                if (box->flags & UI_BOX_FLAG_POPUP) break;  // don't scroll what is behind it
            }
        }
        // Catching what still moves isn't a click.
        if (context->fling_id != UI_ID_NONE && context->fling_id == context->touch_scroll_ids[context->fling_axis]) {
            context->touch_scrolling = true;
            context->touch_scroll_axis = context->fling_axis;
        }
        context->fling_id = UI_ID_NONE;
        return;
    }
    if (context->scrollbar_drag_id != UI_ID_NONE) return;
    if (!context->touch_scrolling) {
        f32 dx = yabs(pointer.x - context->touch_origin.x), dy = yabs(pointer.y - context->touch_origin.y);
        E_UI_AXIS axis = dx > dy ? UI_AXIS_X : UI_AXIS_Y;
        if ((axis == UI_AXIS_X ? dx : dy) < scroll_start_distance(context) || context->touch_scroll_ids[axis] == UI_ID_NONE) {
            context->touch_last = pointer;
            return;
        }
        context->touch_scrolling = true;
        context->touch_scroll_axis = axis;
    }
    E_UI_AXIS axis = context->touch_scroll_axis;
    u32 index = map_find(&context->map, context->touch_scroll_ids[axis]);
    if (index != UI_INDEX_NONE) {
        f32 moved = axis == UI_AXIS_X ? pointer.x - context->touch_last.x : pointer.y - context->touch_last.y;
        context->boxes[index].scroll[axis] += moved * scroll_drag_direction(context, index, axis);  // layout clamps
        f32 dt = context->input.delta_time;
        if (dt > 0.0f) context->touch_velocity += (moved / dt - context->touch_velocity) * (dt / (dt + 0.03f));
        // Holding the box itself keeps the pointer with the UI and cancels the click.
        context->active_id = context->touch_scroll_ids[axis];
        context->hot_id = UI_ID_NONE;
    }
    context->touch_last = pointer;
}

// Starts dragging a scrollbar when it was pressed, and moves its box while it is held.
static void scrollbar_drag_update(UI_CONTEXT* context, u32 top, b8 down) {
    if (!down) {
        if (!context->pointer_was_down) context->scrollbar_drag_id = UI_ID_NONE;  // still set when it is let go: that isn't a click
        return;
    }
    Vector2 pointer = context->pointer.position;
    UI_SCROLLBAR bar;
    for (u32 b = context->press_started ? top : UI_INDEX_NONE; b != UI_INDEX_NONE; b = context->boxes[b].parent) {
        const UI_BOX* box = &context->boxes[b];
        for (u32 axis = 0; axis < 2; ++axis) {
            if (!ui_scrollbar_get(box, (E_UI_AXIS)axis, &bar)) continue;
            const UI_RECT around = {bar.track.x - 4.0f, bar.track.y - 4.0f, bar.track.w + 7.0f, bar.track.h + 7.0f};
            if (!rect_contains(around, pointer)) continue;
            f32 past_start = axis == UI_AXIS_X ? pointer.x - bar.thumb.x : pointer.y - bar.thumb.y;
            f32 size = axis == UI_AXIS_X ? bar.thumb.w : bar.thumb.h;
            context->scrollbar_drag_id = box->id;
            context->scrollbar_drag_axis = (E_UI_AXIS)axis;
            context->scrollbar_grab_offset = past_start >= 0.0f && past_start <= size ? past_start : size * 0.5f;
            break;
        }
        if (context->scrollbar_drag_id != UI_ID_NONE || (box->flags & UI_BOX_FLAG_POPUP)) break;
    }
    u32 index = map_find(&context->map, context->scrollbar_drag_id);
    E_UI_AXIS axis = context->scrollbar_drag_axis;
    if (!index || !ui_scrollbar_get(&context->boxes[index], axis, &bar)) return;
    // Holding the box keeps the drag going when the pointer leaves the bar.
    context->active_id = context->scrollbar_drag_id;
    f32 start = axis == UI_AXIS_X ? pointer.x - bar.track.x : pointer.y - bar.track.y;
    f32 t = bar.travel > 0.0f ? ui_clamp_f((start - context->scrollbar_grab_offset) / bar.travel, 0.0f, 1.0f) : 0.0f;
    context->boxes[index].scroll[axis] = (bar.is_reversed ? 1.0f - t : t) * bar.max_scroll;
}

static b8 is_near(Vector2 a, Vector2 b, f32 distance) {
    return yabs(a.x - b.x) <= distance && yabs(a.y - b.y) <= distance;
}

// The nearest box at or above index that has a context menu.
static UI_ID context_menu_owner(const UI_CONTEXT* context, u32 index) {
    for (u32 b = index; b != UI_INDEX_NONE; b = context->boxes[b].parent) {
        if (context->boxes[b].flags & UI_BOX_FLAG_CONTEXT_MENU) return context->boxes[b].id;
        if (context->boxes[b].flags & UI_BOX_FLAG_POPUP) break;
    }
    return UI_ID_NONE;
}

// A press outside a popup closes it, and any popups opened from it. HTML popups aren't laid out
// here: the page reports those presses (ui_event_outside_click).
static void popups_dismiss(UI_CONTEXT* context, u32 top) {
    if (pointer_is_for_tool(context, top)) return;
    while (context->popup_depth > 0) {
        const UI_POPUP_ENTRY* popup = &context->popup_stack[context->popup_depth - 1];
        if (popup->modal || is_in_subtree(context, top, popup->id)) break;
        u32 box = map_find(&context->map, popup->id);
        if (context->html_root && box && is_in_subtree(context, box, context->boxes[context->html_root].id)) break;
        ui_popup_close();
    }
}

static void extra_buttons_update(UI_CONTEXT* context, u32 top) {
    const b8 down[2] = {context->pointer_present && (context->pointer.buttons & UI_POINTER_BUTTON_RIGHT), context->pointer_present && (context->pointer.buttons & UI_POINTER_BUTTON_MIDDLE)};
    for (u32 i = 0; i < 2; ++i) {
        context->extra_clicked_id[i] = UI_ID_NONE;
        if (down[i] && !context->extra_was_down[i]) {
            window_raise_at(context, top);
            popups_dismiss(context, top);
            context->extra_active_id[i] = context->hot_id;
            if (i == UI_EXTRA_CLICK_RIGHT) context->right_menu_id = context_menu_owner(context, top);
        } else if (!down[i] && context->extra_was_down[i]) {
            if (context->extra_active_id[i] == context->hot_id) context->extra_clicked_id[i] = context->hot_id;
            context->extra_active_id[i] = UI_ID_NONE;
            if (i == UI_EXTRA_CLICK_RIGHT) {
                if (context->right_menu_id != UI_ID_NONE && context->right_menu_id == context_menu_owner(context, top)) {
                    context->context_menu_id = context->right_menu_id;
                    context->context_menu_point = context->pointer.position;
                }
                context->right_menu_id = UI_ID_NONE;
            }
        }
        context->extra_was_down[i] = down[i];
    }
}

// A finger held still. One that opens a context menu no longer clicks or scrolls.
static void long_press_update(UI_CONTEXT* context, u32 top, b8 down) {
    context->long_pressed_id = UI_ID_NONE;
    if (context->press_started) {
        context->press_time = context->time;
        context->press_point = context->pointer.position;
        context->press_menu_id = context_menu_owner(context, top);
        context->long_press_waiting = ui_pointer_drags_content(&context->pointer) && (context->active_id != UI_ID_NONE || context->press_menu_id != UI_ID_NONE);
    }
    if (!down || context->touch_scrolling || context->dragging || !is_near(context->pointer.position, context->press_point, scroll_start_distance(context))) {
        context->long_press_waiting = false;
    }
    if (!context->long_press_waiting || context->time - context->press_time < UI_LONG_PRESS_TIME) return;
    context->long_press_waiting = false;
    context->long_pressed_id = context->active_id;
    if (context->press_menu_id != UI_ID_NONE) {
        ui_haptic(UI_HAPTIC_LONG_PRESS);
        context->context_menu_id = context->press_menu_id;
        context->context_menu_point = context->pointer.position;
        context->active_id = UI_ID_NONE;
        context->drag_candidate_id = UI_ID_NONE;
        context->touch_scroll_ids[UI_AXIS_X] = context->touch_scroll_ids[UI_AXIS_Y] = UI_ID_NONE;
    }
}

static E_UI_CURSOR cursor_find(const UI_CONTEXT* context, u32 top) {
    u32 active = map_find(&context->map, context->active_id);
    for (u32 b = active ? active : top; b != UI_INDEX_NONE; b = context->boxes[b].parent) {
        const UI_BOX* box = &context->boxes[b];
        if (box->flags & UI_BOX_FLAG_DISABLED) return UI_CURSOR_ARROW;
        if (box->style.cursor != UI_CURSOR_DEFAULT) return box->style.cursor;
        // The same as the web page's CSS (web/ui_dom.js).
        if (box->flags & UI_BOX_FLAG_DRAGGABLE) return UI_CURSOR_MOVE;
        if (box->role == UI_ROLE_TEXT_INPUT || (box->flags & UI_BOX_FLAG_SELECTABLE)) return UI_CURSOR_TEXT;
        if (box->role == UI_ROLE_BUTTON || box->role == UI_ROLE_CHECKBOX || box->role == UI_ROLE_SLIDER) return UI_CURSOR_HAND;
        if (box->role == UI_ROLE_CUSTOM) return UI_CURSOR_CROSSHAIR;
        if (box->flags & UI_BOX_FLAG_POPUP) break;
    }
    return top != UI_INDEX_NONE ? UI_CURSOR_ARROW : UI_CURSOR_DEFAULT;
}

//START Zoom
static f32 wheel_zoom_factor(f32 scroll) {
    f32 steps = yabs(scroll);
    if (steps > UI_ZOOM_MAX_STEPS) steps = UI_ZOOM_MAX_STEPS;
    f32 factor = 1.0f;
    for (; steps >= 1.0f; steps -= 1.0f) factor *= UI_ZOOM_STEP;
    factor *= 1.0f + (UI_ZOOM_STEP - 1.0f) * steps;  // touchpads scroll by parts of a step
    return scroll < 0.0f ? 1.0f / factor : factor;
}

// The UI_BOX_FLAG_ZOOM box at or above index.
static UI_ID zoom_box_find(const UI_CONTEXT* context, u32 index) {
    for (u32 b = index; b != UI_INDEX_NONE; b = context->boxes[b].parent) {
        if (context->boxes[b].flags & UI_BOX_FLAG_ZOOM) return context->boxes[b].id;
        if (context->boxes[b].flags & UI_BOX_FLAG_POPUP) break;
    }
    return UI_ID_NONE;
}

static f32 finger_distance(Vector2 a, Vector2 b) {
    const f32 x = b.x - a.x, y = b.y - a.y;
    const f32 distance = ysqrt(x * x + y * y);
    return distance > UI_ZOOM_MIN_DISTANCE ? distance : UI_ZOOM_MIN_DISTANCE;
}

// Two fingers on the same UI_BOX_FLAG_ZOOM box zoom it. What the first one pressed is let go without a click.
static void finger_zoom_update(UI_CONTEXT* context) {
    const UI_INPUT* input = &context->input;
    const UI_POINTER* fingers[2] = {0};
    const UI_POINTER* zooming[2] = {0};
    u32 count = 0;
    for (u32 i = 0; i < input->pointer_count; ++i) {
        const UI_POINTER* pointer = &input->pointers[i];
        if (pointer->type != UI_POINTER_TYPE_TOUCH || !(pointer->buttons & UI_POINTER_BUTTON_LEFT)) continue;
        if (count < 2) fingers[count] = pointer;
        count++;
        for (u32 f = 0; f < 2; ++f) {
            if (context->finger_zoom_id != UI_ID_NONE && pointer->id == context->finger_zoom_pointers[f]) zooming[f] = pointer;
        }
    }
    context->zoom = (UI_ZOOM){.factor = context->pointer.zoom > 0.0f ? context->pointer.zoom : 1.0f, .point = context->pointer.position};
    if (context->finger_zoom_id != UI_ID_NONE && !(zooming[0] && zooming[1])) context->finger_zoom_id = UI_ID_NONE;
    if (context->finger_zoom_id == UI_ID_NONE && count == 2) {
        // The page tells it for HTML, which isn't laid out here.
        UI_ID box = context->pending_zoom_id;
        if (box == UI_ID_NONE) {
            box = zoom_box_find(context, box_at_point(context, fingers[0]->position));
            if (box != zoom_box_find(context, box_at_point(context, fingers[1]->position))) box = UI_ID_NONE;
        }
        if (box != UI_ID_NONE) {
            context->finger_zoom_id = box;
            context->pointer_cancelled = true;
            context->fingers_ignored = true;
            for (u32 f = 0; f < 2; ++f) {
                zooming[f] = fingers[f];
                context->finger_zoom_pointers[f] = fingers[f]->id;
                context->finger_zoom_last[f] = fingers[f]->position;
            }
        }
    }
    if (context->finger_zoom_id != UI_ID_NONE) {
        const Vector2 *last = context->finger_zoom_last, a = zooming[0]->position, b = zooming[1]->position;
        const Vector2 middle = {{{(a.x + b.x) * 0.5f, (a.y + b.y) * 0.5f}}};
        context->zoom = (UI_ZOOM){.factor = finger_distance(a, b) / finger_distance(last[0], last[1]),
                                  .point = middle,
                                  .pan = {{{middle.x - (last[0].x + last[1].x) * 0.5f, middle.y - (last[0].y + last[1].y) * 0.5f}}}};
        context->finger_zoom_last[0] = a;
        context->finger_zoom_last[1] = b;
    }
    if (!count) context->fingers_ignored = false;
    if (context->fingers_ignored) {
        context->pointer_down = false;
        context->pointer.buttons = 0;
    }
}
//END Zoom

// Hit-tests the boxes as last drawn. The topmost opaque box under the pointer decides: the
// nearest clickable box at or above it in the tree becomes hot, and the nearest scrollable one
// takes the wheel.
static void interaction_update(UI_CONTEXT* context) {
    const UI_INPUT* input = &context->input;
    finger_zoom_update(context);
    const u32 under = context->pointer_present ? box_at_point(context, context->pointer.position) : UI_INDEX_NONE;
    const u32 top = context->tool_takes_pointer && !box_is_in_tool(context, under) ? UI_INDEX_NONE : under;

    context->hot_id = UI_ID_NONE;
    for (u32 b = top; b != UI_INDEX_NONE; b = context->boxes[b].parent) {
        if (box_is_clickable(&context->boxes[b])) {
            context->hot_id = context->boxes[b].id;
            break;
        }
        if (context->boxes[b].flags & UI_BOX_FLAG_POPUP) break;
    }
    const u32 tip = top != UI_INDEX_NONE ? box_find_at_point(context, context->pointer.position, true) : UI_INDEX_NONE;
    context->tip_id = tip != UI_INDEX_NONE ? context->boxes[tip].id : UI_ID_NONE;
    if (context->tip_pressed_id != context->hot_id) context->tip_pressed_id = UI_ID_NONE;
    context->zoom_id = context->finger_zoom_id != UI_ID_NONE ? context->finger_zoom_id : context->pending_zoom_id;
    context->pending_zoom_id = UI_ID_NONE;
    if (context->zoom_id == UI_ID_NONE) context->zoom_id = zoom_box_find(context, top);

    if (context->pointer.scroll.x != 0.0f || context->pointer.scroll.y != 0.0f) {
        b8 scrolled_x = context->pointer.scroll.x == 0.0f, scrolled_y = context->pointer.scroll.y == 0.0f;
        for (u32 b = under; b != UI_INDEX_NONE && !(scrolled_x && scrolled_y); b = context->boxes[b].parent) {
            UI_BOX* box = &context->boxes[b];
            if (!scrolled_y && box_can_scroll(box, UI_AXIS_Y)) {
                box->scroll[UI_AXIS_Y] -= context->pointer.scroll.y * UI_SCROLL_STEP;  // layout clamps
                scrolled_y = true;
            }
            if (!scrolled_x && box_can_scroll(box, UI_AXIS_X)) {
                box->scroll[UI_AXIS_X] -= context->pointer.scroll.x * UI_SCROLL_STEP;
                scrolled_x = true;
            }
            if (box->flags & UI_BOX_FLAG_POPUP) break;  // don't scroll what is behind it
        }
    }

    b8 down = context->pointer_present && context->pointer_down;
    context->clicked_id = UI_ID_NONE;
    context->double_clicked_id = UI_ID_NONE;
    context->time += input->delta_time;
    if (context->pointer_cancelled) {
        context->pointer_cancelled = false;
        if (!context->drag_is_external) context->drag_box_id = UI_ID_NONE;
        context->active_id = UI_ID_NONE;
        context->dragging = false;
        context->drag_source_id = UI_ID_NONE;
        context->drag_candidate_id = UI_ID_NONE;
        context->touch_scroll_ids[UI_AXIS_X] = context->touch_scroll_ids[UI_AXIS_Y] = UI_ID_NONE;
        context->pointer_was_down = down;  // neither a press nor a release
        context->long_press_waiting = false;
        context->extra_was_down[UI_EXTRA_CLICK_RIGHT] = context->pointer_present && (context->pointer.buttons & UI_POINTER_BUTTON_RIGHT);
        context->extra_was_down[UI_EXTRA_CLICK_MIDDLE] = context->pointer_present && (context->pointer.buttons & UI_POINTER_BUTTON_MIDDLE);
        context->extra_active_id[UI_EXTRA_CLICK_RIGHT] = UI_ID_NONE;
        context->extra_active_id[UI_EXTRA_CLICK_MIDDLE] = UI_ID_NONE;
        context->right_menu_id = UI_ID_NONE;
    }
    context->press_started = down && !context->pointer_was_down;
    touch_scroll_update(context, top, down);
    if (context->press_started) {
        context->press_is_touch = context->pointer.type == UI_POINTER_TYPE_TOUCH;
        window_raise_at(context, top);
        popups_dismiss(context, top);
        context->active_id = context->hot_id;
        b8 is_again = context->press_id == context->hot_id && context->time - context->press_time <= UI_DOUBLE_CLICK_TIME &&
                      is_near(context->pointer.position, context->press_point, UI_DOUBLE_CLICK_DISTANCE);
        context->press_count = is_again ? context->press_count + 1 : 1;
        context->press_id = context->hot_id;
        // A press anywhere else takes keyboard focus away; a text input pressed takes it back.
        if (context->focused_id != UI_ID_NONE && context->hot_id != context->focused_id && !pointer_is_for_tool(context, top)) {
            ui_focus_set(UI_ID_NONE);
        }
    } else if (!down && context->pointer_was_down) {
        if (context->dragging && !context->drag_is_page) {
            context->drop_occurred = true;
            context->drop_is_page = false;
            context->dropped_type = context->drag_payload.type;
            context->dropped_id = context->drag_payload.id;
            context->dropped_source_id = context->drag_source_id;
            context->dragging = false;
            context->drag_source_id = UI_ID_NONE;
        }
        if (!context->drag_is_page) context->drag_candidate_id = UI_ID_NONE;
        if (context->active_id != UI_ID_NONE && context->active_id == context->hot_id && !context->touch_scrolling && context->scrollbar_drag_id == UI_ID_NONE) {
            context->clicked_id = context->active_id;
            if (context->clicked_id == context->last_click_id && context->time - context->last_click_time <= UI_DOUBLE_CLICK_TIME &&
                is_near(context->pointer.position, context->last_click_point, UI_DOUBLE_CLICK_DISTANCE)) {
                context->double_clicked_id = context->clicked_id;
                context->last_click_id = UI_ID_NONE;  // a third click starts over
            } else {
                context->last_click_id = context->clicked_id;
                context->last_click_time = context->time;
                context->last_click_point = context->pointer.position;
            }
        }
        context->active_id = UI_ID_NONE;
    }
    scrollbar_drag_update(context, top, down);
    long_press_update(context, top, down);
    extra_buttons_update(context, top);
    context->cursor = cursor_find(context, top);
    context->pointer_was_down = down;
    context->wants_pointer = under != UI_INDEX_NONE || context->active_id != UI_ID_NONE;

    // Hover, press, and focus animations.
    // The first frame after idle rendering slept has a long delta: don't jump to the end.
    context->animation_delta = input->delta_time < UI_ANIMATION_MAX_DELTA ? input->delta_time : UI_ANIMATION_MAX_DELTA;
    context->animating = context->fling_id != UI_ID_NONE;
    context->redraw_after = UI_FRAME_DELAY_NONE;
    for (u32 i = 1; i < context->box_capacity; ++i) {
        UI_BOX* box = &context->boxes[i];
        if (box->id == UI_ID_NONE) continue;
        const f32 step = animation_step_get(context, box);
        if (box->flags & UI_BOX_FLAG_CLICKABLE) {
            f32 hot = box->id == context->hot_id ? 1.0f : 0.0f;
            f32 active = box->id == context->active_id ? 1.0f : 0.0f;
            context->animating |= animate(&box->hot_t, hot, step);
            context->animating |= animate(&box->active_t, active, step);
        }
        if (box->flags & (UI_BOX_FLAG_FOCUSABLE | UI_BOX_FLAG_SCROLL_X | UI_BOX_FLAG_SCROLL_Y)) {
            f32 focus = box->id == context->focused_id && !context->focus_is_quiet ? 1.0f : 0.0f;
            context->animating |= animate(&box->focus_t, focus, step);
        }
    }
}

// The clip rectangle for a box's children: overflow is clipped at the inside of the border.
static UI_RECT child_clip(const UI_BOX* box, UI_RECT clip) {
    if (!(box->flags & (UI_BOX_FLAG_CLIP | UI_BOX_FLAG_SCROLL_X | UI_BOX_FLAG_SCROLL_Y))) return clip;
    f32 border = box->style.border_width;
    UI_RECT inner = {box->rect.x + border, box->rect.y + border, box->rect.w - border * 2.0f, box->rect.h - border * 2.0f};
    return rect_intersect(clip, inner);
}

// The clip of a floating box. The browser shows those that aren't anchored in their parent unclipped, too.
static UI_RECT float_clip(const UI_CONTEXT* context, const UI_BOX* box, UI_RECT parent_clip) {
    return box->layout.float_anchor == UI_FLOAT_PARENT ? parent_clip : context->boxes[context->root].rect;
}

// Appends a box and its non-floating descendants in tree order.
static void draw_order_visit(UI_CONTEXT* context, u32 index, UI_RECT clip) {
    UI_BOX* box = &context->boxes[index];
    context->draw_order[context->draw_order_count++] = (UI_DRAW_ITEM){index, clip};
    // Boxes come after the one they are in, wherever they float.
    box->opacity = (box->parent != UI_INDEX_NONE ? context->boxes[box->parent].opacity : 1.0f) * (1.0f - box->style.transparency);
    clip = child_clip(box, clip);
    for (u32 c = box->first_child; c != UI_INDEX_NONE; c = context->boxes[c].next_sibling) {
        if (!(context->boxes[c].flags & UI_BOX_FLAG_FLOATING)) draw_order_visit(context, c, clip);
    }
}

static void draw_order_float(UI_CONTEXT* context, u32 index, UI_RECT clip, b8 has_windows);

// The boxes that float in a drawn one, popups excepted. Windows come later, except in another window or a popup.
static void draw_order_floats(UI_CONTEXT* context, u32 item_index, b8 has_windows) {
    const UI_DRAW_ITEM item = context->draw_order[item_index];
    const UI_BOX* parent = &context->boxes[item.box];
    const UI_RECT clip = child_clip(parent, item.clip);
    for (u32 c = parent->first_child; c != UI_INDEX_NONE; c = context->boxes[c].next_sibling) {
        const UI_BOX* box = &context->boxes[c];
        if (!(box->flags & UI_BOX_FLAG_FLOATING) || (box->flags & (UI_BOX_FLAG_POPUP | UI_BOX_FLAG_OVERLAY | UI_BOX_FLAG_TOPMOST))) continue;
        if (box->layout.float_rank && !has_windows) continue;
        draw_order_float(context, c, float_clip(context, box, clip), has_windows);
    }
}

// A floating box with everything that floats in it, so that the next one covers all of it, as in a browser.
static void draw_order_float(UI_CONTEXT* context, u32 index, UI_RECT clip, b8 has_windows) {
    const u32 first = context->draw_order_count;
    draw_order_visit(context, index, clip);
    const u32 end = context->draw_order_count;
    for (u32 i = first; i < end; ++i) draw_order_floats(context, i, has_windows);
}

// A window in another one is drawn with that.
static void draw_order_window(UI_CONTEXT* context, u32 window) {
    if (!window) return;
    for (u32 b = context->boxes[window].parent; b != UI_INDEX_NONE; b = context->boxes[b].parent) {
        if (context->boxes[b].flags & UI_BOX_FLAG_WINDOW) return;
    }
    u32 parent = 0;
    while (parent < context->draw_order_count && context->draw_order[parent].box != context->boxes[window].parent) parent++;
    if (parent >= context->draw_order_count) return;  // in a popup, or in the page's HTML
    const UI_DRAW_ITEM item = context->draw_order[parent];
    draw_order_float(context, window, child_clip(&context->boxes[item.box], item.clip), true);
}

// Tree order, then what floats in it, then the boxes that float in the root, then the windows from the back to the
// front. Each keeps the clip of its ancestors. Popups come next, clipped only by the window, and topmost boxes and
// overlays come last.
static void draw_order_build(UI_CONTEXT* context) {
    context->draw_order_count = 0;
    if (!context->root) return;
    const UI_BOX* root = &context->boxes[context->root];
    draw_order_visit(context, context->root, root->rect);
    const u32 tree_end = context->draw_order_count;
    for (u32 i = 1; i < tree_end; ++i) draw_order_floats(context, i, false);
    draw_order_floats(context, 0, false);
    for (u32 i = 0; i < context->window_count; ++i) draw_order_window(context, map_find(&context->map, context->window_order[i]));
    for (u32 i = 0; i < context->draw_order_count; ++i) {
        for (u32 c = context->boxes[context->draw_order[i].box].first_child; c != UI_INDEX_NONE; c = context->boxes[c].next_sibling) {
            const u32 flags = context->boxes[c].flags;
            if ((flags & UI_BOX_FLAG_FLOATING) && (flags & UI_BOX_FLAG_POPUP) && !(flags & (UI_BOX_FLAG_OVERLAY | UI_BOX_FLAG_TOPMOST))) draw_order_float(context, c, root->rect, true);
        }
    }
    for (u32 c = root->first_child; c != UI_INDEX_NONE; c = context->boxes[c].next_sibling) {
        if (context->boxes[c].flags & UI_BOX_FLAG_TOPMOST) draw_order_float(context, c, root->rect, true);
    }
    for (u32 c = root->first_child; c != UI_INDEX_NONE; c = context->boxes[c].next_sibling) {
        if ((context->boxes[c].flags & (UI_BOX_FLAG_OVERLAY | UI_BOX_FLAG_TOPMOST)) == UI_BOX_FLAG_OVERLAY) draw_order_visit(context, c, root->rect);
    }
}

static b8 pointer_was_held(const UI_CONTEXT* context, u32 id) {
    for (u32 i = 0; i < context->pointers_held_count; ++i) {
        if (context->pointers_held[i] == id) return true;
    }
    return false;
}

// Picks the pointer that works the UI this frame. One that was already held down while another was
// working the UI doesn't take over: it would look like a press.
static void pointer_choose(UI_CONTEXT* context) {
    const UI_INPUT* input = &context->input;
    b8 was_present = context->pointer_present;
    b8 was_held = was_present && context->pointer.buttons;
    const UI_POINTER *current = 0, *pressed = 0, *idle = 0;
    for (u32 i = 0; i < input->pointer_count; ++i) {
        const UI_POINTER* pointer = &input->pointers[i];
        b8 held_before = pointer_was_held(context, pointer->id);
        if (was_present && pointer->id == context->pointer.id) current = pointer;
        if (pointer->buttons && !held_before && !pressed) pressed = pointer;
        if (!pointer->buttons && !held_before && !idle) idle = pointer;
    }
    // A held one stays, also for the frame of its release. If it is gone, that press ends first.
    const UI_POINTER* chosen = was_held ? current : pressed ? pressed : current ? current : idle;
    context->pointer_present = chosen != 0;
    context->pointer_has_moved = chosen && (chosen->position.x != context->pointer.position.x || chosen->position.y != context->pointer.position.y);
    if (chosen) {
        context->pointer = *chosen;
    } else {
        context->pointer.buttons = 0;
        context->pointer.scroll = (Vector2){{{0.0f, 0.0f}}};
        context->pointer.zoom = 0.0f;
    }
    context->pointer_down = (context->pointer.buttons & UI_POINTER_BUTTON_LEFT) != 0;
    context->pointers_held_count = 0;
    for (u32 i = 0; i < input->pointer_count; ++i) {
        if (input->pointers[i].buttons) context->pointers_held[context->pointers_held_count++] = input->pointers[i].id;
    }
}

void ui_input_set(const UI_INPUT* input) {
    UI_CONTEXT* context = g_ui_context;
    if (!context || !input) return;
    context->input = *input;
    if (context->input.pointer_count > UI_MAX_POINTERS) context->input.pointer_count = UI_MAX_POINTERS;
    pointer_choose(context);
}

void ui_haptic(E_UI_HAPTIC haptic) {
    UI_CONTEXT* context = g_ui_context;
    if (context && context->press_is_touch && (u32)haptic + 1 > context->haptic_wanted) context->haptic_wanted = (u32)haptic + 1;
}

void ui_pointer_cancel(void) {
    UI_CONTEXT* context = g_ui_context;
    if (context) context->pointer_cancelled = true;
}

UI_SIGNAL ui_box_signal(const UI_BOX* box) {
    UI_SIGNAL signal = {0};
    UI_CONTEXT* context = g_ui_context;
    if (!context || !box || box->id == UI_ID_NONE) return signal;
    signal.hovered = box->id == context->hot_id;
    signal.pressed = box->id == context->active_id;
    signal.press_started = signal.pressed && context->press_started;
    signal.double_clicked = box->id == context->double_clicked_id;
    signal.right_clicked = box->id == context->extra_clicked_id[UI_EXTRA_CLICK_RIGHT];
    signal.middle_clicked = box->id == context->extra_clicked_id[UI_EXTRA_CLICK_MIDDLE];
    signal.long_pressed = box->id == context->long_pressed_id;
    for (u32 i = 0; i < context->external_extra_click_count; ++i) {
        if (context->external_extra_clicks[i].id != box->id) continue;
        switch (context->external_extra_clicks[i].kind) {
            case UI_EXTRA_CLICK_RIGHT: signal.right_clicked = true; break;
            case UI_EXTRA_CLICK_MIDDLE: signal.middle_clicked = true; break;
            case UI_EXTRA_CLICK_DOUBLE: signal.double_clicked = true; break;
        }
    }
    signal.focused = box->id == context->focused_id;
    signal.activated = box->id == context->activated_id;
    signal.clicked = box->id == context->clicked_id || signal.activated;
    signal.edit_started = box->id == context->edit_started_id;
    signal.edit_committed = box->id == context->edit_committed_id;
    for (u32 i = 0; i < context->external_click_count && !signal.clicked; ++i) {
        signal.clicked = context->external_clicks[i] == box->id;
    }
    return signal;
}

void ui_event_click(UI_ID id) {
    UI_CONTEXT* context = g_ui_context;
    if (!context || id == UI_ID_NONE) return;
    if (context->pending_click_count >= UI_MAX_EXTERNAL_CLICKS) {
        PRINT_WARNING("UI: more than %u clicks queued in one frame; dropping one.", UI_MAX_EXTERNAL_CLICKS);
        return;
    }
    context->pending_clicks[context->pending_click_count++] = id;
}

void ui_event_extra_click(UI_ID id, E_UI_EXTRA_CLICK kind) {
    UI_CONTEXT* context = g_ui_context;
    if (!context || id == UI_ID_NONE || context->pending_extra_click_count >= UI_MAX_EXTERNAL_CLICKS) return;
    context->pending_extra_clicks[context->pending_extra_click_count++] = (UI_EXTERNAL_EXTRA_CLICK){id, kind};
}

void ui_event_context_menu(UI_ID id, Vector2 point) {
    UI_CONTEXT* context = g_ui_context;
    if (!context) return;
    context->pending_context_menu_id = id;
    context->pending_context_menu_point = point;
}

b8 ui_context_menu_requested(const UI_BOX* box, Vector2* out_point) {
    UI_CONTEXT* context = g_ui_context;
    if (!context || !box || box->id == UI_ID_NONE || context->context_menu_id != box->id) return false;
    if (out_point) *out_point = context->context_menu_point;
    return true;
}

E_UI_CURSOR ui_cursor_get(void) {
    UI_CONTEXT* context = g_ui_context;
    return context ? context->cursor : UI_CURSOR_DEFAULT;
}

void ui_event_value(UI_ID id, f32 value) {
    UI_CONTEXT* context = g_ui_context;
    if (!context || id == UI_ID_NONE) return;
    // Coalesce multiple slider drag updates for the same box within one frame.
    for (u32 i = 0; i < context->pending_value_count; ++i) {
        if (!context->pending_values[i].is_scroll && context->pending_values[i].id == id) {
            context->pending_values[i].value = value;
            return;
        }
    }
    if (context->pending_value_count >= UI_MAX_EXTERNAL_VALUES) return;
    context->pending_values[context->pending_value_count++] = (UI_EXTERNAL_VALUE){.id = id, .value = value};
}

void ui_event_scroll(UI_ID id, f32 x, f32 y) {
    UI_CONTEXT* context = g_ui_context;
    if (!context || id == UI_ID_NONE) return;
    for (u32 i = 0; i < context->pending_value_count; ++i) {
        if (context->pending_values[i].is_scroll && context->pending_values[i].id == id) {
            context->pending_values[i].value = x;
            context->pending_values[i].secondary = y;
            return;
        }
    }
    if (context->pending_value_count >= UI_MAX_EXTERNAL_VALUES) return;
    context->pending_values[context->pending_value_count++] = (UI_EXTERNAL_VALUE){.id = id, .value = x, .secondary = y, .is_scroll = true};
}

b8 ui_box_external_value(const UI_BOX* box, f32* out_value) {
    UI_CONTEXT* context = g_ui_context;
    if (!context || !box || box->id == UI_ID_NONE) return false;
    for (u32 i = 0; i < context->external_value_count; ++i) {
        if (!context->external_values[i].is_scroll && context->external_values[i].id == box->id) {
            if (out_value) *out_value = context->external_values[i].value;
            return true;
        }
    }
    return false;
}

void ui_event_drag(UI_ID id, f32 dx, f32 dy) {
    UI_CONTEXT* context = g_ui_context;
    if (!context || id == UI_ID_NONE) return;
    for (u32 i = 0; i < context->pending_drag_count; ++i) {
        if (context->pending_drags[i].id == id) {
            context->pending_drags[i].value += dx;
            context->pending_drags[i].secondary += dy;
            return;
        }
    }
    if (context->pending_drag_count >= UI_MAX_EXTERNAL_VALUES) return;
    context->pending_drags[context->pending_drag_count++] = (UI_EXTERNAL_VALUE){.id = id, .value = dx, .secondary = dy};
}

b8 ui_box_external_drag(const UI_BOX* box, f32* out_dx, f32* out_dy) {
    UI_CONTEXT* context = g_ui_context;
    if (!context || !box || box->id == UI_ID_NONE) return false;
    for (u32 i = 0; i < context->external_drag_count; ++i) {
        if (context->external_drags[i].id == box->id) {
            if (out_dx) *out_dx = context->external_drags[i].value;
            if (out_dy) *out_dy = context->external_drags[i].secondary;
            return true;
        }
    }
    return false;
}

void ui_event_touch(UI_ID id) {
    UI_CONTEXT* context = g_ui_context;
    if (!context || id == UI_ID_NONE) return;
    for (u32 i = 0; i < context->pending_value_count; ++i) {
        if (!context->pending_values[i].is_scroll && context->pending_values[i].id == id) context->pending_values[i].is_touch = true;
    }
    for (u32 i = 0; i < context->pending_drag_count; ++i) {
        if (context->pending_drags[i].id == id) context->pending_drags[i].is_touch = true;
    }
    context->press_is_touch = true;
}

b8 ui_box_external_touch(const UI_BOX* box) {
    UI_CONTEXT* context = g_ui_context;
    if (!context || !box || box->id == UI_ID_NONE) return false;
    for (u32 i = 0; i < context->external_value_count; ++i) {
        if (context->external_values[i].id == box->id && context->external_values[i].is_touch) return true;
    }
    for (u32 i = 0; i < context->external_drag_count; ++i) {
        if (context->external_drags[i].id == box->id && context->external_drags[i].is_touch) return true;
    }
    return false;
}

void ui_event_press(UI_ID id, Vector2 point, b8 is_touch) {
    UI_CONTEXT* context = g_ui_context;
    const UI_BOX* box = ui_box_from_id(id);
    if (!box) return;
    ui_window_raise_id(id);
    if (box->flags & (UI_BOX_FLAG_DRAGGABLE | UI_BOX_FLAG_DRAG_SOURCE)) context->press_is_touch = is_touch;
    if (box->flags & UI_BOX_FLAG_DRAG_SOURCE) {
        context->pending_source_id = id;
        context->pending_source_point = context->pending_source_position = point;
        context->pending_source_moved = context->pending_source_held = false;
    }
    if (!(box->flags & UI_BOX_FLAG_DRAGGABLE)) return;
    context->pending_press_id = id;
    context->pending_press_point = point;
}

void ui_event_source(E_UI_SOURCE_EVENT event, UI_ID over, Vector2 point) {
    UI_CONTEXT* context = g_ui_context;
    if (!context) return;
    if (event == UI_SOURCE_MOVED) {
        context->pending_source_moved = true;
        context->pending_source_position = point;
    } else if (event == UI_SOURCE_HELD) {
        context->pending_source_held = true;
    } else if (context->pending_source_id != UI_ID_NONE) {
        context->pending_source_id = UI_ID_NONE;  // pressed and let go within one frame: a click
    } else if (event == UI_SOURCE_RELEASED) {
        context->pending_source_released = true;
        context->pending_drop_id = over;
        context->pending_release_point = point;
    } else {
        context->pending_source_cancelled = true;
    }
}

void ui_event_release(UI_ID id, b8 is_cancelled) {
    UI_CONTEXT* context = g_ui_context;
    if (!context) return;
    if (is_cancelled) context->drag_box_id = context->pending_press_id = UI_ID_NONE;
    else context->pending_release_id = id;
}

u32 ui_box_drag(const UI_BOX* box, Vector2* out_point, Vector2* out_moved) {
    UI_CONTEXT* context = g_ui_context;
    if (!context || !box || box->id == UI_ID_NONE) return 0;
    u32 result = 0;
    UI_SIGNAL signal = ui_box_signal(box);
    b8 is_external = context->external_press_id == box->id;
    if (signal.press_started || is_external) {
        context->drag_box_id = box->id;
        context->drag_is_external = is_external;
        context->drag_point = is_external ? context->external_press_point : context->pointer.position;
        context->drag_moved = (Vector2){{{0.0f, 0.0f}}};
        result |= UI_DRAG_STARTED;
    }
    if (context->drag_box_id != box->id) return 0;
    b8 is_held = signal.pressed;
    if (context->drag_is_external) {
        f32 dx = 0.0f, dy = 0.0f;
        ui_box_external_drag(box, &dx, &dy);
        context->drag_moved.x += dx;
        context->drag_moved.y += dy;
        is_held = context->external_release_id != box->id;
    } else {
        context->drag_moved = (Vector2){{{context->pointer.position.x - context->drag_point.x, context->pointer.position.y - context->drag_point.y}}};
    }
    if (!is_held) context->drag_box_id = UI_ID_NONE;
    if (out_point) *out_point = context->drag_point;
    if (out_moved) *out_moved = context->drag_moved;
    return result | (is_held ? UI_DRAG_HELD : UI_DRAG_RELEASED);
}

void ui_event_hover(UI_ID id) {
    UI_CONTEXT* context = g_ui_context;
    if (context) context->external_hover_id = id;
}

void ui_event_box_key(UI_ID id, E_UI_KEY key) {
    UI_CONTEXT* context = g_ui_context;
    if (!context) return;
    context->pending_key_id = id;
    context->pending_key = key;
}

void ui_event_pointer(UI_ID id, f32 x, f32 y, u32 buttons, u32 phase) {
    UI_CONTEXT* context = g_ui_context;
    if (!context || id == UI_ID_NONE) return;
    // Keep the latest move per box, preserve down/up transitions.
    if (phase == 0) {
        for (u32 i = 0; i < context->pending_pointer_count; ++i) {
            if (context->pending_pointers[i].id == id && context->pending_pointers[i].phase == 0) {
                context->pending_pointers[i] = (UI_EXTERNAL_POINTER){id, x, y, buttons, phase};
                return;
            }
        }
    }
    if (context->pending_pointer_count >= UI_MAX_EXTERNAL_VALUES) return;
    context->pending_pointers[context->pending_pointer_count++] = (UI_EXTERNAL_POINTER){id, x, y, buttons, phase};
}

b8 ui_box_external_pointer(const UI_BOX* box, UI_EXTERNAL_POINTER* out_pointer) {
    UI_CONTEXT* context = g_ui_context;
    if (!context || !box || box->id == UI_ID_NONE) return false;
    b8 found = false;
    for (u32 i = 0; i < context->external_pointer_count; ++i) {
        if (context->external_pointers[i].id == box->id) {
            if (out_pointer) *out_pointer = context->external_pointers[i];
            found = true;
        }
    }
    return found;
}

void ui_event_rect(UI_ID id, UI_RECT rect) {
    UI_BOX* box = ui_box_from_id(id);
    if (box) box->rect = rect;
}

void ui_event_wheel(f32 delta) {
    UI_CONTEXT* context = g_ui_context;
    if (!context) return;
    context->pending_wheel += delta;
}

void ui_event_zoom_over(UI_ID id) {
    UI_CONTEXT* context = g_ui_context;
    if (context) context->pending_zoom_id = id;
}

b8 ui_box_zoom(const UI_BOX* box, UI_ZOOM* out_zoom) {
    const UI_CONTEXT* context = g_ui_context;
    if (!context || !box || box->id == UI_ID_NONE || box->id != context->zoom_id) return false;
    UI_ZOOM zoom = context->zoom;
    // The page's wheel steps are added after the hit test.
    if (context->finger_zoom_id == UI_ID_NONE) zoom.factor *= wheel_zoom_factor(context->pointer.scroll.y);
    zoom.point.x -= box->rect.x;
    zoom.point.y -= box->rect.y;
    if (out_zoom) *out_zoom = zoom;
    return zoom.factor != 1.0f || zoom.pan.x != 0.0f || zoom.pan.y != 0.0f;
}

// The drags that start in an HTML panel. What ended comes first: a new one may have begun since.
static void page_drag_update(UI_CONTEXT* context) {
    if (context->drag_is_page) {
        if (context->pending_source_released || context->pending_source_cancelled) {
            if (context->dragging && !context->pending_source_cancelled) {
                context->drop_occurred = true;
                context->drop_is_page = true;
                context->drop_box_id = context->pending_drop_id;
                context->drop_position = context->pending_release_point;
                context->dropped_type = context->drag_payload.type;
                context->dropped_id = context->drag_payload.id;
                context->dropped_source_id = context->drag_source_id;
            }
            context->dragging = false;
            context->drag_source_id = context->drag_candidate_id = UI_ID_NONE;
            context->drag_is_page = false;
        } else if (context->pending_source_moved) {
            context->drag_position = context->pending_source_position;
        }
    }
    if (context->pending_source_id != UI_ID_NONE) {
        context->dragging = false;
        context->drag_is_page = true;
        context->drag_candidate_id = context->pending_source_id;
        context->drag_start_pos = context->pending_source_point;
        context->drag_position = context->pending_source_position;
    }
    context->drag_held = context->drag_is_page && context->pending_source_held;
    context->pending_source_id = UI_ID_NONE;
    context->pending_source_moved = context->pending_source_held = false;
    context->pending_source_released = context->pending_source_cancelled = false;
}

b8 ui_drag_source(UI_BOX* box, u32 payload_type, u64 item_id, const char* preview_label) {
    UI_CONTEXT* context = g_ui_context;
    if (!context || !box || box->id == UI_ID_NONE) return false;
    UI_SIGNAL sig = ui_box_signal(box);
    if (ui_in_html_scope()) box->flags |= UI_BOX_FLAG_DRAG_SOURCE;
    if (sig.press_started) {
        context->drag_is_page = false;
        context->drag_candidate_id = box->id;
        context->drag_start_pos = context->pointer.position;
    }
    if (!context->dragging && context->drag_candidate_id == box->id && (sig.pressed || context->drag_is_page)) {
        const Vector2 position = context->drag_is_page ? context->drag_position : context->pointer.position;
        const f32 dx = yabs(position.x - context->drag_start_pos.x);
        const f32 dy = yabs(position.y - context->drag_start_pos.y);
        // The page only reports the moves of a finger that doesn't scroll.
        const b8 is_touch = !context->drag_is_page && ui_pointer_drags_content(&context->pointer);
        b8 is_picked_up = dx + dy >= (is_touch ? scroll_start_distance(context) : UI_DRAG_START);
        if (is_touch && context->touch_scroll_ids[dx > dy ? UI_AXIS_X : UI_AXIS_Y] != UI_ID_NONE) is_picked_up = false;
        if (is_picked_up || sig.long_pressed || context->drag_held) {
            ui_haptic(UI_HAPTIC_LONG_PRESS);
            context->touch_scroll_ids[UI_AXIS_X] = context->touch_scroll_ids[UI_AXIS_Y] = UI_ID_NONE;
            context->dragging = true;
            context->drag_source_id = box->id;
            context->has_drag_theme = box->theme && box->last_frame_touched == context->frame_index;
            if (context->has_drag_theme) context->drag_theme = *box->theme;
            yzero_memory(&context->drag_payload, sizeof(UI_DRAG_PAYLOAD));
            context->drag_payload.type = payload_type;
            context->drag_payload.id = item_id;
            if (preview_label) {
                u32 i = 0;
                for (; preview_label[i] && i + 1 < sizeof(context->drag_payload.preview); ++i) {
                    context->drag_payload.preview[i] = preview_label[i];
                }
                context->drag_payload.preview[i] = 0;
            }
        }
    }
    return context->dragging && context->drag_source_id == box->id;
}

b8 ui_drop_target(const UI_BOX* box, u32 accepted_type, u64* out_dropped_id) {
    UI_CONTEXT* context = g_ui_context;
    if (!context || !box) return false;
    if (!context->drop_occurred || context->dropped_type != accepted_type) return false;
    b8 is_here = context->drop_is_page && context->drop_box_id != UI_ID_NONE;
    if (is_here) is_here = ui_box_is_inside(context->drop_box_id, box->id);
    else is_here = rect_contains(box->rect, context->drop_is_page ? context->drop_position : context->pointer.position);
    if (is_here) {
        if (out_dropped_id) *out_dropped_id = context->dropped_id;
        context->drop_occurred = false;
        drag_out.is_taken = true;
        if (box->id != context->dropped_source_id) ui_haptic(UI_HAPTIC_PRESS);  // not when it is back where it was
        return true;
    }
    return false;
}

// The system drags something for ui_drag_out.
static b8 drag_out_is_active(void) {
    return drag_out.source != UI_ID_NONE && !drag_out.is_inside && drag_out.is_seen && !drag_out.result && drag_out.last.state == UI_HOST_DRAG_ACTIVE;
}

const UI_DRAG_PAYLOAD* ui_drag_active(void) {
    UI_CONTEXT* context = g_ui_context;
    if (context && context->dragging) return &context->drag_payload;
    return context && context->config.drag_windows && drag_out_is_active() && drag_out.payload.type ? &drag_out.payload : 0;
}

b8 ui_drop_target_is_over(const UI_BOX* box, u32 accepted_type) {
    UI_CONTEXT* context = g_ui_context;
    const UI_DRAG_PAYLOAD* payload = ui_drag_active();
    if (!context || !box || !payload || payload->type != accepted_type) return false;
    if (context->dragging) return rect_contains(box->rect, context->drag_is_page ? context->drag_position : context->pointer.position);
    const UI_HOST_DRAG* drag = context->config.drag_windows->drag_get(context->config.drag_windows->user_data);
    return drag && drag->is_here && rect_contains(box->rect, drag->position);
}

//START Dragging to other programs
// Before the frame's own input is looked at.
static void drag_out_update(UI_CONTEXT* context) {
    if (drag_out.source == UI_ID_NONE) return;
    const UI_WINDOWS* windows = context->config.drag_windows;
    const UI_HOST_DRAG* drag = windows && !drag_out.is_inside ? windows->drag_get(windows->user_data) : 0;
    if (drag && drag->is_out && !drag_out.result) {
        drag_out.is_seen = true;
        drag_out.last = *drag;
        return;
    }
    if (drag_out.from != context) return;
    if (drag_out.result) {
        drag_out.source = UI_ID_NONE;  // told in the last frame
    } else if (drag_out.is_inside) {
        if (!context->dragging) drag_out.result = drag_out.is_taken ? UI_DRAG_OUT_DROPPED : UI_DRAG_OUT_CANCELLED;
    } else if (drag_out.is_seen) {
        const b8 is_outside = drag_out.last.window == UI_HOST_WINDOW_OUTSIDE;
        if (drag_out.last.state != UI_HOST_DRAG_DROPPED) drag_out.result = UI_DRAG_OUT_CANCELLED;
        else if (drag_out.last.is_copied) drag_out.result = UI_DRAG_OUT_COPIED;
        else drag_out.result = is_outside || drag_out.is_taken ? UI_DRAG_OUT_DROPPED : UI_DRAG_OUT_CANCELLED;
    } else if (!context->pointer_down) {
        drag_out.result = UI_DRAG_OUT_CANCELLED;  // the system never began
    }
}

// After it: what was dropped in this window goes to ui_drop_target.
static void drag_out_drop(UI_CONTEXT* context) {
    const UI_WINDOWS* windows = context->config.drag_windows;
    if (drag_out.source == UI_ID_NONE || drag_out.is_inside || !drag_out.payload.type || !windows) return;
    const UI_HOST_DRAG* drag = windows->drag_get(windows->user_data);
    if (!drag || !drag->is_out || !drag->is_here || drag->state != UI_HOST_DRAG_DROPPED) return;
    context->drop_occurred = context->drop_is_page = true;
    context->drop_box_id = UI_ID_NONE;
    context->drop_position = drag->position;
    context->dropped_type = drag_out.payload.type;
    context->dropped_id = drag_out.payload.id;
    context->dropped_source_id = drag_out.source;
}

// The end is known, and told in the next frame.
static b8 drag_out_needs_frame(const UI_CONTEXT* context) {
    if (drag_out.source == UI_ID_NONE || drag_out.from != context || drag_out.result) return false;
    return drag_out.is_inside ? !context->dragging : drag_out.is_seen && drag_out.last.state != UI_HOST_DRAG_ACTIVE;
}

// The name of the first file, and how many more there are. Never half a letter.
static void drag_out_label(const UI_DRAG_OUT_CONTENT* content, char* out_label, u32 size) {
    const char* text = content->label ? content->label : content->file_count ? content->files[0] : content->text ? content->text : "";
    if (!content->label && content->file_count) {
        for (const char* c = text; *c; ++c) if ((*c == '/' || *c == '\\') && c[1]) text = c + 1;
    }
    char more[16] = {0};
    if (!content->label && content->file_count > 1) string_format(more, " +%u", content->file_count - 1);
    const u32 room = size - 1 - (u32)string_length(more);
    u32 length = 0;
    while (text[length] && text[length] != '\n') length++;
    const b8 is_cut = length > room;
    if (is_cut) {
        length = room - 3;
        while (length && ((u8)text[length] & 0xC0) == 0x80) length--;
    }
    ycopy_memory(out_label, text, length);
    if (is_cut) {
        ycopy_memory(out_label + length, "\xE2\x80\xA6", 3);
        length += 3;
    }
    ycopy_memory(out_label + length, more, string_length(more) + 1);
}

u32 ui_drag_out(UI_BOX* box, const UI_DRAG_OUT_CONTENT* content) {
    UI_CONTEXT* context = g_ui_context;
    if (!context || !box || box->id == UI_ID_NONE || !content) return 0;
    const b8 is_free = drag_out.source == UI_ID_NONE;
    if (!is_free && drag_out.source == box->id && drag_out.from == context) {
        if (!drag_out.is_inside || drag_out.result) {
            const u32 result = drag_out.result;
            if (result) drag_out.source = UI_ID_NONE;
            return result ? result : UI_DRAG_OUT_ACTIVE;
        }
        ui_drag_source(box, content->payload_type, content->item_id, context->drag_payload.preview);
        return UI_DRAG_OUT_ACTIVE;
    }
    char label[sizeof(context->drag_payload.preview)];
    drag_out_label(content, label, sizeof(label));
    const b8 was_dragging = context->dragging;
    if (!ui_drag_source(box, content->payload_type, content->item_id, label) || was_dragging || !is_free) return 0;
    // Picked up in this frame.
    yzero_memory(&drag_out, sizeof(drag_out));
    drag_out.from = context;
    drag_out.source = box->id;
    drag_out.payload = context->drag_payload;
    drag_out.is_inside = true;
    const UI_WINDOWS* windows = context->config.drag_windows;
    if (windows && !context->drag_is_page && (content->file_count || content->text)) {
        UI_DRAG_LABEL picture = {label, context->has_drag_theme ? &context->drag_theme : 0};
        const UI_HOST_DRAG_CONTENT host_content = {content->files, content->file_count, content->text, content->payload_type == 0};
        if (windows->drag_begin(windows->user_data, ui_drag_label_build, &picture, &host_content)) {
            drag_out.is_inside = false;
            context->dragging = false;
            context->drag_source_id = context->drag_candidate_id = UI_ID_NONE;
            context->active_id = UI_ID_NONE;  // letting go isn't a click on it
        }
    }
    return UI_DRAG_OUT_ACTIVE;
}
//END Dragging to other programs

//START Files from other programs
void ui_event_files(UI_ID over, b8 is_on_ui) {
    UI_CONTEXT* context = g_ui_context;
    if (!context) return;
    context->files_page_id = over;
    context->files_on_page = is_on_ui;
}

u32 ui_file_target(UI_BOX* box, UI_FILES* out_files) {
    UI_CONTEXT* context = g_ui_context;
    if (out_files) *out_files = (UI_FILES){0};
    if (!context || !box || box->id == UI_ID_NONE) return 0;
    box->flags |= UI_BOX_FLAG_FILE_TARGET;
    if (box->id != context->files_box_id) return 0;
    context->files_taken = true;
    if (out_files) *out_files = context->input.files;
    if (context->input.files.is_dropped) {
        drag_out.is_taken = true;
        return UI_FILES_DROPPED;
    }
    context->files_over_id = box->id;
    return UI_FILES_OVER;
}

b8 ui_wants_files(void) {
    const UI_CONTEXT* context = g_ui_context;
    return context && context->files_taken;
}
//END Files from other programs

//START Keyboard
static UI_KEY_QUEUE* key_queue_pending(UI_CONTEXT* context) {
    return &context->key_queues[context->key_queue_pending];
}

static void key_event_push(UI_KEY_EVENT event) {
    UI_CONTEXT* context = g_ui_context;
    // Keys only matter to a focused box, except Tab, which can enter focus navigation, and the
    // keys that close an open popup or move in it.
    if (!context) return;
    b8 is_tab = event.type == UI_KEY_EVENT_KEY && event.key == UI_KEY_TAB;
    b8 is_for_popup = event.type == UI_KEY_EVENT_KEY && context->popup_depth > 0;
    if (context->focused_id == UI_ID_NONE && !is_tab && !is_for_popup) return;
    UI_KEY_QUEUE* queue = key_queue_pending(context);
    if (queue->count >= UI_MAX_KEY_EVENTS) {
        PRINT_WARNING("UI: more than %u key events in one frame; dropping one.", UI_MAX_KEY_EVENTS);
        return;
    }
    queue->events[queue->count++] = event;
}

static b8 focused_accepts_tab(const UI_CONTEXT* context) {
    const UI_BOX* focused = ui_box_from_id(context->focused_id);
    return focused && (focused->flags & UI_BOX_FLAG_ACCEPT_TAB) != 0;
}

// This frame gets what was queued, but only up to a Tab that comes after other keys: those are for the box that has the focus
// until then. Slow frames bring many keys at once.
static void key_queue_take(UI_CONTEXT* context) {
    UI_KEY_QUEUE* taken = key_queue_pending(context);
    context->key_queue_pending ^= 1;
    UI_KEY_QUEUE* later = key_queue_pending(context);
    later->count = later->text_length = 0;
    b8 has_other = false;
    const b8 accepts_tab = focused_accepts_tab(context);
    for (u32 i = 0; i < taken->count; ++i) {
        const b8 is_tab = !accepts_tab && taken->events[i].type == UI_KEY_EVENT_KEY && taken->events[i].key == UI_KEY_TAB;
        has_other |= !is_tab;
        if (!is_tab || !has_other) continue;
        later->count = taken->count - i;
        ycopy_memory(later->events, &taken->events[i], later->count * sizeof(UI_KEY_EVENT));
        ycopy_memory(later->text, taken->text, taken->text_length);  // the events keep their offsets
        later->text_length = taken->text_length;
        taken->count = i;
    }
}

void ui_event_key(E_UI_KEY key, u32 modifiers) {
    if (key == UI_KEY_NONE) return;
    key_event_push((UI_KEY_EVENT){.type = UI_KEY_EVENT_KEY, .modifiers = (u8)modifiers, .key = (u16)key});
}

void ui_event_char(u32 codepoint) {
    key_event_push((UI_KEY_EVENT){.type = UI_KEY_EVENT_CHAR, .codepoint = codepoint});
}

static void key_event_push_text(E_UI_KEY_EVENT_TYPE type, const char* text, u32 length) {
    UI_CONTEXT* context = g_ui_context;
    if (!context || context->focused_id == UI_ID_NONE || !text) return;
    UI_KEY_QUEUE* queue = key_queue_pending(context);
    u32 room = context->config.paste_capacity - queue->text_length;
    if (length > room) {
        PRINT_WARNING("UI: pasted text cut to %u bytes.", room);
        length = room;
        // Don't end inside a codepoint.
        while (length > 0 && (((const u8*)text)[length] & 0xC0) == 0x80) length--;
    }
    u32 offset = queue->text_length;
    if (length) ycopy_memory(queue->text + offset, text, length);
    queue->text_length += length;
    key_event_push((UI_KEY_EVENT){.type = (u8)type, .text_offset = offset, .text_length = length});
}

void ui_event_paste(const char* text, u32 length) {
    key_event_push_text(UI_KEY_EVENT_PASTE, text, length);
}

void ui_event_text_replace(const char* text, u32 length) {
    key_event_push_text(UI_KEY_EVENT_REPLACE, text, length);
}

void ui_event_composition(const char* text, u32 length, u32 cursor) {
    UI_CONTEXT* context = g_ui_context;
    if (!context) return;
    if (context->focused_id == UI_ID_NONE || !text) length = 0;
    if (length > UI_MAX_COMPOSITION) {
        length = UI_MAX_COMPOSITION;
        while (length > 0 && (((const u8*)text)[length] & 0xC0) == 0x80) length--;
    }
    b8 same = length == context->composition_length && (!length || cursor == context->composition_cursor);
    for (u32 i = 0; same && i < length; ++i) same = text[i] == context->composition[i];
    if (same) return;
    if (length) ycopy_memory(context->composition, text, length);
    context->composition_length = length;
    context->composition_cursor = cursor < length ? cursor : length;
    context->caret_time = 0.0f;
}

b8 ui_text_input_cancelled(void) {
    UI_CONTEXT* context = g_ui_context;
    if (!context || !context->text_input_cancelled) return false;
    context->text_input_cancelled = false;
    return true;
}

void ui_keyboard_inset_set(f32 inset) {
    UI_CONTEXT* context = g_ui_context;
    if (context) context->keyboard_inset = inset > 0.0f ? inset : 0.0f;
}

void ui_safe_area_set(UI_EDGES edges) {
    UI_CONTEXT* context = g_ui_context;
    if (context) context->safe_area = edges;
}

// From where the caret was last drawn.
static void view_shift_update(UI_CONTEXT* context, f32 height) {
    UI_TEXT_INPUT_REQUEST request;
    if (context->keyboard_inset <= 0.0f || !ui_text_input_request_get(&request)) {
        context->view_shift = 0.0f;
        return;
    }
    f32 bottom = request.caret.y + request.caret.h + context->view_shift;
    f32 shift = bottom + 16.0f - (height - context->keyboard_inset);
    shift = shift < 0.0f ? 0.0f : shift > context->keyboard_inset ? context->keyboard_inset : shift;
    if (yabs(shift - context->view_shift) >= 1.0f) context->animating = true;  // draw it there without waiting for input
    context->view_shift = shift;
}

b8 ui_text_input_request_get(UI_TEXT_INPUT_REQUEST* out_request) {
    UI_CONTEXT* context = g_ui_context;
    u32 focused = context ? map_find(&context->map, context->focused_id) : 0;
    if (!focused) return false;
    const UI_BOX* box = &context->boxes[focused];
    if (box->role != UI_ROLE_TEXT_INPUT || (box->flags & UI_BOX_FLAG_READ_ONLY)) return false;
    if (context->nav_active && context->nav_typing_id != box->id) return false;  // only moved over
    if (context->html_root && is_in_subtree(context, focused, context->boxes[context->html_root].id)) return false;
    *out_request = (UI_TEXT_INPUT_REQUEST){
        .caret = context->caret_rect.h > 0.0f ? context->caret_rect : box->rect, .is_multiline = (box->flags & UI_BOX_FLAG_MULTILINE) != 0,
        .is_number = box->value.kind == UI_VALUE_RANGE};
    return true;
}

const UI_KEY_EVENT* ui_key_events_get(u32* out_count) {
    UI_CONTEXT* context = g_ui_context;
    if (!context) {
        if (out_count) *out_count = 0;
        return 0;
    }
    const UI_KEY_QUEUE* queue = &context->key_queues[context->key_queue_pending ^ 1];
    if (out_count) *out_count = queue->count;
    return queue->events;
}

const char* ui_key_event_text(const UI_KEY_EVENT* event) {
    UI_CONTEXT* context = g_ui_context;
    if (!context || !event || (event->type != UI_KEY_EVENT_PASTE && event->type != UI_KEY_EVENT_REPLACE)) return "";
    return context->key_queues[context->key_queue_pending ^ 1].text + event->text_offset;
}

void ui_focus_set(UI_ID id) {
    UI_CONTEXT* context = g_ui_context;
    if (!context || context->focused_id == id) return;
    if (context->composition_length) {
        UI_COMPOSITION_LEFT* left = &context->composition_left;
        left->id = context->focused_id;
        left->cursor = context->focus_edit.cursor;
        left->length = context->composition_length;
        ycopy_memory(left->text, context->composition, left->length);
    }
    if (context->focused_id != UI_ID_NONE) context->text_input_cancelled = true;
    context->focused_id = id;
    context->focus_is_quiet = false;
    context->focus_edit = (UI_TEXT_EDIT_STATE){0};
    context->focus_scroll = 0.0f;
    context->caret_has_goal_x = false;
    context->caret_rect = (UI_RECT){0};
    context->composition_length = 0;
    context->select_unit = 1;
    context->touch_selecting = false;
    ui_text_history_reset(&context->history);
    context->caret_time = 0.0f;
    // Keys typed for the box that had focus don't go to the next one.
    key_queue_pending(context)->count = 0;
    key_queue_pending(context)->text_length = 0;
}

UI_ID ui_focus_get(void) {
    UI_CONTEXT* context = g_ui_context;
    return context ? context->focused_id : UI_ID_NONE;
}

b8 ui_wants_keyboard(void) {
    UI_CONTEXT* context = g_ui_context;
    return context && (context->focused_id != UI_ID_NONE || context->popup_depth > 0);
}

static b8 box_is_focusable(const UI_BOX* box) {
    return box->id != UI_ID_NONE && (box->flags & UI_BOX_FLAG_FOCUSABLE) && !(box->flags & UI_BOX_FLAG_DISABLED);
}

b8 ui_has_focusable(void) {
    UI_CONTEXT* context = g_ui_context;
    if (!context) return false;
    for (u32 i = 0; i < context->draw_order_count; ++i) {
        if (box_is_focusable(&context->boxes[context->draw_order[i].box])) return true;
    }
    return false;
}

void ui_nav_action(E_UI_NAV_ACTION action) {
    UI_CONTEXT* context = g_ui_context;
    if (!context || action == UI_NAV_NONE) return;
    u32 q = context->nav_queue_pending;
    if (context->nav_counts[q] < UI_MAX_NAV_ACTIONS) {
        context->nav_queues[q][context->nav_counts[q]++] = action;
    }
}

void ui_nav_scroll_set(Vector2 stick) {
    UI_CONTEXT* context = g_ui_context;
    if (context) context->nav_scroll = stick;
}

b8 ui_nav_ended(void) {
    UI_CONTEXT* context = g_ui_context;
    b8 ended = context && context->nav_ended;
    if (ended) context->nav_ended = false;
    return ended;
}

void ui_transition_rate_set(f32 rate) {
    UI_CONTEXT* context = g_ui_context;
    if (context) context->transition_rate = rate;
}

void ui_last_box_set(const UI_BOX* box) {
    UI_CONTEXT* context = g_ui_context;
    if (context && box) context->last_box = (u32)(box - context->boxes);
}

UI_BOX* ui_last_box(void) {
    UI_CONTEXT* context = g_ui_context;
    if (!context || !context->last_box) return 0;
    return &context->boxes[context->last_box];
}

b8 ui_in_html_scope(void) {
    UI_CONTEXT* context = g_ui_context;
    if (!context || !context->html_root) return false;
    u32 p = current_parent(context);
    while (p != UI_INDEX_NONE) {
        if (p == context->html_root) return true;
        p = context->boxes[p].parent;
    }
    return false;
}

void ui_box_tooltip_set(UI_BOX* box, const char* text) {
    UI_CONTEXT* context = g_ui_context;
    if (!context || !box) return;
    box->tooltip = text ? frame_string_copy(context, text, 0) : 0;
}

void ui_popup_open_ex(UI_ID id, b8 modal) {
    UI_CONTEXT* context = g_ui_context;
    if (!context || id == UI_ID_NONE) return;
    for (u32 i = 0; i < context->popup_depth; ++i) {
        if (context->popup_stack[i].id == id) return;
    }
    if (context->popup_depth >= UI_MAX_POPUPS) return;
    context->popup_stack[context->popup_depth++] = (UI_POPUP_ENTRY){id, context->focused_id, modal, context->frame_index};
    context->open_popup_id = id;
    if (modal) ui_focus_set(UI_ID_NONE);
}

void ui_popup_open(UI_ID id) {
    ui_popup_open_ex(id, false);
}

void ui_popup_close(void) {
    UI_CONTEXT* context = g_ui_context;
    if (!context || context->popup_depth == 0) return;
    UI_POPUP_ENTRY closed = context->popup_stack[--context->popup_depth];
    context->open_popup_id = context->popup_depth ? context->popup_stack[context->popup_depth - 1].id : UI_ID_NONE;
    // Give focus back when it would be lost with the popup, unless what had it is gone.
    u32 focused = map_find(&context->map, context->focused_id);
    if ((closed.modal || (focused && is_in_subtree(context, focused, closed.id))) && map_find(&context->map, closed.prev_focus)) {
        ui_focus_set(closed.prev_focus);
    }
}

void ui_keyboard_release(void) {
    UI_CONTEXT* context = g_ui_context;
    if (!context) return;
    while (context->popup_depth > 0 && !context->popup_stack[context->popup_depth - 1].modal) ui_popup_close();
    if (context->nav_active) context->nav_last_id = context->focused_id;
    context->nav_active = false;
    ui_focus_set(UI_ID_NONE);
}

UI_ID ui_popup_top(void) {
    UI_CONTEXT* context = g_ui_context;
    return context && context->popup_depth ? context->popup_stack[context->popup_depth - 1].id : UI_ID_NONE;
}

b8 ui_popup_is_open(UI_ID id) {
    UI_CONTEXT* context = g_ui_context;
    if (!context || id == UI_ID_NONE) return false;
    for (u32 i = 0; i < context->popup_depth; ++i) {
        if (context->popup_stack[i].id == id) return true;
    }
    return false;
}

b8 ui_modal_is_active(void) {
    UI_CONTEXT* context = g_ui_context;
    return context && active_modal_id(context) != UI_ID_NONE;
}

UI_ID ui_capture_get(void) {
    UI_CONTEXT* context = g_ui_context;
    return context ? context->active_id : UI_ID_NONE;
}

void ui_capture_set(UI_ID id) {
    UI_CONTEXT* context = g_ui_context;
    if (context) {
        context->active_id = id;
        context->wants_pointer = context->wants_pointer || id != UI_ID_NONE;
    }
}

Vector2 ui_box_local_pointer(const UI_BOX* box) {
    UI_CONTEXT* context = g_ui_context;
    if (!context || !box) return (Vector2){{{0.0f, 0.0f}}};
    return (Vector2){{{context->pointer.position.x - box->rect.x, context->pointer.position.y - box->rect.y}}};
}

void ui_edit_begin(UI_ID id) {
    UI_CONTEXT* context = g_ui_context;
    if (!context || id == UI_ID_NONE) return;
    if (context->editing_id != id) {
        if (context->editing_id != UI_ID_NONE) {
            context->edit_committed_id = context->editing_id;
        }
        context->editing_id = id;
        context->edit_started_id = id;
    }
}

void ui_edit_commit(UI_ID id) {
    UI_CONTEXT* context = g_ui_context;
    if (!context || id == UI_ID_NONE) return;
    if (context->editing_id == id) {
        context->editing_id = UI_ID_NONE;
        context->edit_committed_id = id;
    }
}

b8 ui_edit_is_active(UI_ID id) {
    UI_CONTEXT* context = g_ui_context;
    return context && id != UI_ID_NONE && context->editing_id == id;
}

void ui_event_popup_cancel(void) {
    UI_CONTEXT* context = g_ui_context;
    if (context) context->pending_popup_cancel = true;
}

void ui_event_outside_click(void) {
    UI_CONTEXT* context = g_ui_context;
    if (context) context->pending_outside_click = true;
}

b8 ui_outside_clicked(void) {
    UI_CONTEXT* context = g_ui_context;
    return context ? context->outside_click : false;
}

void ui_scroll_into_view(UI_ID id) {
    UI_CONTEXT* context = g_ui_context;
    if (context) context->reveal_id = id;
}

static void focus_move_to(UI_CONTEXT* context, UI_ID id) {
    ui_focus_set(id);
    window_raise_at(context, map_find(&context->map, id));
    context->reveal_id = id;
}

// How far to scroll so that [start, start + size] shows in [view, view + view_size]. What is too big
// to fit shows its start.
static f32 reveal_delta(f32 start, f32 size, f32 view, f32 view_size) {
    if (start < view || size > view_size) return start - view;
    f32 past = start + size - (view + view_size);
    return past > 0.0f ? past : 0.0f;
}

// Scrolls the boxes around reveal_id, as just laid out. True when something moved.
static b8 reveal_update(UI_CONTEXT* context) {
    u32 index = map_find(&context->map, context->reveal_id);
    context->reveal_id = UI_ID_NONE;
    if (!index) return false;
    UI_RECT rect = context->boxes[index].rect;
    b8 moved = false;
    for (u32 b = index; b != UI_INDEX_NONE && !(context->boxes[b].flags & UI_BOX_FLAG_POPUP);) {
        b = context->boxes[b].parent;
        if (b == UI_INDEX_NONE) break;
        UI_BOX* box = &context->boxes[b];
        f32 border = box->style.border_width;
        if (box->flags & UI_BOX_FLAG_SCROLL_X) {
            f32 delta = reveal_delta(rect.x, rect.w, box->rect.x + border, box->rect.w - border * 2.0f);
            box->scroll[UI_AXIS_X] += box_is_rtl(context, b) ? -delta : delta;
            rect.x -= delta;
            moved |= delta != 0.0f;
        }
        if (box->flags & UI_BOX_FLAG_SCROLL_Y) {
            f32 delta = reveal_delta(rect.y, rect.h, box->rect.y + border, box->rect.h - border * 2.0f);
            box->scroll[UI_AXIS_Y] += delta;
            rect.y -= delta;
            moved |= delta != 0.0f;
        }
    }
    return moved;
}

void ui_focus_move(UI_ID id) {
    UI_CONTEXT* context = g_ui_context;
    if (!context) return;
    // Where the box is may not be known yet, but it is made where the caller is.
    if (ui_in_html_scope()) context->html_focus_id = id;
    else focus_move_to(context, id);
}

static b8 pointer_is_in(const UI_CONTEXT* context, const UI_BOX* box) {
    const Vector2 at = ui_box_local_pointer(box);
    if (!context->pointer_present || at.x < 0.0f || at.y < 0.0f || at.x >= box->rect.w || at.y >= box->rect.h) return false;
    // Between its rows, what is around it is hovered.
    const UI_ID hot = context->hot_id;
    return hot == UI_ID_NONE || hot == box->id || ui_box_is_inside(hot, box->id) || ui_box_is_inside(box->id, hot);
}

E_UI_KEY ui_list_key(UI_BOX* list, b8 takes_hover, b8* out_is_adding) {
    UI_CONTEXT* context = g_ui_context;
    if (out_is_adding) *out_is_adding = false;
    if (!context || !list || list->id == UI_ID_NONE) return UI_KEY_NONE;
    list->flags |= UI_BOX_FLAG_FOCUSABLE;
    const UI_BOX* focused = ui_box_from_id(context->focused_id);
    if ((focused && focused->role == UI_ROLE_TEXT_INPUT) || context->popup_depth > 0) return UI_KEY_NONE;
    if (!focused || (focused != list && !ui_box_is_inside(focused->id, list->id))) {
        if (takes_hover && !context->nav_active && !context->pointer_down && (!focused || context->pointer_has_moved) && pointer_is_in(context, list)) {
            ui_focus_set(list->id);
            context->focus_is_quiet = true;
        }
        return UI_KEY_NONE;
    }
    u32 count;
    const UI_KEY_EVENT* events = ui_key_events_get(&count);
    for (u32 i = 0; i < count; ++i) {
        if (events[i].type != UI_KEY_EVENT_KEY) continue;
        const E_UI_KEY key = (E_UI_KEY)events[i].key;
        const b8 is_for_list = key == UI_KEY_UP || key == UI_KEY_DOWN || key == UI_KEY_LEFT || key == UI_KEY_RIGHT || key == UI_KEY_HOME || key == UI_KEY_END ||
                               key == UI_KEY_PAGE_UP || key == UI_KEY_PAGE_DOWN || key == UI_KEY_ENTER;
        if (!is_for_list) continue;
        if (out_is_adding) *out_is_adding = (events[i].modifiers & UI_MODIFIER_SHIFT) != 0;
        if (context->focused_id != list->id && !context->nav_active) {
            ui_focus_set(list->id);
            context->focus_is_quiet = true;
        }
        if (!ui_box_is_rtl(list)) return key;
        return key == UI_KEY_LEFT ? UI_KEY_RIGHT : key == UI_KEY_RIGHT ? UI_KEY_LEFT : key;
    }
    return UI_KEY_NONE;
}

void ui_list_focus_set(UI_ID list_id) {
    if (!g_ui_context) return;
    ui_focus_set(list_id);
    g_ui_context->focus_is_quiet = true;
}

b8 ui_list_is_focused(void) {
    const UI_BOX* box = g_ui_context ? ui_box_from_id(g_ui_context->focused_id) : 0;
    if (!box) return false;
    return box->aria == UI_ARIA_TREE || box->aria == UI_ARIA_LIST_BOX || box->aria == UI_ARIA_TREE_ITEM || box->aria == UI_ARIA_OPTION;
}

u32 ui_list_step(E_UI_KEY key, u32 current, u32 count, u32 columns, u32 page) {
    if (!count) return 0;
    if (!columns) columns = 1;
    if (!page) page = 1;
    if (current >= count) return key == UI_KEY_UP || key == UI_KEY_END ? count - 1 : 0;
    const u32 last = count - 1, jump = page * columns;
    switch (key) {
        case UI_KEY_UP: return current >= columns ? current - columns : current;
        // From the last but one line also to a last one that is shorter.
        case UI_KEY_DOWN: return current + columns <= last ? current + columns : current / columns < last / columns ? last : current;
        case UI_KEY_LEFT: return columns > 1 && current ? current - 1 : current;
        case UI_KEY_RIGHT: return columns > 1 && current < last ? current + 1 : current;
        case UI_KEY_HOME: return 0;
        case UI_KEY_END: return last;
        case UI_KEY_PAGE_UP: return current >= jump ? current - jump : current % columns;
        case UI_KEY_PAGE_DOWN: return current + jump <= last ? current + jump : last;
        default: return current;
    }
}

b8 ui_box_key_pressed(const UI_BOX* box, E_UI_KEY key) {
    UI_CONTEXT* context = g_ui_context;
    if (!context || !box || box->id == UI_ID_NONE) return false;
    if (context->external_key_id == box->id && context->external_key == key) return true;
    if (context->focused_id != box->id) return false;
    u32 count;
    const UI_KEY_EVENT* events = ui_key_events_get(&count);
    for (u32 i = 0; i < count; ++i) {
        if (events[i].type == UI_KEY_EVENT_KEY && events[i].key == key) return true;
    }
    return false;
}

static void focus_move_order(UI_CONTEXT* context, i32 delta) {
    UI_ID modal_id = active_modal_id(context);
    u32 first = UI_INDEX_NONE, last = UI_INDEX_NONE;
    u32 prev = UI_INDEX_NONE, next = UI_INDEX_NONE;
    b8 seen_focused = false;
    for (u32 i = 0; i < context->draw_order_count; ++i) {
        u32 index = context->draw_order[i].box;
        const UI_BOX* box = &context->boxes[index];
        if (!box_is_focusable(box)) continue;
        if (modal_id != UI_ID_NONE && !is_in_subtree(context, index, modal_id)) continue;
        if (!first) first = index;
        if (box->id == context->focused_id) {
            seen_focused = true;
            prev = last;
        } else if (seen_focused && !next) {
            next = index;
        }
        last = index;
    }
    if (!first) return;
    if (!seen_focused) {
        focus_move_to(context, context->boxes[delta >= 0 ? first : last].id);
        return;
    }
    if (delta >= 0) {
        focus_move_to(context, context->boxes[next ? next : first].id);
    } else {
        focus_move_to(context, context->boxes[prev ? prev : last].id);
    }
}

//START Moving focus by direction
static b8 has_focusable_inside(const UI_CONTEXT* context, u32 index) {
    for (u32 c = context->boxes[index].first_child; c != UI_INDEX_NONE; c = context->boxes[c].next_sibling) {
        if (box_is_focusable(&context->boxes[c]) || has_focusable_inside(context, c)) return true;
    }
    return false;
}

// Something that scrolls and holds nothing to focus gets focus itself, or its content couldn't be reached.
static b8 box_is_scroll_target(const UI_CONTEXT* context, u32 index) {
    const UI_BOX* box = &context->boxes[index];
    if (box->id == UI_ID_NONE || box->role == UI_ROLE_TEXT_INPUT || (box->flags & UI_BOX_FLAG_DISABLED)) return false;
    return (box_can_scroll(box, UI_AXIS_Y) || box_can_scroll(box, UI_AXIS_X)) && !has_focusable_inside(context, index);
}

// What focus can't leave: the open menu, or the modal. UI_ID_NONE: nothing.
static UI_ID focus_scope(const UI_CONTEXT* context) {
    return context->popup_depth ? context->popup_stack[context->popup_depth - 1].id : UI_ID_NONE;
}

// Where a box is for someone outside the boxes it scrolls in: what is scrolled away counts as being at their edge.
static UI_RECT rect_seen_from(const UI_CONTEXT* context, u32 index, u32 from) {
    UI_RECT rect = context->boxes[index].rect;
    for (u32 b = context->boxes[index].parent; b != UI_INDEX_NONE; b = context->boxes[b].parent) {
        const UI_BOX* box = &context->boxes[b];
        if (from != UI_INDEX_NONE && is_in_subtree(context, from, box->id)) break;
        if (!(box->flags & (UI_BOX_FLAG_SCROLL_X | UI_BOX_FLAG_SCROLL_Y))) continue;
        f32 x0 = ui_clamp_f(rect.x, box->rect.x, box->rect.x + box->rect.w), x1 = ui_clamp_f(rect.x + rect.w, box->rect.x, box->rect.x + box->rect.w);
        f32 y0 = ui_clamp_f(rect.y, box->rect.y, box->rect.y + box->rect.h), y1 = ui_clamp_f(rect.y + rect.h, box->rect.y, box->rect.y + box->rect.h);
        rect = (UI_RECT){x0, y0, x1 - x0, y1 - y0};
    }
    return rect;
}

// The space between two ranges; 0 if they overlap.
static f32 range_gap(f32 a, f32 a_size, f32 b, f32 b_size) {
    if (b > a + a_size) return b - (a + a_size);
    if (a > b + b_size) return a - (b + b_size);
    return 0.0f;
}

static f32 center_distance(f32 a, f32 a_size, f32 b, f32 b_size) {
    f32 distance = (a + a_size * 0.5f) - (b + b_size * 0.5f);
    return distance < 0.0f ? -distance : distance;
}

typedef enum E_FOCUS_SEARCH {
    FOCUS_SEARCH_NEAR,     // that way. To the left and right only in the same row
    FOCUS_SEARCH_ANYWHERE, // other panels also when they are higher or lower
    FOCUS_SEARCH_OVERLAP   // what overlaps it, such as a widget in a window in front
} E_FOCUS_SEARCH;

// The top-level box that it is in.
static u32 panel_of(const UI_CONTEXT* context, u32 index) {
    while (context->boxes[index].parent != UI_INDEX_NONE && context->boxes[index].parent != context->root) index = context->boxes[index].parent;
    return index;
}

// The nearest box that way inside ancestor (UI_ID_NONE: all of them).
static UI_ID focus_find(const UI_CONTEXT* context, u32 from, E_UI_AXIS axis, b8 forward, UI_ID ancestor, E_FOCUS_SEARCH search) {
    const UI_RECT a = context->boxes[from].rect;
    UI_ID best = UI_ID_NONE;
    f32 best_score = 1.0e30f;
    for (u32 i = 0; i < context->draw_order_count; ++i) {
        u32 index = context->draw_order[i].box;
        const UI_BOX* box = &context->boxes[index];
        if (index == from || !is_in_subtree(context, index, ancestor) || is_in_subtree(context, from, box->id)) continue;
        if (!box_is_focusable(box) && !box_is_scroll_target(context, index)) continue;
        const UI_RECT b = rect_seen_from(context, index, from);
        f32 a_start = axis == UI_AXIS_X ? a.x : a.y, a_size = axis == UI_AXIS_X ? a.w : a.h;
        f32 b_start = axis == UI_AXIS_X ? b.x : b.y, b_size = axis == UI_AXIS_X ? b.w : b.h;
        f32 along;
        if (search == FOCUS_SEARCH_OVERLAP) along = (b_start + b_size * 0.5f) - (a_start + a_size * 0.5f);
        else along = forward ? b_start - (a_start + a_size) : -(a_start - (b_start + b_size));
        if (search == FOCUS_SEARCH_OVERLAP ? (forward ? along : -along) <= 0.5f : (forward ? along : -along) < -1.0f) continue;
        if (!forward) along = -along;
        if (along < 0.0f) along = 0.0f;
        f32 aside = axis == UI_AXIS_X ? range_gap(a.y, a.h, b.y, b.h) : range_gap(a.x, a.w, b.x, b.w);
        if (axis == UI_AXIS_X && aside > 0.0f && (search == FOCUS_SEARCH_NEAR || panel_of(context, index) == panel_of(context, from))) continue;
        if (search == FOCUS_SEARCH_OVERLAP && (range_gap(a.x, a.w, b.x, b.w) > 0.0f || range_gap(a.y, a.h, b.y, b.h) > 0.0f)) continue;
        f32 off_center = axis == UI_AXIS_X ? center_distance(a.y, a.h, b.y, b.h) : center_distance(a.x, a.w, b.x, b.w);
        f32 penalty = aside * 2.5f;
        // Up and down go through every row, also one that is short and to the side of this box.
        if (axis == UI_AXIS_Y && search == FOCUS_SEARCH_NEAR && penalty > 24.0f) penalty = 24.0f;
        f32 score = along + penalty + off_center * 0.05f;
        if (score < best_score) {
            best_score = score;
            best = box->id;
        }
    }
    return best;
}

// Scrolls a box that has focus itself. False at the end, or if it isn't one: the focus then moves on.
static b8 focus_scroll_step(UI_CONTEXT* context, UI_BOX* box, E_UI_AXIS axis, b8 forward) {
    UI_SCROLLBAR scrollbar;
    if (box_is_focusable(box) || !ui_scrollbar_get(box, axis, &scrollbar)) return false;
    f32 step = (forward != scrollbar.is_reversed) ? UI_SCROLL_STEP : -UI_SCROLL_STEP;
    f32 scroll = ui_clamp_f(box->scroll[axis] + step, 0.0f, scrollbar.max_scroll);
    f32 moved = scroll - box->scroll[axis];
    if (moved > -0.5f && moved < 0.5f) return false;
    box->scroll[axis] = scroll;
    return true;
}

static void focus_move_direction(UI_CONTEXT* context, E_UI_AXIS axis, b8 forward) {
    u32 from = map_find(&context->map, context->focused_id);
    if (!from) {
        focus_move_order(context, forward ? 1 : -1);
        return;
    }
    if (focus_scroll_step(context, &context->boxes[from], axis, forward)) return;
    // First in the box it scrolls in, then in the one around that, and so on: the next row of a list comes before what
    // is next to the list.
    const UI_ID scope = focus_scope(context);
    UI_ID target = UI_ID_NONE;
    for (u32 b = context->boxes[from].parent; b != UI_INDEX_NONE && target == UI_ID_NONE; b = context->boxes[b].parent) {
        const UI_BOX* box = &context->boxes[b];
        if (box->id == scope) break;
        if ((box->flags & (UI_BOX_FLAG_SCROLL_X | UI_BOX_FLAG_SCROLL_Y | UI_BOX_FLAG_FLOATING)) || box->parent == context->root) {
            target = focus_find(context, from, axis, forward, box->id, FOCUS_SEARCH_NEAR);
        }
    }
    if (target == UI_ID_NONE) target = focus_find(context, from, axis, forward, scope, FOCUS_SEARCH_ANYWHERE);
    if (target == UI_ID_NONE) target = focus_find(context, from, axis, forward, scope, FOCUS_SEARCH_OVERLAP);
    if (target != UI_ID_NONE) focus_move_to(context, target);
}

// While a gamepad moves the focus, something always has it. When its box is gone, the nearest one takes over: a button
// whose label changed is another box in the same place.
static void nav_focus_keep(UI_CONTEXT* context) {
    if (!context->nav_active) return;
    u32 focused = map_find(&context->map, context->focused_id);
    if (focused) {
        context->nav_rect = context->boxes[focused].rect;
        return;
    }
    const UI_ID scope = focus_scope(context);
    const UI_RECT a = context->nav_rect;
    UI_ID best = UI_ID_NONE;
    f32 best_score = 1.0e30f;
    for (u32 i = 0; i < context->draw_order_count; ++i) {
        u32 index = context->draw_order[i].box;
        const UI_BOX* box = &context->boxes[index];
        if (!is_in_subtree(context, index, scope) || (!box_is_focusable(box) && !box_is_scroll_target(context, index))) continue;
        const UI_RECT b = rect_seen_from(context, index, UI_INDEX_NONE);
        f32 score = range_gap(a.x, a.w, b.x, b.w) + range_gap(a.y, a.h, b.y, b.h) + (center_distance(a.x, a.w, b.x, b.w) + center_distance(a.y, a.h, b.y, b.h)) * 0.05f;
        if (score >= best_score) continue;
        best_score = score;
        best = box->id;
    }
    if (best == UI_ID_NONE) return;
    focus_move_to(context, best);
    context->nav_rect = ui_box_from_id(best)->rect;
    ui_redraw_after(0.0f);
}
//END Moving focus by direction

typedef enum E_POPUP_MOVE { POPUP_MOVE_PREV, POPUP_MOVE_NEXT, POPUP_MOVE_FIRST, POPUP_MOVE_LAST } E_POPUP_MOVE;

// Moves focus between the items of the top popup, wrapping around. False without an open menu or
// dropdown: the caller then does what it does elsewhere.
static b8 focus_move_in_popup(UI_CONTEXT* context, E_POPUP_MOVE move) {
    if (context->popup_depth == 0 || context->popup_stack[context->popup_depth - 1].modal) return false;
    const UI_BOX* focused = ui_box_from_id(context->focused_id);
    if (focused && focused->role == UI_ROLE_TEXT_INPUT) return false;
    UI_ID popup_id = context->popup_stack[context->popup_depth - 1].id;
    UI_ID first = UI_ID_NONE, last = UI_ID_NONE, prev = UI_ID_NONE, next = UI_ID_NONE;
    b8 seen = false;
    for (u32 i = 0; i < context->draw_order_count; ++i) {
        u32 index = context->draw_order[i].box;
        const UI_BOX* box = &context->boxes[index];
        if (!box_is_focusable(box)) continue;
        // popup_id may be a dropdown, whose button isn't one of the items.
        u32 popup = index;
        while (popup != UI_INDEX_NONE && !(context->boxes[popup].flags & UI_BOX_FLAG_POPUP)) popup = context->boxes[popup].parent;
        if (popup == UI_INDEX_NONE || !is_in_subtree(context, popup, popup_id)) continue;
        if (first == UI_ID_NONE) first = box->id;
        if (box->id == context->focused_id) {
            seen = true;
            prev = last;
        } else if (seen && next == UI_ID_NONE) {
            next = box->id;
        }
        last = box->id;
    }
    if (first == UI_ID_NONE) return false;
    UI_ID target = first;
    if (move == POPUP_MOVE_LAST) target = last;
    if (move == POPUP_MOVE_PREV) target = prev != UI_ID_NONE ? prev : last;
    if (move == POPUP_MOVE_NEXT) target = next != UI_ID_NONE ? next : first;
    focus_move_to(context, target);
    return true;
}

static b8 popup_can_close(const UI_CONTEXT* context) {
    return context->popup_depth > 0 && !context->popup_stack[context->popup_depth - 1].modal;
}

static void context_menu_request(UI_CONTEXT* context, const UI_BOX* focused) {
    context->context_menu_id = context_menu_owner(context, (u32)(focused - context->boxes));
    context->context_menu_point = (Vector2){{{focused->rect.x, focused->rect.y + focused->rect.h}}};
}

//START Gamepad
void ui_nav_tab_step(UI_ID id, b8 forward) {
    UI_CONTEXT* context = g_ui_context;
    if (!context) return;
    for (u32 b = map_find(&context->map, id); b != UI_INDEX_NONE; b = context->boxes[b].parent) {
        u32 tabs = context->boxes[b].flags & UI_BOX_FLAG_TABS ? b : UI_INDEX_NONE;
        for (u32 c = context->boxes[b].first_child; c != UI_INDEX_NONE && !tabs; c = context->boxes[c].next_sibling) {
            if (context->boxes[c].flags & UI_BOX_FLAG_TABS) tabs = c;
        }
        if (tabs) {
            context->external_key_id = context->boxes[tabs].id;
            context->external_key = forward ? UI_KEY_PAGE_DOWN : UI_KEY_PAGE_UP;
            return;
        }
        if (context->boxes[b].flags & (UI_BOX_FLAG_POPUP | UI_BOX_FLAG_MODAL)) return;
    }
}

// As if this key had been pressed in this frame, for what a widget does with keys itself.
static void nav_key(UI_CONTEXT* context, E_UI_KEY key) {
    UI_KEY_QUEUE* queue = &context->key_queues[context->key_queue_pending ^ 1];
    if (queue->count < UI_MAX_KEY_EVENTS) queue->events[queue->count++] = (UI_KEY_EVENT){.type = UI_KEY_EVENT_KEY, .key = key};
}

static void nav_begin(UI_CONTEXT* context) {
    if (context->nav_active) return;
    context->nav_active = true;
    context->nav_ended = false;
    context->nav_typing_id = UI_ID_NONE;
    if (map_find(&context->map, context->focused_id)) return;
    u32 last = map_find(&context->map, context->nav_last_id);
    if (last && is_in_subtree(context, last, focus_scope(context))) focus_move_to(context, context->nav_last_id);
    else focus_move_order(context, 1);
}

static void nav_activate(UI_CONTEXT* context, const UI_BOX* focused) {
    if (!focused) return;
    if (focused->role != UI_ROLE_TEXT_INPUT) {
        context->activated_id = focused->id;
        if (box_is_clickable(focused)) context->clicked_id = focused->id;
        nav_key(context, UI_KEY_ENTER);  // menus open differently for keys than for clicks
    } else if (popup_can_close(context)) {
        nav_key(context, UI_KEY_ENTER);  // the filter of a dropdown: takes the highlighted item
    } else if (context->nav_typing_id != focused->id) {
        context->nav_typing_id = focused->id;
    } else if (!(focused->flags & UI_BOX_FLAG_MULTILINE)) {
        context->nav_typing_id = UI_ID_NONE;  // done
        nav_key(context, UI_KEY_ENTER);
    }
}

static void nav_cancel(UI_CONTEXT* context) {
    if (context->nav_active && context->nav_typing_id != UI_ID_NONE && context->nav_typing_id == context->focused_id) {
        context->nav_typing_id = UI_ID_NONE;
    } else if (popup_can_close(context)) {
        ui_popup_close();
    } else if (context->popup_depth > 0) {
        context->external_key_id = context->popup_stack[context->popup_depth - 1].id;  // the modal closes itself
        context->external_key = UI_KEY_ESCAPE;
    } else {
        context->nav_ended = context->nav_active;
        ui_keyboard_release();
    }
}

static void nav_move(UI_CONTEXT* context, const UI_BOX* focused, E_UI_NAV_ACTION action) {
    static const E_UI_KEY keys[] = {[UI_NAV_UP] = UI_KEY_UP, [UI_NAV_DOWN] = UI_KEY_DOWN, [UI_NAV_LEFT] = UI_KEY_LEFT, [UI_NAV_RIGHT] = UI_KEY_RIGHT};
    b8 is_sideways = action == UI_NAV_LEFT || action == UI_NAV_RIGHT, forward = action == UI_NAV_DOWN || action == UI_NAV_RIGHT;
    b8 is_text = focused && focused->role == UI_ROLE_TEXT_INPUT;
    if (!is_sideways && focus_move_in_popup(context, forward ? POPUP_MOVE_NEXT : POPUP_MOVE_PREV)) return;
    // The caret while typing, the highlighted item of a dropdown with a filter, submenus, and sliders.
    if ((is_text && context->nav_typing_id == focused->id) || (popup_can_close(context) && (is_sideways || is_text)) ||
        (is_sideways && focused && focused->role == UI_ROLE_SLIDER)) {
        nav_key(context, keys[action]);
        return;
    }
    focus_move_direction(context, is_sideways ? UI_AXIS_X : UI_AXIS_Y, forward);
}

static void nav_value(UI_CONTEXT* context, const UI_BOX* focused, b8 forward) {
    if (focused && focused->role == UI_ROLE_SLIDER) nav_key(context, forward != ui_box_is_rtl(focused) ? UI_KEY_RIGHT : UI_KEY_LEFT);
    else if (focused && focused->role == UI_ROLE_TEXT_INPUT && focused->value.kind == UI_VALUE_RANGE) nav_key(context, forward ? UI_KEY_UP : UI_KEY_DOWN);
    else ui_nav_tab_step(context->focused_id, forward);
}

static void nav_update(UI_CONTEXT* context) {
    const u32 queue = context->nav_queue_pending ^ 1;
    for (u32 i = 0; i < context->nav_counts[queue]; ++i) {
        const E_UI_NAV_ACTION action = context->nav_queues[queue][i];
        const UI_BOX* focused = ui_box_from_id(context->focused_id);
        switch (action) {
            case UI_NAV_BEGIN: nav_begin(context); break;
            case UI_NAV_END: if (context->nav_active) ui_keyboard_release(); break;
            case UI_NAV_NEXT: focus_move_order(context, 1); break;
            case UI_NAV_PREV: focus_move_order(context, -1); break;
            case UI_NAV_UP:
            case UI_NAV_DOWN:
            case UI_NAV_LEFT:
            case UI_NAV_RIGHT: nav_move(context, focused, action); break;
            case UI_NAV_ACTIVATE: nav_activate(context, focused); break;
            case UI_NAV_CANCEL: nav_cancel(context); break;
            case UI_NAV_DECREASE: nav_value(context, focused, false); break;
            case UI_NAV_INCREASE: nav_value(context, focused, true); break;
            case UI_NAV_TAB_PREV: ui_nav_tab_step(context->focused_id, false); break;
            case UI_NAV_TAB_NEXT: ui_nav_tab_step(context->focused_id, true); break;
            case UI_NAV_MENU: if (focused) context_menu_request(context, focused); break;
            case UI_NAV_NONE: break;
        }
    }
    if (!context->nav_active) return;
    // The stick scrolls the first box around the focus that can.
    f32 step = UI_NAV_SCROLL_SPEED * (context->input.delta_time < UI_ANIMATION_MAX_DELTA ? context->input.delta_time : UI_ANIMATION_MAX_DELTA);
    f32 moves[2] = {context->nav_scroll.x * step, -context->nav_scroll.y * step};
    for (u32 b = map_find(&context->map, context->focused_id); b != UI_INDEX_NONE; b = context->boxes[b].parent) {
        UI_BOX* box = &context->boxes[b];
        for (u32 axis = 0; axis < 2; ++axis) {
            if (moves[axis] == 0.0f || !box_can_scroll(box, (E_UI_AXIS)axis)) continue;
            box->scroll[axis] += axis == UI_AXIS_X && box_is_rtl(context, b) ? -moves[axis] : moves[axis];  // layout clamps
            moves[axis] = 0.0f;
        }
        if (box->flags & UI_BOX_FLAG_POPUP) break;
    }
}
//END Gamepad

static void focus_nav_update(UI_CONTEXT* context) {
    context->activated_id = UI_ID_NONE;

    // Keyboard Tab, Space/Enter activation (non-text-input), Escape cancel.
    const UI_KEY_QUEUE* keys = &context->key_queues[context->key_queue_pending ^ 1];
    for (u32 i = 0; i < keys->count; ++i) {
        const UI_KEY_EVENT* event = &keys->events[i];
        if (event->type != UI_KEY_EVENT_KEY) continue;
        if (event->key == UI_KEY_TAB && !(event->modifiers & UI_MODIFIER_SHORTCUT)) {  // with Ctrl it is for tabs of the program
            if (focused_accepts_tab(context)) continue;
            // What key_queue_take left for the next frame was typed after this Tab: another focus doesn't throw it away.
            UI_KEY_QUEUE* later = key_queue_pending(context);
            const u32 later_count = later->count, later_length = later->text_length;
            focus_move_order(context, (event->modifiers & UI_MODIFIER_SHIFT) ? -1 : 1);
            later->count = later_count;
            later->text_length = later_length;
            continue;
        }
        if (event->key == UI_KEY_ESCAPE && popup_can_close(context)) {
            ui_popup_close();
            continue;
        }
        if (event->key == UI_KEY_ESCAPE && context->popup_depth > 0) {
            const UI_ID modal_id = context->popup_stack[context->popup_depth - 1].id;
            const UI_BOX* typing = ui_box_from_id(context->focused_id);
            // A text field in it gives the keyboard back first.
            if (!typing || typing->role != UI_ROLE_TEXT_INPUT || !is_in_subtree(context, (u32)(typing - context->boxes), modal_id)) {
                context->external_key_id = modal_id;  // the modal closes itself
                context->external_key = UI_KEY_ESCAPE;
                continue;
            }
        }
        if (event->key == UI_KEY_UP && focus_move_in_popup(context, POPUP_MOVE_PREV)) continue;
        if (event->key == UI_KEY_DOWN && focus_move_in_popup(context, POPUP_MOVE_NEXT)) continue;
        if (event->key == UI_KEY_HOME && focus_move_in_popup(context, POPUP_MOVE_FIRST)) continue;
        if (event->key == UI_KEY_END && focus_move_in_popup(context, POPUP_MOVE_LAST)) continue;
        const UI_BOX* focused = ui_box_from_id(context->focused_id);
        if (event->key == UI_KEY_MENU && focused) {
            context_menu_request(context, focused);
            continue;
        }
        if (!focused || focused->role == UI_ROLE_TEXT_INPUT) continue;
        if (event->key == UI_KEY_SPACE || event->key == UI_KEY_ENTER) {
            context->activated_id = focused->id;
            if (box_is_clickable(focused)) context->clicked_id = focused->id;
        } else if (event->key == UI_KEY_ESCAPE) {
            context->nav_ended = context->nav_active;
            ui_keyboard_release();
        }
    }

    nav_update(context);
}
//END Keyboard

f32 ui_next_frame_delay(void) {
    UI_CONTEXT* context = g_ui_context;
    if (!context) return UI_FRAME_DELAY_NONE;
    if (context->animating || drag_out_needs_frame(context) || key_queue_pending(context)->count) return 0.0f;
    f32 delay = context->redraw_after;
    if (context->long_press_waiting) {
        f32 left = (f32)(UI_LONG_PRESS_TIME - (context->time - context->press_time));
        if (left < 0.0f) left = 0.0f;
        return left < delay ? left : delay;
    }
    u32 focused = map_find(&context->map, context->focused_id);
    if (!focused || context->boxes[focused].role != UI_ROLE_TEXT_INPUT) return delay;
    if (context->html_root && is_in_subtree(context, focused, context->boxes[context->html_root].id)) return delay;
    const f32 half = UI_CARET_BLINK_PERIOD * 0.5f;
    f32 blink = half - (context->caret_time - (f32)(i32)(context->caret_time / half) * half);
    return blink < delay ? blink : delay;
}

b8 ui_wants_pointer(void) {
    UI_CONTEXT* context = g_ui_context;
    return context ? (context->wants_pointer || context->external_wants_pointer) : false;
}

void ui_event_tool_pointer(UI_ID id, b8 is_clicked) {
    UI_CONTEXT* context = g_ui_context;
    if (!context) return;
    context->tool_hover_id = id;
    context->tool_clicked |= is_clicked;
}

void ui_pointer_external_set(b8 wants_pointer) {
    UI_CONTEXT* context = g_ui_context;
    if (context) context->external_wants_pointer = wants_pointer;
}

const UI_DRAW_ITEM* ui_draw_order_get(u32* out_count) {
    UI_CONTEXT* context = g_ui_context;
    if (out_count) *out_count = context ? context->draw_order_count : 0;
    return context ? context->draw_order : 0;
}
//END Interaction

//START Frame
void ui_begin_frame(f32 width, f32 height) {
    UI_CONTEXT* context = g_ui_context;
    if (!context) return;
    if (context->in_frame) {
        PRINT_ERROR("UI: ui_begin_frame called twice without ui_end_frame.");
    }
    linear_allocator_free_all(&context->frame_memory);
    context->frame_index++;
    context->in_frame = true;
    context->theme_depth = 0;
    context->themes = 0;
    context->parent_depth = 0;
    context->id_depth = 0;
    context->duplicate_id_count = 0;
    context->last_box = 0;
    context->edit_started_id = UI_ID_NONE;
    context->edit_committed_id = UI_ID_NONE;
    context->drop_occurred = false;
    context->vlist_depth = 0;

    context->context_menu_id = context->pending_context_menu_id;
    context->context_menu_point = context->pending_context_menu_point;
    context->pending_context_menu_id = UI_ID_NONE;
    // Before any box is rebuilt: hit-test what was drawn last frame.
    drag_out_update(context);
    interaction_update(context);
    page_drag_update(context);
    drag_out_drop(context);
    const UI_FILES* files = &context->input.files;
    context->files_box_id = files->is_over || files->is_dropped ? file_target_find(context, files->position) : UI_ID_NONE;
    context->files_over_id = UI_ID_NONE;
    context->files_taken = false;
    context->external_extra_click_count = context->pending_extra_click_count;
    for (u32 i = 0; i < context->pending_extra_click_count; ++i) context->external_extra_clicks[i] = context->pending_extra_clicks[i];
    context->pending_extra_click_count = 0;
    // Clicks queued since the last frame belong to this one.
    for (u32 i = 0; i < context->pending_click_count; ++i) context->external_clicks[i] = context->pending_clicks[i];
    context->external_click_count = context->pending_click_count;
    context->pending_click_count = 0;
    context->outside_click = context->pending_outside_click;
    context->pending_outside_click = false;
    while (context->outside_click && context->popup_depth > 0 && !context->popup_stack[context->popup_depth - 1].modal) ui_popup_close();
    if (context->pending_popup_cancel && context->popup_depth > 0 && !context->popup_stack[context->popup_depth - 1].modal) ui_popup_close();
    context->pending_popup_cancel = false;
    if (context->popup_depth == 0) context->external_hover_id = UI_ID_NONE;
    context->external_key_id = context->pending_key_id;
    context->external_key = context->pending_key;
    context->pending_key_id = UI_ID_NONE;
    context->html_focus_id = UI_ID_NONE;
    context->menu_depth = 0;
    // Value and scroll events queued since the last frame belong to this one.
    context->external_value_count = context->pending_value_count;
    for (u32 i = 0; i < context->pending_value_count; ++i) {
        context->external_values[i] = context->pending_values[i];
        if (context->external_values[i].is_scroll) {
            UI_BOX* target = ui_box_from_id(context->external_values[i].id);
            if (target) {
                target->scroll[UI_AXIS_X] = context->external_values[i].value;
                target->scroll[UI_AXIS_Y] = context->external_values[i].secondary;
            }
        }
    }
    context->pending_value_count = 0;
    context->external_drag_count = context->pending_drag_count;
    for (u32 i = 0; i < context->pending_drag_count; ++i) {
        context->external_drags[i] = context->pending_drags[i];
    }
    context->pending_drag_count = 0;
    context->external_press_id = context->pending_press_id;
    context->external_press_point = context->pending_press_point;
    context->pending_press_id = UI_ID_NONE;
    context->external_release_id = context->pending_release_id;
    context->pending_release_id = UI_ID_NONE;
    context->external_pointer_count = context->pending_pointer_count;
    for (u32 i = 0; i < context->pending_pointer_count; ++i) {
        context->external_pointers[i] = context->pending_pointers[i];
    }
    context->pending_pointer_count = 0;
    if (context->pending_wheel != 0.0f) {
        context->pointer.scroll.y += context->pending_wheel;
        context->pending_wheel = 0.0f;
    }
    // Keys and nav actions queued since the last frame belong to this one.
    key_queue_take(context);
    context->nav_queue_pending ^= 1;
    context->nav_counts[context->nav_queue_pending] = 0;
    focus_nav_update(context);
    view_shift_update(context, height);
    context->caret_time += context->input.delta_time;

    u32 index;
    // Made with no parent, before the root is pushed.
    UI_BOX* html_root = box_touch(context, "##ui_html_root", 0, &index);
    html_root->layout.axis = UI_AXIS_Y;
    html_root->layout.direction = g_direction;
    context->html_root = index;

    UI_BOX* root = box_touch(context, "##ui_root", 0, &index);
    root->size[UI_AXIS_X] = UI_FIXED(width);
    root->size[UI_AXIS_Y] = UI_FIXED(height);
    root->layout.axis = UI_AXIS_Y;
    root->layout.direction = g_direction;
    root->layout.padding = context->safe_area;
    root->layout.float_offset.y = -context->view_shift;
    context->root = index;
    parent_push(context, index, root->id);
}

void ui_end_frame(void) {
    UI_CONTEXT* context = g_ui_context;
    if (!context || !context->in_frame) return;
    if (context->parent_depth != 1) {
        PRINT_ERROR("UI: %u ui_box_begin without ui_box_end this frame.", context->parent_depth - 1);
    }
    if (context->theme_depth) PRINT_ERROR("UI: %u ui_theme_push without ui_theme_pop this frame.", context->theme_depth);
    context->theme_depth = 0;
    context->keep_scroll_depth = 0;
    context->parent_depth = 0;
    context->id_depth = 0;
    context->in_frame = false;
    if (context->haptic_wanted && context->config.haptic) context->config.haptic(context->config.platform_user_data, (E_UI_HAPTIC)(context->haptic_wanted - 1));
    context->haptic_wanted = 0;

    // Remove the boxes this frame did not touch.
    for (u32 i = 1; i < context->box_capacity; ++i) {
        UI_BOX* box = &context->boxes[i];
        if (box->id == UI_ID_NONE || box->last_frame_touched == context->frame_index) continue;
        if (box->id == context->focused_id) ui_focus_set(UI_ID_NONE);  // the focused box is gone
        if (box->keeps_scroll && (box->scroll[0] || box->scroll[1])) kept_scroll_add(context, box);
        map_remove(&context->map, box->id);
        yzero_memory(box, sizeof(UI_BOX));
        box->next_sibling = context->free_head;
        context->free_head = i;
        context->live_count--;
    }

    // Close popups whose box is gone, such as a dropdown on a tab that was left. One opened this
    // frame may not have its box yet.
    for (u32 i = 0; i < context->popup_depth; ++i) {
        const UI_POPUP_ENTRY* popup = &context->popup_stack[i];
        if (popup->opened_frame == context->frame_index || map_find(&context->map, popup->id)) continue;
        while (context->popup_depth > i) ui_popup_close();
    }

    window_order_update(context);
    if (context->root) {
        ui_layout_compute(context->boxes, context->root, context->config.measure_text, context->config.measure_user_data);
        // Scrolled here, so that a box made this frame, like an item of a menu just opened, shows now.
        if (context->reveal_id != UI_ID_NONE && reveal_update(context)) {
            ui_layout_compute(context->boxes, context->root, context->config.measure_text, context->config.measure_user_data);
        }
    }
    draw_order_build(context);
    nav_focus_keep(context);
}
//END Frame

//START IDs
void ui_push_id_u64(u64 value) {
    UI_CONTEXT* context = g_ui_context;
    if (!context) return;
    if (context->id_depth >= UI_MAX_ID_STACK) {
        PRINT_ERROR("UI: ID stack full (%u).", UI_MAX_ID_STACK);
        return;
    }
    context->id_stack[context->id_depth] = hash_combine(current_seed(context), value);
    context->id_depth++;
}

void ui_push_id_absolute(UI_ID id) {
    UI_CONTEXT* context = g_ui_context;
    if (!context) return;
    u32 depth = context->id_depth;
    ui_push_id_u64(0);
    if (context->id_depth > depth) context->id_stack[depth] = id;
}

void ui_push_id_str(const char* str) {
    ui_push_id_u64(str ? hash_string(str) : 0);
}

void ui_pop_id(void) {
    UI_CONTEXT* context = g_ui_context;
    if (!context) return;
    u32 floor = context->parent_depth ? context->id_depth_at_parent[context->parent_depth - 1] + 1 : 0;
    if (context->id_depth <= floor) {
        PRINT_ERROR("UI: ui_pop_id without a matching ui_push_id.");
        return;
    }
    context->id_depth--;
}

UI_ID ui_id_from_label(const char* label) {
    UI_CONTEXT* context = g_ui_context;
    if (!context) return UI_ID_NONE;
    return id_for_label(context, label);
}

u32 ui_label_display_length(const char* label) {
    if (!label) return 0;
    u32 length = 0;
    while (label[length] && !(label[length] == '#' && label[length + 1] == '#')) length++;
    return length;
}
//END IDs
