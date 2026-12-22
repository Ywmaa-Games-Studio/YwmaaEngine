#include "ui_core.h"
#include "ui_layout.h"

#include "core/logger.h"
#include "core/ymemory.h"
#include "core/ystring.h"

#define UI_DEFAULT_MAX_BOXES 4096
#define UI_DEFAULT_FRAME_MEMORY (256 * 1024)

static UI_CONTEXT* g_ui_context = 0;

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
b8 ui_context_create(const UI_CONFIG* config, UI_CONTEXT* out_context) {
    if (!out_context) return false;
    yzero_memory(out_context, sizeof(UI_CONTEXT));
    if (config) out_context->config = *config;
    if (out_context->config.max_boxes == 0) out_context->config.max_boxes = UI_DEFAULT_MAX_BOXES;
    if (out_context->config.frame_memory_size == 0) out_context->config.frame_memory_size = UI_DEFAULT_FRAME_MEMORY;

    out_context->box_capacity = out_context->config.max_boxes + 1;
    u64 boxes_size = sizeof(UI_BOX) * out_context->box_capacity;
    out_context->boxes = yallocate_aligned(boxes_size, 16, MEMORY_TAG_UI);
    yzero_memory(out_context->boxes, boxes_size);
    // Free list in ascending order, so the first box made is index 1.
    for (u32 i = 1; i < out_context->box_capacity; ++i) {
        out_context->boxes[i].next_sibling = i + 1 < out_context->box_capacity ? i + 1 : UI_INDEX_NONE;
    }
    out_context->free_head = 1;

    u32 map_capacity = 16;
    while (map_capacity < out_context->config.max_boxes * 2) map_capacity <<= 1;
    out_context->map.capacity = map_capacity;
    out_context->map.keys = yallocate_aligned(sizeof(UI_ID) * map_capacity, 16, MEMORY_TAG_UI);
    out_context->map.values = yallocate_aligned(sizeof(u32) * map_capacity, 16, MEMORY_TAG_UI);
    yzero_memory(out_context->map.keys, sizeof(UI_ID) * map_capacity);
    yzero_memory(out_context->map.values, sizeof(u32) * map_capacity);

    void* frame_block = yallocate_aligned(out_context->config.frame_memory_size, 16, MEMORY_TAG_UI);
    linear_allocator_create(out_context->config.frame_memory_size, frame_block, &out_context->frame_memory);
    return true;
}

void ui_context_destroy(UI_CONTEXT* context) {
    if (!context) return;
    if (g_ui_context == context) g_ui_context = 0;
    void* frame_block = context->frame_memory.memory;
    linear_allocator_destroy(&context->frame_memory);
    if (frame_block) yfree(frame_block);
    if (context->map.keys) yfree(context->map.keys);
    if (context->map.values) yfree(context->map.values);
    if (context->boxes) yfree(context->boxes);
    yzero_memory(context, sizeof(UI_CONTEXT));
}

void ui_context_set_current(UI_CONTEXT* context) { g_ui_context = context; }
UI_CONTEXT* ui_context_get_current(void) { return g_ui_context; }
//END Context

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

static const char* frame_string_copy(UI_CONTEXT* context, const char* str, u32* out_length) {
    u64 length = string_length(str);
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

// Starts a fresh frame for a box: links and per-frame properties are cleared, retained state kept.
static void box_reset_for_frame(UI_BOX* box) {
    UI_BOX retained = *box;
    yzero_memory(box, sizeof(UI_BOX));
    box->id = retained.id;
    box->rect = retained.rect;
    box->scroll[0] = retained.scroll[0];
    box->scroll[1] = retained.scroll[1];
    box->hot_t = retained.hot_t;
    box->active_t = retained.active_t;
    box->property_hash = retained.property_hash;
}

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
    }

    UI_BOX* box = &context->boxes[index];
    box_reset_for_frame(box);
    box->flags = flags;
    box->last_frame_touched = context->frame_index;
    if (label) box->label = frame_string_copy(context, label, 0);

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
//END Boxes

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
    context->parent_depth = 0;
    context->id_depth = 0;
    context->duplicate_id_count = 0;

    u32 index;
    UI_BOX* root = box_touch(context, "##ui_root", 0, &index);
    root->size[UI_AXIS_X] = UI_FIXED(width);
    root->size[UI_AXIS_Y] = UI_FIXED(height);
    root->layout.axis = UI_AXIS_Y;
    context->root = index;
    parent_push(context, index, root->id);
}

void ui_end_frame(void) {
    UI_CONTEXT* context = g_ui_context;
    if (!context || !context->in_frame) return;
    if (context->parent_depth != 1) {
        PRINT_ERROR("UI: %u ui_box_begin without ui_box_end this frame.", context->parent_depth - 1);
    }
    context->parent_depth = 0;
    context->id_depth = 0;
    context->in_frame = false;

    // Remove the boxes this frame did not touch.
    for (u32 i = 1; i < context->box_capacity; ++i) {
        UI_BOX* box = &context->boxes[i];
        if (box->id == UI_ID_NONE || box->last_frame_touched == context->frame_index) continue;
        map_remove(&context->map, box->id);
        yzero_memory(box, sizeof(UI_BOX));
        box->next_sibling = context->free_head;
        context->free_head = i;
        context->live_count--;
    }

    if (context->root) {
        ui_layout_compute(context->boxes, context->root, context->config.measure_text, context->config.measure_user_data);
    }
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
