#pragma once
// Undo and redo for anything: a journal of what was changed, up to a limit of memory. It knows nothing about what it
// takes back, so an app can use it for its own data. For entities there is scene/scene_undo.h, and both can be in one
// journal, so that Ctrl+Z goes through everything in the order in which it was done.
//
//     YUNDO* undo = yundo_create(0);
//
//     // A step type says how one kind of change is taken back. The easiest way: a step has the other value, and
//     // applying it exchanges the two. So it works for undo and for redo.
//     typedef struct VOLUME_STEP { f32* volume; f32 other; } VOLUME_STEP;
//     static E_YUNDO_RESULT volume_apply(YUNDO* undo, YUNDO_STEP* step, E_YUNDO_DIRECTION direction, void* user_data) {
//         VOLUME_STEP* change = step->data;
//         const f32 now = *change->volume;
//         *change->volume = change->other;
//         change->other = now;
//         return YUNDO_DONE;
//     }
//     u32 volume_type = yundo_type_register(undo, &(YUNDO_TYPE_DESC){.name = "volume", .apply = volume_apply});
//
//     // One undo takes back a whole group, whatever is in it. When a slider is dragged, the group begins with
//     // edit_started and ends with edit_committed (ui_types.h). With a key, only the first of all these values is kept:
//     yundo_group_begin(undo, "Volume");
//     ...
//     if (!yundo_has(undo, volume_type, key)) yundo_push(undo, volume_type, key, &(VOLUME_STEP){&volume, volume}, sizeof(VOLUME_STEP));
//     volume = slider_value;
//     ...
//     yundo_group_end(undo);  // Or yundo_group_cancel for Escape: everything is as before.
//
//     if (ctrl_z) yundo_undo(undo);
//     title_set(yundo_is_saved(undo) ? "Song" : "Song*");
//
// The oldest groups go when there are more bytes than allowed. A journal belongs to one thread at a time.

#include "defines.h"
#include "memory/allocator.h"

typedef struct YUNDO YUNDO;

typedef enum E_YUNDO_RESULT {
    /** @brief There was no memory. Everything has to be as before the call. */
    YUNDO_FAILED,
    YUNDO_DONE,
    /**
     * @brief There was nothing to do, such as because what the step is about is gone. If that is so for all of a group,
     * yundo_undo goes on with the next one, so that a person never presses Ctrl+Z without seeing something.
     */
    YUNDO_NOTHING,
} E_YUNDO_RESULT;

typedef enum E_YUNDO_DIRECTION {
    YUNDO_BACK,
    YUNDO_AGAIN,
    /**
     * @brief Back for yundo_group_cancel. The step is dropped afterwards, so what is needed to do it again doesn't have to be
     * kept. If that needs no memory then, cancelling can't fail.
     */
    YUNDO_CANCEL,
} E_YUNDO_DIRECTION;

typedef struct YUNDO_STEP {
    /** @brief Aligned to 16 bytes. `apply` can put another block here, made with yundo_allocate, and free the old one. */
    void* data;
    u64 size;
} YUNDO_STEP;

typedef struct YUNDO_TYPE_DESC {
    /** @brief For messages. Not copied. */
    const char* name;
    /** @brief Takes the change back, or does it again. It can't push steps. */
    E_YUNDO_RESULT (*apply)(YUNDO* undo, YUNDO_STEP* step, E_YUNDO_DIRECTION direction, void* user_data);
    /** @brief Optional: a step is forgotten. Frees what the data refers to, but not the data. */
    void (*drop)(YUNDO* undo, YUNDO_STEP* step, void* user_data);
    /**
     * @brief Optional: called before a group ends or is cancelled, and before one begins in it. To push steps for changes
     * that are only found by comparing. `is_last`: the outermost group ends.
     */
    void (*record)(YUNDO* undo, b8 is_last, void* user_data);
    /** @brief Optional: called once after all steps of a yundo_undo, yundo_redo or yundo_group_cancel. */
    void (*done)(YUNDO* undo, void* user_data);
    void* user_data;
} YUNDO_TYPE_DESC;

typedef struct YUNDO_CONFIG {
    /** @brief Zero: the engine's heap. It has to outlive the journal. */
    ALLOCATOR allocator;
    /** @brief For all steps together. 0: 64 MiB. */
    u64 max_bytes;
} YUNDO_CONFIG;

/** @brief `config` can be 0. Returns 0 if there is no memory. */
YAPI YUNDO* yundo_create(const YUNDO_CONFIG* config);
YAPI void yundo_destroy(YUNDO* undo);
/** @brief Forgets all steps. Whether everything is saved stays as it is. Not in a group. */
YAPI void yundo_clear(YUNDO* undo);

/** @brief Returns the type's number, or 0 if there are too many (32). */
YAPI u32 yundo_type_register(YUNDO* undo, const YUNDO_TYPE_DESC* desc);
/** @brief Forgets all steps of the type, and the type. */
YAPI void yundo_type_remove(YUNDO* undo, u32 type);

// ---- Changing things ----

/**
 * @brief Everything until yundo_group_end is undone at once. Groups can be in groups: then the outermost one counts, but
 * an inner one can be cancelled alone. A group without steps leaves nothing behind.
 * @param label What is done, for "Undo <label>" in a menu. Copied, up to 63 bytes. Can be 0.
 */
YAPI b8 yundo_group_begin(YUNDO* undo, const char* label);
/**
 * @brief The same, but goes on with the last group if it had the same `join_key` and nothing happened since: such as
 * moving something with the arrow keys, again and again. Cancelling it takes back the whole group.
 */
YAPI b8 yundo_group_begin_joined(YUNDO* undo, const char* label, u64 join_key);
YAPI void yundo_group_end(YUNDO* undo);
/**
 * @brief Ends the group and takes everything in it back. It can't be redone.
 * @returns False if that isn't possible: yundo_is_lost, or there is no memory. Then what is left of the group stays in the
 * journal, and yundo_undo can take it back later.
 */
YAPI b8 yundo_group_cancel(YUNDO* undo);
YAPI b8 yundo_is_in_group(const YUNDO* undo);

/**
 * @brief Adds a step, before or after making its change. What was undone can't be redone anymore. Without a group, it is
 * one of its own.
 * @param key For yundo_has. 0: none.
 * @param data Copied. 0: zeros, to fill in what is returned.
 * @returns The step's data, valid until the next call. 0 if there is no memory: then better don't make the change. Also 0
 * if yundo_is_lost.
 */
YAPI void* yundo_push(YUNDO* undo, u32 type, u64 key, const void* data, u64 size);
/** @brief Whether the innermost group has a step with this key already, so that what was there before it is known. */
YAPI b8 yundo_has(const YUNDO* undo, u32 type, u64 key);
/** @brief Forgets the last step of the running group: its change couldn't be made. */
YAPI void yundo_pop(YUNDO* undo);
/**
 * @brief Whether the running group is larger than the limit. It can't be undone then, and nothing before it, so all of
 * that was forgotten. The changes can be made nevertheless.
 */
YAPI b8 yundo_is_lost(const YUNDO* undo);
/** @brief Forgets everything, because something was changed that can't be taken back. In a group, also what still comes in it. */
YAPI void yundo_lose(YUNDO* undo);
/**
 * @brief Adds a step to the last group that isn't undone, for changes that aren't a person's: what a program had to change
 * because of that group, such as when saving. It doesn't count as a change, and later groups can still be redone. If there
 * is no such group, the step is dropped.
 * @returns False if there is no memory. Then the caller keeps what the data refers to.
 */
YAPI b8 yundo_attach(YUNDO* undo, u32 type, const void* data, u64 size);

// ---- Undo and redo ----

/** @brief Takes back the last group. False if there is none, one is running, or there is no memory (with an error in the log). */
YAPI b8 yundo_undo(YUNDO* undo);
YAPI b8 yundo_redo(YUNDO* undo);
/** @brief What yundo_undo would take back. "" if it has no label, 0 if there is nothing. */
YAPI const char* yundo_undo_label(const YUNDO* undo);
YAPI const char* yundo_redo_label(const YUNDO* undo);

/** @brief Everything was saved just now. A new journal starts like this. */
YAPI void yundo_saved_set(YUNDO* undo);
/** @brief Whether everything is as it was saved, also after undoing or redoing back to that. */
YAPI b8 yundo_is_saved(const YUNDO* undo);

/** @brief How much of the limit is in use. */
YAPI u64 yundo_bytes(const YUNDO* undo);

// For step types: memory for YUNDO_STEP.data. Zeros, aligned to 16 bytes. 0 if there is none.
YAPI void* yundo_allocate(YUNDO* undo, u64 size);
YAPI void yundo_free(YUNDO* undo, void* block, u64 size);
