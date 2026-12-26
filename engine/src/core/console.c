#include "console.h"
#include "ymemory.h"
#include "asserts.h"

#include "core/ystring.h"
#include "core/ymutex.h"
#include "data_structures/darray.h"
#include "core/ythread.h"

// Lines written off the console's thread wait here; fixed storage, so queueing never allocates.
#define CONSOLE_PENDING_LINES 64
#define CONSOLE_PENDING_LINE_SIZE 512

typedef struct CONSOLE_PENDING_LINE {
    E_LOG_LEVEL level;
    char text[CONSOLE_PENDING_LINE_SIZE];
} CONSOLE_PENDING_LINE;

typedef struct CONSOLE_CONSUMER {
    PFN_console_consumer_write callback;
    void* instance;
} CONSOLE_CONSUMER;

typedef struct CONSOLE_COMMAND {
    const char* name;
    u8 arg_count;
    PFN_console_command func;
} CONSOLE_COMMAND;

typedef struct CONSOLE_STATE {
    u8 consumer_count;
    CONSOLE_CONSUMER* consumers;

    // darray of registered commands.
    CONSOLE_COMMAND* registered_commands;

    // Consumers aren't thread-safe (the debug console appends to a darray), so they only run
    // on this thread; other threads queue their lines.
    u64 owner_thread_id;
    YMUTEX pending_mutex;
    CONSOLE_PENDING_LINE pending[CONSOLE_PENDING_LINES];
    u32 pending_first;
    u32 pending_count;
    u32 pending_dropped;
} CONSOLE_STATE;

const u32 MAX_CONSUMER_COUNT = 10;

static CONSOLE_STATE* state_ptr;

b8 console_init(u64* memory_requirement, void* memory, void* config) {
    *memory_requirement = sizeof(CONSOLE_STATE) + (sizeof(CONSOLE_CONSUMER) * MAX_CONSUMER_COUNT);

    if (!memory) {
        return true;
    }

    yzero_memory(memory, *memory_requirement);
    state_ptr = memory;
    state_ptr->consumers = (CONSOLE_CONSUMER*)((u64)memory + sizeof(CONSOLE_STATE));

    state_ptr->registered_commands = darray_create(CONSOLE_COMMAND);
    state_ptr->owner_thread_id = platform_current_thread_id();
    if (!ymutex_create(&state_ptr->pending_mutex)) {
        return false;
    }

    return true;
}

void console_shutdown(void* state) {
    if (state_ptr) {
        u32 command_count = darray_length(state_ptr->registered_commands);
        for (u32 i = 0; i < command_count; ++i) string_free((char*)state_ptr->registered_commands[i].name);
        darray_destroy(state_ptr->registered_commands);
        ymutex_destroy(&state_ptr->pending_mutex);

        yzero_memory(state, sizeof(CONSOLE_STATE) + (sizeof(CONSOLE_CONSUMER) * MAX_CONSUMER_COUNT));
    }

    state_ptr = 0;
}

void console_consumer_register(void* inst, PFN_console_consumer_write callback, u8* out_consumer_id) {
    if (state_ptr) {
        YASSERT_MSG(state_ptr->consumer_count + 1 < MAX_CONSUMER_COUNT, "Max console consumers reached.");

        CONSOLE_CONSUMER* consumer = &state_ptr->consumers[state_ptr->consumer_count];
        consumer->instance = inst;
        consumer->callback = callback;
        *out_consumer_id = state_ptr->consumer_count;
        state_ptr->consumer_count++;
    }
}

void console_consumer_update(u8 consumer_id, void* inst, PFN_console_consumer_write callback) {
    if (state_ptr) {
        YASSERT_MSG(consumer_id < state_ptr->consumer_count, "Consumer id is invalid.");

        CONSOLE_CONSUMER* consumer = &state_ptr->consumers[consumer_id];
        consumer->instance = inst;
        consumer->callback = callback;
    }
}

static void consumers_notify(E_LOG_LEVEL level, const char* message) {
    for (u8 i = 0; i < state_ptr->consumer_count; ++i) {
        CONSOLE_CONSUMER* consumer = &state_ptr->consumers[i];
        if (consumer->callback) {
            consumer->callback(consumer->instance, level, message);
        }
    }
}

// Copies the line; never allocates.
static void pending_push(E_LOG_LEVEL level, const char* message) {
    if (!ymutex_lock(&state_ptr->pending_mutex)) return;
    if (state_ptr->pending_count == CONSOLE_PENDING_LINES) {
        state_ptr->pending_dropped++;
    } else {
        CONSOLE_PENDING_LINE* line = &state_ptr->pending[(state_ptr->pending_first + state_ptr->pending_count) % CONSOLE_PENDING_LINES];
        line->level = level;
        u32 i = 0;
        for (; message[i] && i < CONSOLE_PENDING_LINE_SIZE - 1; ++i) line->text[i] = message[i];
        line->text[i] = 0;
        state_ptr->pending_count++;
    }
    ymutex_unlock(&state_ptr->pending_mutex);
}

void console_flush_pending(void) {
    if (!state_ptr || platform_current_thread_id() != state_ptr->owner_thread_id) return;
    while (true) {
        // One line at a time, delivered outside the lock: a consumer may log too.
        CONSOLE_PENDING_LINE line;
        u32 dropped = 0;
        if (!ymutex_lock(&state_ptr->pending_mutex)) return;
        b8 have_line = state_ptr->pending_count > 0;
        if (have_line) {
            line = state_ptr->pending[state_ptr->pending_first];
            state_ptr->pending_first = (state_ptr->pending_first + 1) % CONSOLE_PENDING_LINES;
            state_ptr->pending_count--;
        } else {
            dropped = state_ptr->pending_dropped;
            state_ptr->pending_dropped = 0;
        }
        ymutex_unlock(&state_ptr->pending_mutex);
        if (!have_line) {
            if (dropped) {
                char note[96];
                string_format(note, "[WARN]:  %u console lines from other threads were dropped.\n", dropped);
                consumers_notify(LOG_LEVEL_WARNING, note);
            }
            return;
        }
        consumers_notify(line.level, line.text);
    }
}

void console_write_line(E_LOG_LEVEL level, const char* message) {
    if (!state_ptr) return;
    // Another thread: deliver later.
    if (platform_current_thread_id() != state_ptr->owner_thread_id) {
        pending_push(level, message);
        return;
    }
    console_flush_pending();  // keep the order lines were written in
    consumers_notify(level, message);
}

b8 console_command_register(const char* command, u8 arg_count, PFN_console_command func) {
    YASSERT_MSG(state_ptr && command, "console_command_register requires state and valid command");

    // Make sure it doesn't already exist.
    u32 command_count = darray_length(state_ptr->registered_commands);
    for (u32 i = 0; i < command_count; ++i) {
        if (strings_equali(state_ptr->registered_commands[i].name, command)) {
            PRINT_ERROR("Command already registered: %s", command);
            return false;
        }
    }

    CONSOLE_COMMAND new_command = {0};
    new_command.arg_count = arg_count;
    new_command.func = func;
    new_command.name = string_duplicate(command);
    darray_push(state_ptr->registered_commands, new_command);

    return true;
}

b8 console_command_unregister(const char* command) {
    YASSERT_MSG(state_ptr && command, "console_update_command requires state and valid command");

    // Make sure it doesn't already exist.
    u32 command_count = darray_length(state_ptr->registered_commands);
    for (u32 i = 0; i < command_count; ++i) {
        if (strings_equali(state_ptr->registered_commands[i].name, command)) {
            // Command found, remove it.
            CONSOLE_COMMAND popped_command;
            darray_pop_at(state_ptr->registered_commands, i, &popped_command);
            string_free((char*)popped_command.name);
            return true;
        }
    }

    return false;
}

b8 console_command_execute(const char* command) {
    if (!command) {
        return false;
    }
    char** parts = darray_create(char*);
    // TODO: If strings are ever used as arguments, this will split improperly.
    u32 part_count = string_split(command, ' ', &parts, true, false);
    if (part_count < 1) {
        string_cleanup_split_array(parts);
        darray_destroy(parts);
        return false;
    }

    // Write the line back out to the console for reference.
    char temp[512] = {0};
    string_format(temp, "-->%s", command);
    console_write_line(LOG_LEVEL_INFO, temp);

    // Yep, strings are slow. But it's a console. It doesn't need to be lightning fast...
    b8 has_error = false;
    b8 command_found = false;
    u32 command_count = darray_length(state_ptr->registered_commands);
    // Look through registered commands for a match.
    for (u32 i = 0; i < command_count; ++i) {
        CONSOLE_COMMAND* cmd = &state_ptr->registered_commands[i];
        if (strings_equali(cmd->name, parts[0])) {
            command_found = true;
            u8 arg_count = part_count - 1;
            // Provided argument count must match expected number of arguments for the command.
            if (state_ptr->registered_commands[i].arg_count != arg_count) {
                PRINT_ERROR("The console command '%s' requires %u arguments but %u were provided.", cmd->name, cmd->arg_count, arg_count);
                has_error = true;
            } else {
                // Execute it, passing along arguments if needed.
                CONSOLE_COMMAND_CONTEXT context = {0};
                context.argument_count = cmd->arg_count;
                if (context.argument_count > 0) {
                    context.arguments = yallocate_aligned(sizeof(CONSOLE_COMMAND_ARGUMENT) * cmd->arg_count, 8, MEMORY_TAG_ARRAY);
                    for (u8 j = 0; j < cmd->arg_count; ++j) {
                        context.arguments[j].value = parts[j + 1];
                    }
                }

                cmd->func(context);

                if (context.arguments) {
                    yfree(context.arguments);
                }
            }
            break;
        }
    }

    if (!command_found) {
        PRINT_ERROR("The command '%s' does not exist.", parts[0]);
        has_error = true;
    }

    string_cleanup_split_array(parts);
    darray_destroy(parts);

    return !has_error;
}
