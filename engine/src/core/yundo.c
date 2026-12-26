#include "yundo.h"

#include "core/logger.h"

#include <string.h>

#define MAX_BYTES_DEFAULT MEBIBYTES(64)
#define MAX_TYPES 32
#define MAX_DEPTH 32
#define NEVER_SAVED (~0ULL)

typedef struct STEP {
    YUNDO_STEP step;
    u64 key;
    u64 order;  // Later ones have higher numbers.
    u32 type;
} STEP;

typedef struct GROUP {
    u64 serial;  // Names the state after it. No other one has had it.
    u64 join_key;
    u32 first;  // In `steps`.
    u32 count;
    char label[64];
} GROUP;

typedef struct KEY {
    u64 key;  // 0: free.
    u64 order;
} KEY;

struct YUNDO {
    ALLOCATOR allocator;
    u64 max_bytes;
    u64 bytes;
    YUNDO_TYPE_DESC types[MAX_TYPES];  // Without `apply`: free.

    STEP* steps;
    u32 step_count;
    u32 step_capacity;
    u32 applied;  // Steps from here on can be redone.
    GROUP* groups;
    u32 group_count;
    u32 group_capacity;
    u32 position;  // The same for groups. Only without memory `applied` can be in the middle of the last one before it.
    u64 next_order;
    u64 last_serial;
    u64 base_serial;  // The state before the first group.
    u64 saved_serial;

    // The running group.
    u32 depth;
    u64 starts[MAX_DEPTH];  // The order of the first step of each.
    char label[64];
    u64 join_key;
    u64 group_bytes;
    b8 has_group;  // It has a place in `groups`, which is the last one.
    b8 is_lost;
    b8 is_applying;
    KEY* keys;  // Of its steps, with the order of the last one that has the key.
    u32 key_count;
    u32 key_capacity;  // A power of two.
};

// ---- Memory ----

void* yundo_allocate(YUNDO* undo, u64 size) {
    return allocator_allocate(&undo->allocator, size ? size : 1, 16, MEMORY_TAG_ENGINE);
}

void yundo_free(YUNDO* undo, void* block, u64 size) {
    allocator_free(&undo->allocator, block, size ? size : 1);
}

// Room for one more.
static b8 list_reserve(YUNDO* undo, void** list, u32 count, u32* capacity, u64 size) {
    if (count < *capacity) return true;
    const u32 larger = *capacity ? *capacity * 2 : 16;
    void* grown = allocator_reallocate(&undo->allocator, *list, *capacity * size, larger * size, 16, MEMORY_TAG_ENGINE);
    if (!grown) return false;
    *list = grown;
    *capacity = larger;
    return true;
}

// ---- Keys ----

static u64 key_make(u32 type, u64 key) {
    key = (key ^ (key >> 31)) * 0xBF58476D1CE4E5B9ULL + type;
    key = (key ^ (key >> 29)) * 0x94D049BB133111EBULL;
    key ^= key >> 32;
    return key ? key : 1;
}

static KEY* key_place(const YUNDO* undo, u64 key) {
    u32 i = (u32)key & (undo->key_capacity - 1);
    while (undo->keys[i].key && undo->keys[i].key != key) i = (i + 1) & (undo->key_capacity - 1);
    return &undo->keys[i];
}

static b8 keys_reserve(YUNDO* undo) {
    if ((undo->key_count + 1) * 2 <= undo->key_capacity) return true;
    KEY* old = undo->keys;
    const u32 old_capacity = undo->key_capacity;
    const u32 capacity = old_capacity ? old_capacity * 2 : 64;
    KEY* keys = allocator_allocate(&undo->allocator, sizeof(KEY) * capacity, 16, MEMORY_TAG_ENGINE);
    if (!keys) return false;
    undo->keys = keys;
    undo->key_capacity = capacity;
    for (u32 i = 0; i < old_capacity; ++i) {
        if (old[i].key) *key_place(undo, old[i].key) = old[i];
    }
    allocator_free(&undo->allocator, old, sizeof(KEY) * old_capacity);
    return true;
}

static void keys_clear(YUNDO* undo) {
    if (undo->key_capacity > 1024) {
        allocator_free(&undo->allocator, undo->keys, sizeof(KEY) * undo->key_capacity);
        undo->keys = 0;
        undo->key_capacity = 0;
    } else if (undo->key_count) {
        memset(undo->keys, 0, sizeof(KEY) * undo->key_capacity);
    }
    undo->key_count = 0;
}

// ---- Forgetting ----

static u64 step_bytes(const STEP* step) {
    return step->step.size + sizeof(STEP);
}

static void step_drop(YUNDO* undo, STEP* step) {
    undo->bytes -= step_bytes(step);
    if (step->key && undo->key_capacity) {
        KEY* key = key_place(undo, step->key);
        if (key->key && key->order == step->order) key->order = 0;
    }
    const YUNDO_TYPE_DESC* type = &undo->types[step->type - 1];
    if (type->drop) type->drop(undo, &step->step, type->user_data);
    yundo_free(undo, step->step.data, step->step.size);
}

static void steps_cut(YUNDO* undo, u32 count) {
    while (undo->step_count > count) step_drop(undo, &undo->steps[--undo->step_count]);
}

static u32 group_end(const GROUP* group) {
    return group->first + group->count;
}

// Whether a group is undone or redone in part, because there was no memory.
static b8 is_partial(const YUNDO* undo) {
    return undo->position && undo->applied != group_end(&undo->groups[undo->position - 1]);
}

static u64 current_serial(const YUNDO* undo) {
    return undo->position ? undo->groups[undo->position - 1].serial : undo->base_serial;
}

static void groups_cut(YUNDO* undo, u32 count) {
    undo->bytes -= (undo->group_count - count) * sizeof(GROUP);
    undo->group_count = count;
}

// Forgets what can be redone.
static void redo_drop(YUNDO* undo) {
    const b8 was_partial = is_partial(undo);
    steps_cut(undo, undo->applied);
    groups_cut(undo, undo->position);
    if (!was_partial) return;
    GROUP* last = &undo->groups[undo->position - 1];
    last->count = undo->applied - last->first;
    last->serial = ++undo->last_serial;
}

static void oldest_drop(YUNDO* undo) {
    const u32 count = undo->groups[0].count;
    undo->base_serial = is_partial(undo) && undo->position == 1 ? ++undo->last_serial : undo->groups[0].serial;
    for (u32 i = 0; i < count; ++i) step_drop(undo, &undo->steps[i]);
    undo->step_count -= count;
    undo->applied = undo->applied > count ? undo->applied - count : 0;
    memmove(undo->steps, undo->steps + count, sizeof(STEP) * undo->step_count);
    memmove(undo->groups, undo->groups + 1, sizeof(GROUP) * (undo->group_count - 1));
    groups_cut(undo, undo->group_count - 1);
    --undo->position;
    for (u32 i = 0; i < undo->group_count; ++i) undo->groups[i].first -= count;
}

// Until everything is below the limit. The running group stays.
static void trim(YUNDO* undo) {
    while (undo->bytes > undo->max_bytes && undo->group_count > (undo->has_group ? 1U : 0U)) {
        if (undo->position && !(is_partial(undo) && undo->position == 1 && undo->group_count > 1)) {
            oldest_drop(undo);
        } else {
            // The last one that could be redone.
            steps_cut(undo, undo->groups[undo->group_count - 1].first);
            groups_cut(undo, undo->group_count - 1);
        }
    }
}

static void all_drop(YUNDO* undo) {
    steps_cut(undo, 0);
    groups_cut(undo, 0);
    undo->applied = undo->position = 0;
    undo->has_group = false;
    keys_clear(undo);
}

void yundo_lose(YUNDO* undo) {
    all_drop(undo);
    undo->base_serial = ++undo->last_serial;
    undo->is_lost = undo->depth != 0;
}

void yundo_clear(YUNDO* undo) {
    if (undo->depth || undo->is_applying) {
        PRINT_ERROR("yundo_clear was called in a group.");
        return;
    }
    const u64 serial = is_partial(undo) ? ++undo->last_serial : current_serial(undo);
    all_drop(undo);
    undo->base_serial = serial;
}

// ---- The journal ----

YUNDO* yundo_create(const YUNDO_CONFIG* config) {
    const ALLOCATOR allocator = config ? config->allocator : (ALLOCATOR){0};
    YUNDO* undo = allocator_allocate(&allocator, sizeof(YUNDO), _Alignof(YUNDO), MEMORY_TAG_ENGINE);
    if (!undo) return 0;
    *undo = (YUNDO){.allocator = allocator, .max_bytes = config && config->max_bytes ? config->max_bytes : MAX_BYTES_DEFAULT, .next_order = 1};
    return undo;
}

void yundo_destroy(YUNDO* undo) {
    if (!undo) return;
    all_drop(undo);
    allocator_free(&undo->allocator, undo->keys, sizeof(KEY) * undo->key_capacity);
    allocator_free(&undo->allocator, undo->steps, sizeof(STEP) * undo->step_capacity);
    allocator_free(&undo->allocator, undo->groups, sizeof(GROUP) * undo->group_capacity);
    const ALLOCATOR allocator = undo->allocator;
    allocator_free(&allocator, undo, sizeof(YUNDO));
}

u32 yundo_type_register(YUNDO* undo, const YUNDO_TYPE_DESC* desc) {
    for (u32 i = 0; i < MAX_TYPES && desc->apply; ++i) {
        if (undo->types[i].apply) continue;
        undo->types[i] = *desc;
        return i + 1;
    }
    PRINT_ERROR("The undo step type '%s' has no apply, or there are too many types.", desc->name ? desc->name : "");
    return 0;
}

void yundo_type_remove(YUNDO* undo, u32 type) {
    if (!type || type > MAX_TYPES || !undo->types[type - 1].apply) return;
    const b8 was_saved = yundo_is_saved(undo);
    u32 kept = 0, applied = 0, kept_groups = 0, position = 0;
    for (u32 g = 0; g < undo->group_count; ++g) {
        GROUP group = undo->groups[g];
        const u32 end = group_end(&group);
        const u32 first = kept;
        for (u32 i = group.first; i < end; ++i) {
            if (undo->steps[i].type == type) {
                step_drop(undo, &undo->steps[i]);
                continue;
            }
            if (i < undo->applied) ++applied;
            undo->steps[kept++] = undo->steps[i];
        }
        const b8 is_running = undo->has_group && g + 1 == undo->group_count;
        if (kept == first && !is_running) continue;
        group.first = first;
        group.count = kept - first;
        undo->groups[kept_groups++] = group;
        if (g < undo->position) position = kept_groups;
    }
    undo->step_count = kept;
    undo->applied = applied;
    undo->position = position;
    groups_cut(undo, kept_groups);
    if (was_saved) {
        undo->saved_serial = current_serial(undo);
    } else if (undo->saved_serial == current_serial(undo)) {
        undo->saved_serial = NEVER_SAVED;
    }
    undo->types[type - 1] = (YUNDO_TYPE_DESC){0};
}

static void label_copy(char out_label[64], const char* label) {
    u32 length = 0;
    while (label && label[length] && length < 63) ++length;
    // Not in the middle of a character.
    if (label && label[length]) {
        while (length && ((u8)label[length] & 0xC0) == 0x80) --length;
    }
    memset(out_label, 0, 64);
    if (length) memcpy(out_label, label, length);
}

static void record_all(YUNDO* undo, b8 is_last) {
    for (u32 i = 0; i < MAX_TYPES; ++i) {
        if (undo->types[i].record) undo->types[i].record(undo, is_last, undo->types[i].user_data);
    }
}

static void done_all(YUNDO* undo) {
    for (u32 i = 0; i < MAX_TYPES; ++i) {
        if (undo->types[i].done) undo->types[i].done(undo, undo->types[i].user_data);
    }
}

b8 yundo_group_begin_joined(YUNDO* undo, const char* label, u64 join_key) {
    if (undo->is_applying || undo->depth == MAX_DEPTH) {
        PRINT_ERROR("An undo group can't begin while a step is applied, or in 32 others.");
        return false;
    }
    if (undo->depth) {
        record_all(undo, false);
        undo->starts[undo->depth++] = undo->next_order;
        return true;
    }
    const GROUP* last = undo->position ? &undo->groups[undo->position - 1] : 0;
    undo->has_group = join_key && last && last->count && last->join_key == join_key && undo->position == undo->group_count && !is_partial(undo) && last->serial != undo->saved_serial;
    undo->starts[0] = undo->has_group ? undo->steps[last->first].order : undo->next_order;
    if (!undo->has_group) keys_clear(undo);
    undo->group_bytes = 0;
    for (u32 i = 0; undo->has_group && i < last->count; ++i) undo->group_bytes += step_bytes(&undo->steps[last->first + i]);
    label_copy(undo->label, label);
    undo->join_key = join_key;
    undo->depth = 1;
    return true;
}

b8 yundo_group_begin(YUNDO* undo, const char* label) {
    return yundo_group_begin_joined(undo, label, 0);
}

static void outermost_end(YUNDO* undo) {
    if (undo->has_group && !undo->groups[undo->position - 1].count) {
        --undo->position;
        groups_cut(undo, undo->position);
    }
    undo->has_group = false;
    undo->is_lost = false;
}

void yundo_group_end(YUNDO* undo) {
    if (!undo->depth || undo->is_applying) {
        PRINT_ERROR("yundo_group_end was called without a group.");
        return;
    }
    if (undo->depth == 1) record_all(undo, true);
    if (!--undo->depth) outermost_end(undo);
}

b8 yundo_is_in_group(const YUNDO* undo) {
    return undo->depth != 0;
}

b8 yundo_is_lost(const YUNDO* undo) {
    return undo->is_lost;
}

static E_YUNDO_RESULT step_apply(YUNDO* undo, STEP* step, E_YUNDO_DIRECTION direction) {
    const YUNDO_TYPE_DESC* type = &undo->types[step->type - 1];
    undo->bytes -= step->step.size;
    undo->is_applying = true;
    const E_YUNDO_RESULT result = type->apply(undo, &step->step, direction, type->user_data);
    undo->is_applying = false;
    undo->bytes += step->step.size;
    return result;
}

b8 yundo_group_cancel(YUNDO* undo) {
    if (!undo->depth || undo->is_applying) {
        PRINT_ERROR("yundo_group_cancel was called without a group.");
        return false;
    }
    record_all(undo, undo->depth == 1);
    b8 ok = !undo->is_lost;
    const u64 start = undo->starts[undo->depth - 1];
    GROUP* group = undo->has_group ? &undo->groups[undo->position - 1] : 0;
    while (ok && group && group->count && undo->steps[undo->step_count - 1].order >= start) {
        ok = step_apply(undo, &undo->steps[undo->step_count - 1], YUNDO_CANCEL) != YUNDO_FAILED;
        if (!ok) break;
        undo->group_bytes = undo->group_bytes > step_bytes(&undo->steps[undo->step_count - 1]) ? undo->group_bytes - step_bytes(&undo->steps[undo->step_count - 1]) : 0;
        steps_cut(undo, undo->step_count - 1);
        undo->applied = undo->step_count;
        --group->count;
    }
    if (!--undo->depth) outermost_end(undo);
    done_all(undo);
    if (!ok) PRINT_ERROR("A group of changes can't be taken back: there is no memory, or it is larger than the limit for undo.");
    return ok;
}

b8 yundo_has(const YUNDO* undo, u32 type, u64 key) {
    if (!key || !undo->depth || !undo->key_count) return false;
    const KEY* found = key_place(undo, key_make(type, key));
    return found->key && found->order >= undo->starts[undo->depth - 1];
}

// A step that isn't in the list yet. False without memory.
static b8 step_make(YUNDO* undo, u32 type, const void* data, u64 size, STEP* out_step) {
    if (!type || type > MAX_TYPES || !undo->types[type - 1].apply) {
        PRINT_ERROR("An undo step has a type that isn't registered.");
        return false;
    }
    if (!list_reserve(undo, (void**)&undo->steps, undo->step_count, &undo->step_capacity, sizeof(STEP))) return false;
    void* own = yundo_allocate(undo, size);
    if (!own) return false;
    if (data && size) memcpy(own, data, size);
    *out_step = (STEP){.step = {own, size}, .type = type};
    return true;
}

void* yundo_push(YUNDO* undo, u32 type, u64 key, const void* data, u64 size) {
    if (undo->is_applying) {
        PRINT_ERROR("An undo step can't be added while another one is applied.");
        return 0;
    }
    if (!undo->depth) {
        yundo_group_begin(undo, 0);
        void* own = yundo_push(undo, type, key, data, size);
        yundo_group_end(undo);
        return own;
    }
    if (undo->is_lost) return 0;
    if (undo->group_bytes + size + sizeof(STEP) + sizeof(GROUP) > undo->max_bytes) {
        PRINT_WARNING("A change is larger than the %llu KiB for undo, so it and everything before it can't be undone.", (unsigned long long)(undo->max_bytes / 1024));
        yundo_lose(undo);
        return 0;
    }
    STEP step;
    if (key && !keys_reserve(undo)) return 0;
    if (!list_reserve(undo, (void**)&undo->groups, undo->group_count, &undo->group_capacity, sizeof(GROUP))) return 0;
    if (!step_make(undo, type, data, size, &step)) return 0;
    if (!undo->has_group) {
        redo_drop(undo);
        GROUP* group = &undo->groups[undo->group_count++];
        *group = (GROUP){.serial = ++undo->last_serial, .join_key = undo->join_key, .first = undo->step_count};
        memcpy(group->label, undo->label, sizeof(group->label));
        undo->position = undo->group_count;
        undo->bytes += sizeof(GROUP);
        undo->has_group = true;
    }
    step.order = undo->next_order++;
    if (key) {
        step.key = key_make(type, key);
        KEY* place = key_place(undo, step.key);
        if (!place->key) ++undo->key_count;
        *place = (KEY){step.key, step.order};
    }
    undo->steps[undo->step_count++] = step;
    undo->applied = undo->step_count;
    ++undo->groups[undo->position - 1].count;
    undo->bytes += step_bytes(&step);
    undo->group_bytes += step_bytes(&step);
    trim(undo);
    return step.step.data;
}

void yundo_pop(YUNDO* undo) {
    if (!undo->has_group || !undo->groups[undo->position - 1].count) return;
    undo->group_bytes -= step_bytes(&undo->steps[undo->step_count - 1]);
    steps_cut(undo, undo->step_count - 1);
    undo->applied = undo->step_count;
    --undo->groups[undo->position - 1].count;
}

b8 yundo_attach(YUNDO* undo, u32 type, const void* data, u64 size) {
    STEP step;
    if (undo->is_applying || !step_make(undo, type, data, size, &step)) return false;
    step.order = undo->next_order++;
    undo->bytes += step_bytes(&step);
    if (!undo->position || is_partial(undo)) {
        step_drop(undo, &step);
        return true;
    }
    memmove(undo->steps + undo->applied + 1, undo->steps + undo->applied, sizeof(STEP) * (undo->step_count - undo->applied));
    undo->steps[undo->applied++] = step;
    ++undo->step_count;
    ++undo->groups[undo->position - 1].count;
    for (u32 i = undo->position; i < undo->group_count; ++i) ++undo->groups[i].first;
    trim(undo);
    return true;
}

// ---- Undo and redo ----

// Applies steps until `applied` is there. Without memory it goes back, or stays in the middle if there is none for that
// either: each step knows which way it goes next.
static b8 apply_until(YUNDO* undo, u32 wanted, b8* out_is_changed) {
    const u32 start = undo->applied;
    b8 ok = true;
    for (u32 pass = 0; pass < 2; ++pass) {
        const u32 target = pass ? start : wanted;
        while (undo->applied != target) {
            const b8 is_redo = target > undo->applied;
            const E_YUNDO_RESULT result = step_apply(undo, &undo->steps[is_redo ? undo->applied : undo->applied - 1], is_redo ? YUNDO_AGAIN : YUNDO_BACK);
            if (result == YUNDO_FAILED) {
                ok = false;
                break;
            }
            *out_is_changed |= result == YUNDO_DONE;
            undo->applied += is_redo ? 1 : -1;
        }
        if (ok) return true;
    }
    PRINT_ERROR("There is no memory to undo or redo a change.");
    return false;
}

static b8 can_apply(const YUNDO* undo) {
    if (!undo->depth && !undo->is_applying) return true;
    PRINT_WARNING("Nothing can be undone or redone while a change is being made.");
    return false;
}

b8 yundo_undo(YUNDO* undo) {
    if (!can_apply(undo)) return false;
    b8 is_changed = false, ok = true;
    while (ok && !is_changed && undo->position) {
        const u32 first = undo->groups[undo->position - 1].first;
        ok = apply_until(undo, first, &is_changed);
        if (undo->applied == first) --undo->position;
    }
    done_all(undo);
    trim(undo);
    return ok && is_changed;
}

b8 yundo_redo(YUNDO* undo) {
    if (!can_apply(undo)) return false;
    b8 is_changed = false, ok = true;
    while (ok && !is_changed && (is_partial(undo) || undo->position < undo->group_count)) {
        if (!is_partial(undo)) ++undo->position;
        const GROUP* group = &undo->groups[undo->position - 1];
        ok = apply_until(undo, group_end(group), &is_changed);
        if (undo->applied == group->first) --undo->position;
    }
    done_all(undo);
    trim(undo);
    return ok && is_changed;
}

const char* yundo_undo_label(const YUNDO* undo) {
    return undo->position ? undo->groups[undo->position - 1].label : 0;
}

const char* yundo_redo_label(const YUNDO* undo) {
    if (is_partial(undo)) return undo->groups[undo->position - 1].label;
    return undo->position < undo->group_count ? undo->groups[undo->position].label : 0;
}

void yundo_saved_set(YUNDO* undo) {
    if (is_partial(undo)) {
        // Nothing else is this state.
        redo_drop(undo);
    }
    undo->saved_serial = current_serial(undo);
}

b8 yundo_is_saved(const YUNDO* undo) {
    return !is_partial(undo) && current_serial(undo) == undo->saved_serial;
}

u64 yundo_bytes(const YUNDO* undo) {
    return undo->bytes;
}
