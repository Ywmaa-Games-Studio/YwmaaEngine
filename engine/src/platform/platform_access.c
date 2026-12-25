#include "platform/platform_access.h"

#ifdef YACCESSKIT

#include "core/language.h"
#include "core/logger.h"
#include "core/ymemory.h"
#include "core/ymutex.h"

#ifdef YPLATFORM_WINDOWS
#include <windows.h>
#endif
#include <accesskit.h>
#include <stdatomic.h>
#include <stdio.h>

#define ACCESS_MAX_ACTIONS 32
#define ACCESS_ROOT 0  // the window's node; no other has this ID
#define ACCESS_MAX_RUNS 512      // of a text field: what is after them isn't read
#define ACCESS_RUN_CHARACTERS 200  // AccessKit counts them in 8 bits

// A node of this frame, linked to its children.
typedef struct ACCESS_ENTRY {
    UI_ACCESS_NODE node;  // its ID is mixed with the UI's, and parent is an entry
    u32 first_child, last_child, next_sibling;  // entries; 0: none
    u32 child_count;
} ACCESS_ENTRY;

// What was sent of a node.
typedef struct ACCESS_SENT {
    u64 id;  // 0: free
    u64 hash;
    u32 entry;
} ACCESS_SENT;

typedef struct ACCESS_STATE {
#ifdef YPLATFORM_WINDOWS
    accesskit_windows_adapter* adapter;
#else
    accesskit_unix_adapter* adapter;
#endif
    // Set by AccessKit's own threads.
    atomic_bool is_active;
    atomic_bool is_restarted;  // the reader has nothing yet: send everything
    atomic_bool needs_frame;
    YMUTEX action_mutex;
    PLATFORM_ACCESS_ACTION actions[ACCESS_MAX_ACTIONS];
    u32 action_count;

    //START The frame's nodes
    const char* title;
    f32 width, height;
    b8 in_frame;
    b8 window_has_focus;
    u64 focus_id;
    ACCESS_ENTRY* entries;  // [capacity]; 0 is the window
    u32 entry_count, capacity;
    ACCESS_SENT* sent[2];  // hash tables, [capacity * 2]: this frame's nodes, and what the reader has
    u32 sent_now;
    accesskit_node_id* child_ids;  // [capacity]
    accesskit_node_id run_ids[ACCESS_MAX_RUNS];
    //END The frame's nodes
} ACCESS_STATE;

static ACCESS_STATE access_state;

//START From AccessKit, on any thread
static accesskit_tree_update* on_activation(void* user) {
    (void)user;
    atomic_store(&access_state.is_restarted, true);
    atomic_store(&access_state.is_active, true);
    atomic_store(&access_state.needs_frame, true);
    return 0;  // it comes with the next frame
}

#ifndef YPLATFORM_WINDOWS
static void on_deactivation(void* user) {
    (void)user;
    atomic_store(&access_state.is_active, false);
}
#endif

static void on_action(accesskit_action_request* request, void* user) {
    (void)user;
    PLATFORM_ACCESS_ACTION action = {.id = request->target_node};
    switch (request->action) {
        case ACCESSKIT_ACTION_CLICK:
        case ACCESSKIT_ACTION_EXPAND:
        case ACCESSKIT_ACTION_COLLAPSE: action.action = UI_ACCESS_ACTION_PRESS; break;
        case ACCESSKIT_ACTION_FOCUS: action.action = UI_ACCESS_ACTION_FOCUS; break;
        case ACCESSKIT_ACTION_INCREMENT: action.action = UI_ACCESS_ACTION_INCREASE; break;
        case ACCESSKIT_ACTION_DECREMENT: action.action = UI_ACCESS_ACTION_DECREASE; break;
        case ACCESSKIT_ACTION_SCROLL_INTO_VIEW: action.action = UI_ACCESS_ACTION_SHOW; break;
        case ACCESSKIT_ACTION_SET_VALUE:
            if (request->data.has_value && request->data.value.tag == ACCESSKIT_ACTION_DATA_NUMERIC_VALUE) {
                action.action = UI_ACCESS_ACTION_SET_VALUE;
                action.value = (f32)request->data.value.numeric_value;
            }
            break;
        default: break;
    }
    accesskit_action_request_free(request);
    if (action.action == UI_ACCESS_ACTION_NONE || !ymutex_lock(&access_state.action_mutex)) return;
    if (access_state.action_count < ACCESS_MAX_ACTIONS) access_state.actions[access_state.action_count++] = action;
    ymutex_unlock(&access_state.action_mutex);
    atomic_store(&access_state.needs_frame, true);
}
//END From AccessKit, on any thread

void platform_access_startup(void* window) {
    ACCESS_STATE* state = &access_state;
    if (state->adapter || !ymutex_create(&state->action_mutex)) return;
#ifdef YPLATFORM_WINDOWS
    state->adapter = accesskit_windows_adapter_new((HWND)window, false, on_action, 0);
#else
    (void)window;
    state->adapter = accesskit_unix_adapter_new(on_activation, 0, on_action, 0, on_deactivation, 0);
#endif
    if (!state->adapter) PRINT_WARNING("Screen readers can't be reached.");
}

void platform_access_shutdown(void) {
    ACCESS_STATE* state = &access_state;
    if (!state->adapter) return;
#ifdef YPLATFORM_WINDOWS
    accesskit_windows_adapter_free(state->adapter);
#else
    accesskit_unix_adapter_free(state->adapter);
#endif
    ymutex_destroy(&state->action_mutex);
    if (state->entries) yfree(state->entries);
    if (state->sent[0]) yfree(state->sent[0]);
    if (state->sent[1]) yfree(state->sent[1]);
    if (state->child_ids) yfree(state->child_ids);
    yzero_memory(state, sizeof(*state));
}

b8 platform_access_is_active(void) {
    return access_state.adapter && atomic_load(&access_state.is_active);
}

b8 platform_access_needs_frame(void) {
    return access_state.adapter && atomic_load(&access_state.needs_frame);
}

b8 platform_access_action_next(PLATFORM_ACCESS_ACTION* out_action) {
    ACCESS_STATE* state = &access_state;
    if (!state->adapter) return false;
    // Before looking: what comes in after that asks for a frame of its own.
    atomic_store(&state->needs_frame, false);
    if (!ymutex_lock(&state->action_mutex)) return false;
    b8 has_action = state->action_count > 0;
    if (has_action) {
        *out_action = state->actions[0];
        state->action_count--;
        for (u32 i = 0; i < state->action_count; ++i) state->actions[i] = state->actions[i + 1];
    }
    ymutex_unlock(&state->action_mutex);
    return has_action;
}

//START Nodes of a frame
// The place of an ID in a table: where it is, or a free one.
static ACCESS_SENT* sent_find(ACCESS_SENT* table, u32 size, u64 id) {
    u32 at = (u32)((id * 0x9E3779B97F4A7C15ull) >> 32) % size;
    while (table[at].id && table[at].id != id) at = at + 1 < size ? at + 1 : 0;
    return &table[at];
}

static b8 memory_replace(void** memory, u64 size, const void* from, u64 from_size) {
    void* larger = yallocate_aligned(size, 16, MEMORY_TAG_UI);
    if (!larger) return false;
    yzero_memory(larger, size);
    if (from_size) ycopy_memory(larger, from, from_size);
    if (*memory) yfree(*memory);
    *memory = larger;
    return true;
}

static b8 entries_reserve(ACCESS_STATE* state, u32 count) {
    if (count <= state->capacity) return true;
    const u32 capacity = count > state->capacity * 2 ? count : state->capacity * 2;
    const u64 table_size = sizeof(ACCESS_SENT) * capacity * 2;
    ACCESS_SENT* old[2] = {state->sent[0], state->sent[1]};
    state->sent[0] = state->sent[1] = 0;
    b8 done = memory_replace((void**)&state->sent[0], table_size, 0, 0) && memory_replace((void**)&state->sent[1], table_size, 0, 0) &&
              memory_replace((void**)&state->child_ids, sizeof(accesskit_node_id) * capacity, 0, 0) &&
              memory_replace((void**)&state->entries, sizeof(ACCESS_ENTRY) * capacity, state->entries, sizeof(ACCESS_ENTRY) * state->entry_count);
    for (u32 t = 0; t < 2; ++t) {
        for (u32 i = 0; done && old[t] && i < state->capacity * 2; ++i) {
            if (old[t][i].id) *sent_find(state->sent[t], capacity * 2, old[t][i].id) = old[t][i];
        }
        if (old[t]) yfree(old[t]);
    }
    state->capacity = done ? capacity : 0;
    return done;
}

void platform_access_begin(const char* title, f32 width, f32 height, b8 window_has_focus) {
    ACCESS_STATE* state = &access_state;
    if (!state->adapter) return;
    if (window_has_focus != state->window_has_focus) {
        state->window_has_focus = window_has_focus;
#ifdef YPLATFORM_WINDOWS
        accesskit_windows_queued_events* events = accesskit_windows_adapter_update_window_focus_state(state->adapter, window_has_focus);
        if (events) accesskit_windows_queued_events_raise(events);
#else
        accesskit_unix_adapter_update_window_focus_state(state->adapter, window_has_focus);
#endif
    }
    state->entry_count = 0;
    state->in_frame = platform_access_is_active() && entries_reserve(state, 256);
    if (!state->in_frame) return;
    state->title = title ? title : "";
    state->width = width;
    state->height = height;
    state->focus_id = ACCESS_ROOT;
    state->sent_now = !state->sent_now;
    yzero_memory(state->sent[state->sent_now], sizeof(ACCESS_SENT) * state->capacity * 2);
    state->entries[state->entry_count++] = (ACCESS_ENTRY){0};
}

void platform_access_add(const UI_ACCESS_NODE* nodes, u32 count, u64 id_salt) {
    ACCESS_STATE* state = &access_state;
    if (!state->in_frame || !nodes || !count) return;
    const u32 first = state->entry_count;
    if (!entries_reserve(state, first + count)) {
        state->in_frame = false;
        return;
    }
    for (u32 i = 0; i < count; ++i) {
        const u32 index = first + i;
        ACCESS_ENTRY* entry = &state->entries[index];
        *entry = (ACCESS_ENTRY){.node = nodes[i]};
        entry->node.id ^= id_salt;
        entry->node.parent = nodes[i].parent < i ? first + nodes[i].parent : 0;
        state->entry_count++;
        // AccessKit ends the program if an ID comes twice, so only the first one counts.
        ACCESS_SENT* sent = entry->node.id != ACCESS_ROOT ? sent_find(state->sent[state->sent_now], state->capacity * 2, entry->node.id) : 0;
        if (!sent || sent->id) {
            entry->node.id = ACCESS_ROOT;
            continue;
        }
        *sent = (ACCESS_SENT){.id = entry->node.id, .entry = index};
        // The children of one that doesn't count go to its parent.
        while (entry->node.parent && state->entries[entry->node.parent].node.id == ACCESS_ROOT) entry->node.parent = state->entries[entry->node.parent].node.parent;
        ACCESS_ENTRY* parent = &state->entries[entry->node.parent];
        if (parent->last_child) state->entries[parent->last_child].next_sibling = index;
        else parent->first_child = index;
        parent->last_child = index;
        parent->child_count++;
        if (entry->node.state & UI_ACCESS_FOCUSED) state->focus_id = entry->node.id;
    }
}

static u64 hash_add(u64 hash, const void* data, u64 size) {
    const u8* bytes = data;
    for (u64 i = 0; i < size; ++i) hash = (hash ^ bytes[i]) * 0x100000001B3ull;
    return hash;
}

static u64 entry_hash(const ACCESS_STATE* state, const ACCESS_ENTRY* entry) {
    const UI_ACCESS_NODE* node = &entry->node;
    const u32 numbers[] = {(u32)node->role, node->state, node->index, node->count, node->has_range, node->name_length, node->value_length, node->description_length};
    const u32 caret[] = {node->has_caret, node->caret, node->anchor};
    const f32 reals[] = {node->rect.x, node->rect.y, node->rect.w, node->rect.h, node->number, node->min, node->max};
    u64 hash = hash_add(hash_add(0xCBF29CE484222325ull, numbers, sizeof(numbers)), reals, sizeof(reals));
    hash = hash_add(hash, caret, sizeof(caret));
    hash = hash_add(hash, node->name, node->name_length);
    hash = hash_add(hash, node->value, node->value_length);
    hash = hash_add(hash, node->description, node->description_length);
    for (u32 c = entry->first_child; c; c = state->entries[c].next_sibling) hash = hash_add(hash, &state->entries[c].node.id, sizeof(u64));
    return hash;
}

static accesskit_role role_from(const UI_ACCESS_NODE* node) {
    switch (node->role) {
        case UI_ACCESS_GROUP: return ACCESSKIT_ROLE_GROUP;
        case UI_ACCESS_TEXT: return ACCESSKIT_ROLE_LABEL;
        case UI_ACCESS_BUTTON: return ACCESSKIT_ROLE_BUTTON;
        case UI_ACCESS_CHECK_BOX: return ACCESSKIT_ROLE_CHECK_BOX;
        case UI_ACCESS_RADIO: return ACCESSKIT_ROLE_RADIO_BUTTON;
        case UI_ACCESS_SWITCH: return ACCESSKIT_ROLE_SWITCH;
        case UI_ACCESS_SLIDER: return ACCESSKIT_ROLE_SLIDER;
        case UI_ACCESS_TEXT_INPUT: return ACCESSKIT_ROLE_TEXT_INPUT;
        case UI_ACCESS_TEXT_AREA: return ACCESSKIT_ROLE_MULTILINE_TEXT_INPUT;
        case UI_ACCESS_NUMBER_INPUT: return ACCESSKIT_ROLE_SPIN_BUTTON;
        case UI_ACCESS_IMAGE: return ACCESSKIT_ROLE_IMAGE;
        case UI_ACCESS_TAB_LIST: return ACCESSKIT_ROLE_TAB_LIST;
        case UI_ACCESS_TAB: return ACCESSKIT_ROLE_TAB;
        case UI_ACCESS_COMBO_BOX: return ACCESSKIT_ROLE_COMBO_BOX;
        case UI_ACCESS_LIST_BOX: return ACCESSKIT_ROLE_LIST_BOX;
        case UI_ACCESS_OPTION: return ACCESSKIT_ROLE_LIST_BOX_OPTION;
        case UI_ACCESS_MENU_BAR: return ACCESSKIT_ROLE_MENU_BAR;
        case UI_ACCESS_MENU: return ACCESSKIT_ROLE_MENU;
        case UI_ACCESS_MENU_ITEM: return node->state & UI_ACCESS_CAN_CHECK ? ACCESSKIT_ROLE_MENU_ITEM_CHECK_BOX : ACCESSKIT_ROLE_MENU_ITEM;
        case UI_ACCESS_TREE: return ACCESSKIT_ROLE_TREE;
        case UI_ACCESS_TREE_ITEM: return ACCESSKIT_ROLE_TREE_ITEM;
        case UI_ACCESS_TABLE: return ACCESSKIT_ROLE_GRID;
        case UI_ACCESS_ROW_GROUP: return ACCESSKIT_ROLE_ROW_GROUP;
        case UI_ACCESS_ROW: return ACCESSKIT_ROLE_ROW;
        case UI_ACCESS_COLUMN_HEADER: return ACCESSKIT_ROLE_COLUMN_HEADER;
        case UI_ACCESS_CELL: return ACCESSKIT_ROLE_GRID_CELL;
        case UI_ACCESS_PROGRESS: return ACCESSKIT_ROLE_PROGRESS_INDICATOR;
        case UI_ACCESS_DIALOG: return ACCESSKIT_ROLE_DIALOG;
        case UI_ACCESS_SEPARATOR: return ACCESSKIT_ROLE_SPLITTER;
        case UI_ACCESS_STATUS: return ACCESSKIT_ROLE_STATUS;
        case UI_ACCESS_ALERT: return ACCESSKIT_ROLE_ALERT;
    }
    return ACCESSKIT_ROLE_GROUP;
}

// 0.8f as a double is 0.800000011920929, and a reader says all of that.
static f64 number_from(f32 value) {
    if (value > 1.0e9f || value < -1.0e9f) return value;
    const f64 scaled = (f64)value * 1.0e4;
    return (f64)(i64)(scaled < 0.0 ? scaled - 0.5 : scaled + 0.5) / 1.0e4;
}

static b8 is_text_field(const UI_ACCESS_NODE* node) {
    return node->role == UI_ACCESS_TEXT_INPUT || node->role == UI_ACCESS_TEXT_AREA || node->role == UI_ACCESS_NUMBER_INPUT;
}

// The text of a field, as children with at most a line each: this is how a reader follows typing and the caret.
static void text_runs_push(ACCESS_STATE* state, const UI_ACCESS_NODE* from, accesskit_node* field, accesskit_tree_update* update) {
    u8 lengths[ACCESS_RUN_CHARACTERS], word_starts[ACCESS_RUN_CHARACTERS];
    accesskit_text_position ends[2] = {0};  // anchor, caret
    const u32 end_bytes[2] = {from->anchor, from->caret};
    u32 run_count = 0, at = 0;
    b8 continues_line = false, was_space = true, is_done = false;
    while (!is_done && run_count < ACCESS_MAX_RUNS) {
        const accesskit_node_id id = hash_add(from->id, &run_count, sizeof(run_count)) | 1;
        const u32 start = at;
        u32 characters = 0, words = 0;
        b8 is_line_end = false;
        while (true) {
            for (u32 e = 0; e < 2; ++e) {
                if (end_bytes[e] >= at) ends[e] = (accesskit_text_position){id, characters};
            }
            is_done = at >= from->value_length;
            if (is_done || is_line_end || characters == ACCESS_RUN_CHARACTERS) break;
            const u8 lead = (u8)from->value[at];
            u32 size = lead < 0x80 ? 1 : lead < 0xE0 ? 2 : lead < 0xF0 ? 3 : 4;
            if (at + size > from->value_length) size = from->value_length - at;
            const b8 is_space = lead == ' ' || lead == '\n' || lead == '\t';
            if (was_space && !is_space) word_starts[words++] = (u8)characters;
            was_space = is_space;
            is_line_end = lead == '\n';
            lengths[characters++] = (u8)size;
            at += size;
        }
        if (is_line_end) is_done = false;  // the empty line after it is one too
        accesskit_node* run = accesskit_node_new(ACCESSKIT_ROLE_TEXT_RUN);
        accesskit_node_set_value_with_length(run, from->value_length ? from->value + start : "", at - start);
        accesskit_node_set_character_lengths(run, characters, lengths);
        accesskit_node_set_word_starts(run, words, word_starts);
        if (continues_line) accesskit_node_set_previous_on_line(run, state->run_ids[run_count - 1]);
        continues_line = !is_line_end && !is_done;
        if (continues_line && run_count + 1 < ACCESS_MAX_RUNS) {
            const u32 next = run_count + 1;
            accesskit_node_set_next_on_line(run, hash_add(from->id, &next, sizeof(next)) | 1);
        }
        accesskit_tree_update_push_node(update, id, run);
        state->run_ids[run_count++] = id;
    }
    accesskit_node_set_children(field, run_count, state->run_ids);
    if (from->has_caret) accesskit_node_set_text_selection(field, (accesskit_text_selection){.anchor = ends[0], .focus = ends[1]});
}

#ifndef YPLATFORM_WINDOWS
// AccessKit has no way yet to tell AT-SPI what a dropdown shows, or what is open. Descriptions are read out.
static void description_set(const UI_ACCESS_NODE* from, accesskit_node* node) {
    char text[512];
    const b8 is_dropdown = from->role == UI_ACCESS_COMBO_BOX;
    const char* state = is_dropdown || !(from->state & UI_ACCESS_CAN_EXPAND) ? "" : from->state & UI_ACCESS_EXPANDED ? text_get_or("ui.expanded", "expanded") : text_get_or("ui.collapsed", "collapsed");
    const i32 length = snprintf(text, sizeof(text), "%.*s%s%s%.*s", is_dropdown ? (i32)from->value_length : 0, from->value ? from->value : "", state,
                                from->description_length && (state[0] || (is_dropdown && from->value_length)) ? ", " : "", (i32)from->description_length, from->description ? from->description : "");
    if (length > 0 && length < (i32)sizeof(text)) accesskit_node_set_description_with_length(node, text, (size_t)length);
}
#else
static void description_set(const UI_ACCESS_NODE* from, accesskit_node* node) {
    if (from->description_length) accesskit_node_set_description_with_length(node, from->description, from->description_length);
}
#endif

static accesskit_node* node_make(ACCESS_STATE* state, const ACCESS_ENTRY* entry, accesskit_tree_update* update) {
    const UI_ACCESS_NODE* from = &entry->node;
    accesskit_node* node = accesskit_node_new(role_from(from));
    accesskit_node_set_bounds(node, (accesskit_rect){from->rect.x, from->rect.y, from->rect.x + from->rect.w, from->rect.y + from->rect.h});
    u32 count = 0;
    for (u32 c = entry->first_child; c; c = state->entries[c].next_sibling) state->child_ids[count++] = state->entries[c].node.id;
    if (count) accesskit_node_set_children(node, count, state->child_ids);
    if (from->name_length) {
        // A text's value is what it says.
        if (from->role == UI_ACCESS_TEXT) accesskit_node_set_value_with_length(node, from->name, from->name_length);
        else accesskit_node_set_label_with_length(node, from->name, from->name_length);
    }
    if (from->value_length) accesskit_node_set_value_with_length(node, from->value, from->value_length);
    description_set(from, node);
    if (is_text_field(from)) text_runs_push(state, from, node, update);

    const u32 flags = from->state;
    if (flags & UI_ACCESS_CAN_FOCUS) accesskit_node_add_action(node, ACCESSKIT_ACTION_FOCUS);
    if (flags & UI_ACCESS_CAN_PRESS) accesskit_node_add_action(node, ACCESSKIT_ACTION_CLICK);
    if (flags & UI_ACCESS_DISABLED) accesskit_node_set_disabled(node);
    if (flags & UI_ACCESS_READ_ONLY) accesskit_node_set_read_only(node);
    if (flags & UI_ACCESS_CAN_EXPAND) accesskit_node_set_expanded(node, (flags & UI_ACCESS_EXPANDED) != 0);
    if (flags & UI_ACCESS_CAN_SELECT) accesskit_node_set_selected(node, (flags & UI_ACCESS_SELECTED) != 0);
    if (flags & UI_ACCESS_CAN_CHECK) accesskit_node_set_toggled(node, flags & UI_ACCESS_CHECKED ? ACCESSKIT_TOGGLED_TRUE : ACCESSKIT_TOGGLED_FALSE);
    if (flags & UI_ACCESS_MODAL) accesskit_node_set_modal(node);
    if (flags & UI_ACCESS_HAS_MENU) accesskit_node_set_has_popup(node, ACCESSKIT_HAS_POPUP_MENU);
    if (from->role == UI_ACCESS_COMBO_BOX) accesskit_node_set_has_popup(node, ACCESSKIT_HAS_POPUP_LISTBOX);
    if (flags & (UI_ACCESS_SORTED_UP | UI_ACCESS_SORTED_DOWN)) {
        accesskit_node_set_sort_direction(node, flags & UI_ACCESS_SORTED_UP ? ACCESSKIT_SORT_DIRECTION_ASCENDING : ACCESSKIT_SORT_DIRECTION_DESCENDING);
    }
    if (from->has_range) {
        accesskit_node_set_numeric_value(node, number_from(from->number));
        if (from->max > from->min) {
            accesskit_node_set_min_numeric_value(node, number_from(from->min));
            accesskit_node_set_max_numeric_value(node, number_from(from->max));
        }
        if (from->role != UI_ACCESS_PROGRESS) {
            accesskit_node_add_action(node, ACCESSKIT_ACTION_INCREMENT);
            accesskit_node_add_action(node, ACCESSKIT_ACTION_DECREMENT);
            accesskit_node_add_action(node, ACCESSKIT_ACTION_SET_VALUE);
        }
    }
    if (from->role == UI_ACCESS_TREE_ITEM && from->index) accesskit_node_set_level(node, from->index);
    if (from->role == UI_ACCESS_ROW && from->index) accesskit_node_set_row_index(node, from->index - 1);
    if (from->role == UI_ACCESS_TABLE) accesskit_node_set_row_count(node, from->count);
    if (from->role == UI_ACCESS_STATUS) accesskit_node_set_live(node, ACCESSKIT_LIVE_POLITE);
    if (from->role == UI_ACCESS_ALERT) accesskit_node_set_live(node, ACCESSKIT_LIVE_ASSERTIVE);
    return node;
}

// Called inside update_if_active, only if there is a reader.
static accesskit_tree_update* tree_update_make(void* user) {
    ACCESS_STATE* state = user;
    ACCESS_SENT *now = state->sent[state->sent_now], *before = state->sent[!state->sent_now];
    const u32 table_size = state->capacity * 2;
    const b8 everything = atomic_exchange(&state->is_restarted, false);
    accesskit_tree_update* update = accesskit_tree_update_with_capacity_and_focus(state->entry_count, state->focus_id);

    accesskit_node* root = accesskit_node_new(ACCESSKIT_ROLE_WINDOW);
    accesskit_node_set_label(root, state->title);
    accesskit_node_set_bounds(root, (accesskit_rect){0, 0, state->width, state->height});
    u32 count = 0;
    for (u32 c = state->entries[0].first_child; c; c = state->entries[c].next_sibling) state->child_ids[count++] = state->entries[c].node.id;
    if (count) accesskit_node_set_children(root, count, state->child_ids);
    accesskit_tree_update_push_node(update, ACCESS_ROOT, root);
    if (everything) accesskit_tree_update_set_tree_info(update, accesskit_tree_info_new(ACCESS_ROOT));

    for (u32 i = 1; i < state->entry_count; ++i) {
        const ACCESS_ENTRY* entry = &state->entries[i];
        if (entry->node.id == ACCESS_ROOT) continue;
        ACCESS_SENT* sent = sent_find(now, table_size, entry->node.id);
        sent->hash = entry_hash(state, entry);
        const ACCESS_SENT* old = sent_find(before, table_size, entry->node.id);
        if (!everything && old->id && old->hash == sent->hash) continue;
        accesskit_tree_update_push_node(update, entry->node.id, node_make(state, entry, update));
    }
    return update;
}

void platform_access_end(void) {
    ACCESS_STATE* state = &access_state;
    if (!state->in_frame) return;
    state->in_frame = false;
#ifdef YPLATFORM_WINDOWS
    accesskit_windows_queued_events* events = accesskit_windows_adapter_update_if_active(state->adapter, tree_update_make, state);
    if (events) accesskit_windows_queued_events_raise(events);
#else
    accesskit_unix_adapter_update_if_active(state->adapter, tree_update_make, state);
#endif
}
//END Nodes of a frame

#ifdef YPLATFORM_WINDOWS
b8 platform_access_wm_getobject(u64 w_param, i64 l_param, i64* out_result) {
    if (!access_state.adapter) return false;
    accesskit_opt_lresult result = accesskit_windows_adapter_handle_wm_getobject(access_state.adapter, (WPARAM)w_param, (LPARAM)l_param, on_activation, 0);
    if (result.has_value) *out_result = (i64)result.value;
    return result.has_value;
}
#endif

#else

void platform_access_startup(void* window) { (void)window; }
void platform_access_shutdown(void) {}
b8 platform_access_is_active(void) { return false; }
b8 platform_access_needs_frame(void) { return false; }
b8 platform_access_action_next(PLATFORM_ACCESS_ACTION* out_action) { (void)out_action; return false; }
void platform_access_begin(const char* title, f32 width, f32 height, b8 window_has_focus) { (void)title; (void)width; (void)height; (void)window_has_focus; }
void platform_access_add(const UI_ACCESS_NODE* nodes, u32 count, u64 id_salt) { (void)nodes; (void)count; (void)id_salt; }
void platform_access_end(void) {}
#ifdef YPLATFORM_WINDOWS
b8 platform_access_wm_getobject(u64 w_param, i64 l_param, i64* out_result) { (void)w_param; (void)l_param; (void)out_result; return false; }
#endif

#endif
