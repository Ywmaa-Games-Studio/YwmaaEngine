#include "freelist.h"

#include "core/ymemory.h"
#include "core/logger.h"

typedef struct FREELIST_NODE {
    u64 offset;
    u64 size;
    struct FREELIST_NODE* next;
} FREELIST_NODE;

typedef struct INTERNAL_STATE {
    u64 total_size;
    u64 max_entries;
    FREELIST_NODE* head;
    FREELIST_NODE* nodes;
    FREELIST_NODE* unused;  // nodes that were returned
    u64 touched_count;      // nodes from here on were never used
} INTERNAL_STATE;

// Every hole needs a node. More than one per 192 bytes is unlikely, and more than this many as well.
#define MAX_ENTRIES 65536

static FREELIST_NODE* get_node(INTERNAL_STATE* state);
static void return_node(INTERNAL_STATE* state, FREELIST_NODE* node);

static u64 entries_for(u64 total_size) {
    u64 max_entries = total_size / 192;
    // Always at least a decent amount.
    if (max_entries < 20) return 20;
    return max_entries > MAX_ENTRIES ? MAX_ENTRIES : max_entries;
}

void freelist_create(u64 total_size, u64* memory_requirement, void* memory, FREELIST* out_list) {
    // Enough space to hold state, plus array for all nodes.
    u64 max_entries = entries_for(total_size);

    *memory_requirement = sizeof(INTERNAL_STATE) + (sizeof(FREELIST_NODE) * max_entries);
    if (!memory) {
        return;
    }

    out_list->memory = memory;

    // The block's layout is head* first, then array of available nodes.
    yzero_memory(out_list->memory, *memory_requirement);
    INTERNAL_STATE* state = out_list->memory;
    state->nodes = (void*)(out_list->memory + sizeof(INTERNAL_STATE));
    state->max_entries = max_entries;
    state->total_size = total_size;

    state->head = get_node(state);
    state->head->offset = 0;
    state->head->size = total_size;
    state->head->next = 0;
}

void freelist_destroy(FREELIST* list) {
    if (list && list->memory) {
        // Just zero out the memory before giving it back.
        INTERNAL_STATE* state = list->memory;
        yzero_memory(list->memory, sizeof(INTERNAL_STATE) + sizeof(FREELIST_NODE) * state->max_entries);
        list->memory = 0;
    }
}

b8 freelist_allocate_block(FREELIST* list, u64 size, u64* out_offset) {
    if (!list || !out_offset || !list->memory) {
        return false;
    }
    INTERNAL_STATE* state = list->memory;
    FREELIST_NODE* node = state->head;
    FREELIST_NODE* previous = 0;
    while (node) {
        if (node->size == size) {
            // Exact match. Just return the node.
            *out_offset = node->offset;
            FREELIST_NODE* node_to_return = 0;
            if (previous) {
                previous->next = node->next;
                node_to_return = node;
            } else {
                // This node is the head of the list. Reassign the head
                // and return the previous head node.
                node_to_return = state->head;
                state->head = node->next;
            }
            return_node(state, node_to_return);
            return true;
        } else if (node->size > size) {
            // Node is larger. Deduct the memory from it and move the offset
            // by that amount.
            *out_offset = node->offset;
            node->size -= size;
            node->offset += size;
            return true;
        }

        previous = node;
        node = node->next;
    }

    u64 free_space = freelist_free_space(list);
    PRINT_WARNING("freelist_find_block, no block with enough free space found (requested: %lluB, available: %lluB).", size, free_space);
    return false;
}

static b8 out_of_nodes(u64 size) {
    PRINT_ERROR("freelist_free_block: too many holes, %llu bytes are lost.", size);
    return false;
}

b8 freelist_free_block(FREELIST* list, u64 size, u64 offset) {
    if (!list || !list->memory || !size) {
        return false;
    }
    INTERNAL_STATE* state = list->memory;
    FREELIST_NODE* node = state->head;
    FREELIST_NODE* previous = 0;
    if (!node) {
        // Check for the case where the entire thing is allocated.
        // In this case a new node is needed at the head.
        FREELIST_NODE* new_node = get_node(state);
        if (!new_node) return out_of_nodes(size);
        new_node->offset = offset;
        new_node->size = size;
        new_node->next = 0;
        state->head = new_node;
        return true;
    } else {
        while (node) {
            if (node->offset + node->size == offset) {
                // Can be appended to the right of this node.
                node->size += size;

                // Check if this then connects the range between this and the next
                // node, and if so, combine them and return the second node..
                if (node->next && node->next->offset == node->offset + node->size) {
                    node->size += node->next->size;
                    FREELIST_NODE* next = node->next;
                    node->next = node->next->next;
                    return_node(state, next);
                }
                return true;
            } else if (node->offset == offset) {
                // If there is an exact match, this means the exact block of memory
                // that is already free is being freed again.
                PRINT_ERROR("Attempting to free already-freed block of memory at offset %llu", node->offset);
                return false;
            } else if (node->offset > offset) {
                // Iterated beyond the space to be freed.
                if (offset + size == node->offset) {
                    // It ends where this one starts. Touching the one before was looked at already.
                    node->offset = offset;
                    node->size += size;
                    return true;
                }
                FREELIST_NODE* new_node = get_node(state);
                if (!new_node) return out_of_nodes(size);
                new_node->offset = offset;
                new_node->size = size;
                new_node->next = node;
                if (previous) previous->next = new_node;
                else state->head = new_node;
                return true;
            }

            // If on the last node and the last node's offset + size < the free offset,
            // a new node is required.
            if (!node->next && node->offset + node->size < offset) {
                FREELIST_NODE* new_node = get_node(state);
                if (!new_node) return out_of_nodes(size);
                new_node->offset = offset;
                new_node->size = size;
                new_node->next = 0;
                node->next = new_node;

                return true;
            }

            previous = node;
            node = node->next;
        }
    }

    PRINT_WARNING("Unable to find block to be freed. Corruption possible?");
    return false;
}

b8 freelist_resize(FREELIST* list, u64* memory_requirement, void* new_memory, u64 new_size, void** out_old_memory) {
    if (!list || !memory_requirement || ((INTERNAL_STATE*)list->memory)->total_size > new_size) {
        return false;
    }

    // Enough space to hold state, plus array for all nodes.
    u64 max_entries = entries_for(new_size);

    *memory_requirement = sizeof(INTERNAL_STATE) + (sizeof(FREELIST_NODE) * max_entries);
    if (!new_memory) {
        return true;
    }

    // Assign the old memory pointer so it can be freed.
    *out_old_memory = list->memory;

    // Copy over the old state to the new.
    INTERNAL_STATE* old_state = (INTERNAL_STATE*)list->memory;
    u64 size_diff = new_size - old_state->total_size;

    // Setup the new memory
    list->memory = new_memory;

    // The block's layout is head* first, then array of available nodes.
    yzero_memory(list->memory, *memory_requirement);

    // Setup the new state.
    INTERNAL_STATE* state = (INTERNAL_STATE*)list->memory;
    state->nodes = (void*)(list->memory + sizeof(INTERNAL_STATE));
    state->max_entries = max_entries;
    state->total_size = new_size;

    // Copy the holes, and add what is new to the last one if that reaches the old end. The new list has at least as
    // many nodes, but a full one may not have one more for the end.
    FREELIST_NODE* last = 0;
    for (FREELIST_NODE* old_node = old_state->head; old_node; old_node = old_node->next) {
        FREELIST_NODE* new_node = get_node(state);
        new_node->offset = old_node->offset;
        new_node->size = old_node->size;
        if (last) last->next = new_node;
        else state->head = new_node;
        last = new_node;
    }
    if (last && last->offset + last->size == old_state->total_size) {
        last->size += size_diff;
        return true;
    }
    FREELIST_NODE* end = get_node(state);
    if (!end) {
        PRINT_ERROR("freelist_resize: too many holes, the new %llu bytes can't be used.", size_diff);
        return true;
    }
    end->offset = old_state->total_size;
    end->size = size_diff;
    if (last) last->next = end;
    else state->head = end;
    return true;
}


void freelist_clear(FREELIST* list) {
    if (!list || !list->memory) {
        return;
    }

    INTERNAL_STATE* state = list->memory;
    // One hole that is everything.
    state->unused = 0;
    state->touched_count = 0;
    state->head = get_node(state);
    state->head->offset = 0;
    state->head->size = state->total_size;
}

u64 freelist_free_space(FREELIST* list) {
    if (!list || !list->memory) {
        return 0;
    }

    u64 running_total = 0;
    INTERNAL_STATE* state = list->memory;
    FREELIST_NODE* node = state->head;
    while (node) {
        running_total += node->size;
        node = node->next;
    }

    return running_total;
}

static FREELIST_NODE* get_node(INTERNAL_STATE* state) {
    FREELIST_NODE* node = state->unused;
    if (node) state->unused = node->next;
    else if (state->touched_count < state->max_entries) node = &state->nodes[state->touched_count++];
    else return 0;
    *node = (FREELIST_NODE){0};
    return node;
}

static void return_node(INTERNAL_STATE* state, FREELIST_NODE* node) {
    node->next = state->unused;
    state->unused = node;
}

u64 freelist_largest_free_block(FREELIST* list) {
    u64 largest = 0;
    if (!list || !list->memory) return 0;
    for (FREELIST_NODE* node = ((INTERNAL_STATE*)list->memory)->head; node; node = node->next) largest = YMAX(largest, node->size);
    return largest;
}
