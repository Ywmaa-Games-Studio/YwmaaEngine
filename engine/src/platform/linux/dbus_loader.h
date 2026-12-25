#pragma once
// libdbus, loaded when a program first wants something from the desktop (platform_shell.h). Only the functions that
// shell_linux.c needs, declared by hand from the headers of 1.16, so none are needed to build. The interface hasn't changed
// since 1.0 (2006).

#include <dlfcn.h>

#include "defines.h"

typedef struct DBusConnection DBusConnection;
typedef struct DBusMessage DBusMessage;
typedef u32 dbus_bool_t;

typedef struct DBusError {
    const char* name;
    const char* message;
    unsigned int flags;
    void* padding;
} DBusError;

// Bigger than the library's own, which only it looks into.
typedef struct DBusMessageIter {
    void* opaque[16];
} DBusMessageIter;

enum { DBUS_MESSAGE_CALL = 1, DBUS_MESSAGE_RETURN = 2, DBUS_MESSAGE_ERROR = 3, DBUS_MESSAGE_SIGNAL = 4 };

#define DBUS_FUNCTIONS(X)                                                                                                     \
    X(void, error_init, (DBusError*))                                                                                         \
    X(void, error_free, (DBusError*))                                                                                         \
    X(DBusConnection*, connection_open_private, (const char* address, DBusError*))                                            \
    X(dbus_bool_t, bus_register, (DBusConnection*, DBusError*))                                                               \
    X(const char*, bus_get_unique_name, (DBusConnection*))                                                                    \
    X(void, bus_add_match, (DBusConnection*, const char* rule, DBusError*))                                                   \
    X(void, connection_set_exit_on_disconnect, (DBusConnection*, dbus_bool_t))                                                \
    X(void, connection_close, (DBusConnection*))                                                                              \
    X(void, connection_unref, (DBusConnection*))                                                                              \
    X(void, connection_flush, (DBusConnection*))                                                                              \
    X(dbus_bool_t, connection_get_unix_fd, (DBusConnection*, int*))                                                           \
    X(dbus_bool_t, connection_get_is_connected, (DBusConnection*))                                                            \
    X(dbus_bool_t, connection_has_messages_to_send, (DBusConnection*))                                                        \
    X(dbus_bool_t, connection_read_write, (DBusConnection*, int milliseconds))                                                \
    X(DBusMessage*, connection_pop_message, (DBusConnection*))                                                                \
    X(dbus_bool_t, connection_send, (DBusConnection*, DBusMessage*, u32* serial))                                             \
    X(DBusMessage*, message_new_method_call, (const char* name, const char* path, const char* interface, const char* method)) \
    X(DBusMessage*, message_new_method_return, (DBusMessage*))                                                                \
    X(DBusMessage*, message_new_error, (DBusMessage*, const char* name, const char* text))                                    \
    X(DBusMessage*, message_new_signal, (const char* path, const char* interface, const char* name))                          \
    X(void, message_unref, (DBusMessage*))                                                                                    \
    X(void, message_set_no_reply, (DBusMessage*, dbus_bool_t))                                                                \
    X(dbus_bool_t, message_get_no_reply, (DBusMessage*))                                                                      \
    X(int, message_get_type, (DBusMessage*))                                                                                  \
    X(u32, message_get_reply_serial, (DBusMessage*))                                                                          \
    X(const char*, message_get_path, (DBusMessage*))                                                                          \
    X(const char*, message_get_interface, (DBusMessage*))                                                                     \
    X(const char*, message_get_member, (DBusMessage*))                                                                        \
    X(const char*, message_get_sender, (DBusMessage*))                                                                        \
    X(const char*, message_get_error_name, (DBusMessage*))                                                                    \
    X(dbus_bool_t, message_has_signature, (DBusMessage*, const char*))                                                        \
    X(dbus_bool_t, message_iter_init, (DBusMessage*, DBusMessageIter*))                                                       \
    X(void, message_iter_init_append, (DBusMessage*, DBusMessageIter*))                                                       \
    X(dbus_bool_t, message_iter_next, (DBusMessageIter*))                                                                     \
    X(int, message_iter_get_arg_type, (DBusMessageIter*))                                                                     \
    X(void, message_iter_recurse, (DBusMessageIter*, DBusMessageIter* inside))                                                \
    X(void, message_iter_get_basic, (DBusMessageIter*, void* value))                                                          \
    X(dbus_bool_t, message_iter_append_basic, (DBusMessageIter*, int type, const void* value))                                \
    X(dbus_bool_t, message_iter_append_fixed_array, (DBusMessageIter*, int type, const void* values, int count))              \
    X(dbus_bool_t, message_iter_open_container, (DBusMessageIter*, int type, const char* contents, DBusMessageIter* inside))  \
    X(dbus_bool_t, message_iter_close_container, (DBusMessageIter*, DBusMessageIter* inside))

typedef struct DBUS_LOADER {
    void* library;
#define X(result, name, arguments) result (*name) arguments;
    DBUS_FUNCTIONS(X)
#undef X
} DBUS_LOADER;

// Returns false (and leaves the loader empty) if the library or a function is missing. It is never unloaded.
static inline b8 dbus_loader_load(DBUS_LOADER* dbus) {
    void* library = dlopen("libdbus-1.so.3", RTLD_NOW | RTLD_LOCAL);
    b8 is_complete = library != 0;
#define X(result, name, arguments) \
    if (is_complete) is_complete = (*(void**)&dbus->name = dlsym(library, "dbus_" #name)) != 0;
    DBUS_FUNCTIONS(X)
#undef X
    if (is_complete) {
        dbus->library = library;
        return true;
    }
    if (library) dlclose(library);
    *dbus = (DBUS_LOADER){0};
    return false;
}
