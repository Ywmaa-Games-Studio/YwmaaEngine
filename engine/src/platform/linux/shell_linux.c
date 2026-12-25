/**
 * @file shell_linux.c
 * @brief platform_shell.h on Linux: the desktop portal shows file dialogs, the notification service notifications, and a
 * StatusNotifierWatcher (part of most panels) the tray, all over D-Bus. The portal also knows the user's theme.
 *
 * A thread does all of it, so a service that is slow or hangs never stops a frame. It starts with the first request. The main
 * thread and it only share the two lists in LINK. D-Bus calls are answered in any order, so CALL remembers what was asked.
 */
#include "defines.h"

#if defined(YPLATFORM_LINUX) && !defined(YPLATFORM_ANDROID)

#include "core/logger.h"
#include "dbus_loader.h"
#include "platform/platform_file_drop.h"
#include "platform/platform_shell.h"
#include "window_portal_name.h"

#include <poll.h>
#include <pthread.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/eventfd.h>
#include <time.h>
#include <unistd.h>

#define BUS "org.freedesktop.DBus"
#define PORTAL "org.freedesktop.portal.Desktop"
#define PORTAL_PATH "/org/freedesktop/portal/desktop"
#define PORTAL_REQUEST "org.freedesktop.portal.Request"
#define PORTAL_SETTINGS "org.freedesktop.portal.Settings"
#define NOTIFICATIONS "org.freedesktop.Notifications"
#define NOTIFICATIONS_PATH "/org/freedesktop/Notifications"
#define WATCHER "org.kde.StatusNotifierWatcher"
#define ITEM "org.kde.StatusNotifierItem"
#define ITEM_PATH "/StatusNotifierItem"
#define MENU "com.canonical.dbusmenu"
#define MENU_PATH "/Menu"
#define PROPERTIES "org.freedesktop.DBus.Properties"

#define CALL_SECONDS 30.0  // a portal may first have to start
#define DIALOGS_MAX 16
#define NOTES_MAX 32
#define CALLS_MAX 64

//START Between the threads
typedef enum E_COMMAND {
    COMMAND_DIALOG_OPEN,
    COMMAND_DIALOG_CANCEL,
    COMMAND_NOTE_SHOW,
    COMMAND_NOTE_REMOVE,
    COMMAND_TRAY_SET,
    COMMAND_TRAY_REMOVE,
    COMMAND_APPEARANCE_WATCH
} E_COMMAND;

typedef struct COMMAND {
    struct COMMAND* next;
    E_COMMAND kind;
    u32 id;
    const PLATFORM_FILE_DIALOG_CONFIG* dialog;
    PLATFORM_TRAY_CONFIG* tray;
    const char* text;  // of a notification, right after the title
    char title[];      // of a notification, or the name of a dialog's window
} COMMAND;

typedef enum E_ANSWER { ANSWER_DIALOG, ANSWER_DIALOG_UNAVAILABLE, ANSWER_NOTE, ANSWER_TRAY, ANSWER_SUPPORT, ANSWER_APPEARANCE } E_ANSWER;

typedef struct ANSWER {
    struct ANSWER* next;
    E_ANSWER kind;
    u32 id;
    u32 value;
    u32 count;
    char paths[];
} ANSWER;

typedef struct LINK {
    pthread_mutex_t mutex;
    pthread_cond_t is_done_condition;
    int wake;  // an eventfd
    COMMAND *commands, **commands_end;
    ANSWER *answers, **answers_end;
    E_PLATFORM_SHELL_SUPPORT support[PLATFORM_SHELL_FEATURE_COUNT];
    PLATFORM_APPEARANCE appearance;
    b8 is_appearance_asked;  // only the main thread's
    b8 stops, is_done;
    char name[128];
} LINK;
//END Between the threads

//START What the thread keeps
typedef enum E_CALL { CALL_NAMES, CALL_ACTIVATABLE_NAMES, CALL_FILE_CHOOSER, CALL_CAPABILITIES, CALL_NOTIFY, CALL_SETTINGS } E_CALL;

typedef struct CALL {
    u32 serial;  // 0: free
    E_CALL kind;
    u32 id;
    f64 deadline;
} CALL;

typedef struct DIALOG {
    u32 id;  // 0: free
    char path[256];  // of the portal's request
} DIALOG;

typedef struct NOTE {
    u32 id;         // 0: free
    u32 server_id;  // 0: not shown yet
    COMMAND* next;  // what to show
    b8 is_called;   // the service hasn't said its id yet
    b8 is_removed;  // as soon as it has
} NOTE;

// Desktops say it in different places. -1: this one doesn't.
typedef enum E_SETTING { SETTING_COLORS, SETTING_REDUCED_MOTION, SETTING_GNOME_ANIMATIONS, SETTING_KDE_DURATION, SETTING_COUNT } E_SETTING;

typedef struct SHELL {
    LINK* link;
    DBUS_LOADER dbus;
    DBusConnection* connection;
    CALL calls[CALLS_MAX];
    DIALOG dialogs[DIALOGS_MAX];
    NOTE notes[NOTES_MAX];
    // Whether they can be used: they are there, or the bus starts them when they are needed.
    b8 has_portal, has_notifications, has_watcher;
    b8 starts_portal, starts_notifications;
    b8 are_capabilities_asked, are_capabilities_known, has_markup;
    PLATFORM_TRAY_CONFIG* tray;
    b8 is_tray_named;  // on the bus
    b8 watches_appearance;
    f64 settings[SETTING_COUNT];
    u32 menu_revision;
    char item_name[64];
} SHELL;
//END What the thread keeps

static f64 seconds_now(void) {
    struct timespec now;
    clock_gettime(CLOCK_MONOTONIC, &now);
    return (f64)now.tv_sec + (f64)now.tv_nsec * 1e-9;
}

//START Answers
static void answer_send(LINK* link, E_ANSWER kind, u32 id, u32 value, const char* paths, u32 length, u32 count) {
    ANSWER* answer = malloc(sizeof(ANSWER) + length);
    if (!answer) return;
    *answer = (ANSWER){.kind = kind, .id = id, .value = value, .count = count};
    if (length) memcpy(answer->paths, paths, length);
    pthread_mutex_lock(&link->mutex);
    *link->answers_end = answer;
    link->answers_end = &answer->next;
    pthread_mutex_unlock(&link->mutex);
}

static void support_send(SHELL* shell) {
    const E_PLATFORM_SHELL_SUPPORT now[PLATFORM_SHELL_FEATURE_COUNT] = {
        [PLATFORM_SHELL_FILE_DIALOG] = shell->has_portal ? PLATFORM_SHELL_SUPPORTED : PLATFORM_SHELL_UNSUPPORTED,
        [PLATFORM_SHELL_NOTIFICATION] = shell->has_notifications ? PLATFORM_SHELL_SUPPORTED : PLATFORM_SHELL_UNSUPPORTED,
        [PLATFORM_SHELL_TRAY] = shell->has_watcher ? PLATFORM_SHELL_SUPPORTED : PLATFORM_SHELL_UNSUPPORTED,
    };
    pthread_mutex_lock(&shell->link->mutex);
    const b8 is_new = memcmp(now, shell->link->support, sizeof(now)) != 0;
    memcpy(shell->link->support, now, sizeof(now));
    pthread_mutex_unlock(&shell->link->mutex);
    if (is_new) answer_send(shell->link, ANSWER_SUPPORT, 0, 0, 0, 0, 0);
}

static void appearance_send(SHELL* shell) {
    const f64* settings = shell->settings;
    PLATFORM_APPEARANCE now = {0};
    // 0 is no preference, which GNOME also says for its light theme.
    if (settings[SETTING_COLORS] >= 0.0) now.colors = settings[SETTING_COLORS] == 1.0 ? PLATFORM_COLORS_DARK : PLATFORM_COLORS_LIGHT;
    if (settings[SETTING_REDUCED_MOTION] == 1.0 || settings[SETTING_GNOME_ANIMATIONS] == 0.0 || settings[SETTING_KDE_DURATION] == 0.0) {
        now.motion = PLATFORM_MOTION_REDUCED;
    } else if (settings[SETTING_REDUCED_MOTION] >= 0.0 || settings[SETTING_GNOME_ANIMATIONS] >= 0.0 || settings[SETTING_KDE_DURATION] >= 0.0) {
        now.motion = PLATFORM_MOTION_FULL;
    }
    pthread_mutex_lock(&shell->link->mutex);
    PLATFORM_APPEARANCE* last = &shell->link->appearance;
    const b8 is_new = last->is_checking || last->colors != now.colors || last->motion != now.motion;
    *last = now;
    pthread_mutex_unlock(&shell->link->mutex);
    if (is_new) answer_send(shell->link, ANSWER_APPEARANCE, 0, 0, 0, 0, 0);
}
//END Answers

//START Writing messages
static void put_text(SHELL* shell, DBusMessageIter* to, int type, const char* text) {
    shell->dbus.message_iter_append_basic(to, type, &text);
}

static void put_number(SHELL* shell, DBusMessageIter* to, int type, u32 number) {
    shell->dbus.message_iter_append_basic(to, type, &number);  // u, i and b are all 4 bytes
}

static void put_bytes(SHELL* shell, DBusMessageIter* to, const void* bytes, u32 count) {
    DBusMessageIter array;
    shell->dbus.message_iter_open_container(to, 'a', "y", &array);
    shell->dbus.message_iter_append_fixed_array(&array, 'y', &bytes, (int)count);
    shell->dbus.message_iter_close_container(to, &array);
}

// Opens {name: variant}. Close both again with entry_end.
static void entry_begin(SHELL* shell, DBusMessageIter* dictionary, const char* name, const char* contents, DBusMessageIter* entry, DBusMessageIter* variant) {
    shell->dbus.message_iter_open_container(dictionary, 'e', 0, entry);
    put_text(shell, entry, 's', name);
    shell->dbus.message_iter_open_container(entry, 'v', contents, variant);
}

static void entry_end(SHELL* shell, DBusMessageIter* dictionary, DBusMessageIter* entry, DBusMessageIter* variant) {
    shell->dbus.message_iter_close_container(entry, variant);
    shell->dbus.message_iter_close_container(dictionary, entry);
}

static void entry_text(SHELL* shell, DBusMessageIter* dictionary, const char* name, const char* text) {
    DBusMessageIter entry, variant;
    entry_begin(shell, dictionary, name, "s", &entry, &variant);
    put_text(shell, &variant, 's', text);
    entry_end(shell, dictionary, &entry, &variant);
}

static void entry_bool(SHELL* shell, DBusMessageIter* dictionary, const char* name, b8 value) {
    DBusMessageIter entry, variant;
    entry_begin(shell, dictionary, name, "b", &entry, &variant);
    put_number(shell, &variant, 'b', value ? 1 : 0);
    entry_end(shell, dictionary, &entry, &variant);
}

// Sends and frees it. The number that its answer will have.
static u32 message_send(SHELL* shell, DBusMessage* message) {
    if (!message) return 0;
    u32 serial = 0;
    if (!shell->dbus.connection_send(shell->connection, message, &serial)) serial = 0;
    shell->dbus.message_unref(message);
    return serial;
}

static b8 call_send(SHELL* shell, DBusMessage* message, E_CALL kind, u32 id) {
    CALL* call = 0;
    for (u32 i = 0; i < CALLS_MAX && !call; ++i) {
        if (!shell->calls[i].serial) call = &shell->calls[i];
    }
    if (!call) {
        if (message) shell->dbus.message_unref(message);
        return false;
    }
    const u32 serial = message_send(shell, message);
    if (serial) *call = (CALL){serial, kind, id, seconds_now() + CALL_SECONDS};
    return serial != 0;
}

static b8 call_is_open(const SHELL* shell, E_CALL kind) {
    for (u32 i = 0; i < CALLS_MAX; ++i) {
        if (shell->calls[i].serial && shell->calls[i].kind == kind) return true;
    }
    return false;
}

// Nobody waits for the answer.
static void order_send(SHELL* shell, DBusMessage* message) {
    if (message) shell->dbus.message_set_no_reply(message, 1);
    message_send(shell, message);
}
//END Writing messages

//START Reading messages
// 0 if there is no text next.
static const char* read_text(SHELL* shell, DBusMessageIter* from) {
    const int type = shell->dbus.message_iter_get_arg_type(from);
    if (type != 's' && type != 'o' && type != 'g') return 0;
    const char* text = 0;
    shell->dbus.message_iter_get_basic(from, &text);
    shell->dbus.message_iter_next(from);
    return text;
}

static u32 read_number(SHELL* shell, DBusMessageIter* from) {
    const int type = shell->dbus.message_iter_get_arg_type(from);
    u32 number = 0;
    if (type == 'u' || type == 'i' || type == 'b') shell->dbus.message_iter_get_basic(from, &number);
    shell->dbus.message_iter_next(from);
    return number;
}

static b8 is_text(const char* a, const char* b) {
    return a && b && strcmp(a, b) == 0;
}
//END Reading messages

//START File dialogs
static DIALOG* dialog_find(SHELL* shell, u32 id) {
    for (u32 i = 0; i < DIALOGS_MAX; ++i) {
        if (shell->dialogs[i].id == id) return &shell->dialogs[i];
    }
    return 0;
}

static void dialog_unavailable(SHELL* shell, u32 id) {
    DIALOG* dialog = id ? dialog_find(shell, id) : 0;
    if (dialog) *dialog = (DIALOG){0};
    answer_send(shell->link, ANSWER_DIALOG_UNAVAILABLE, id, 0, 0, 0, 0);
}

// "*.png" as "*.[pP][nN][gG]": portals tell upper and lower case apart.
static void glob_write(const char* pattern, u32 length, char* out, u32 size) {
    u32 at = 0;
    for (u32 i = 0; i < length && at + 5 < size; ++i) {
        const char c = pattern[i];
        const b8 is_lower = c >= 'a' && c <= 'z', is_upper = c >= 'A' && c <= 'Z';
        if (is_lower || is_upper) {
            out[at++] = '[';
            out[at++] = is_lower ? c : (char)(c + 32);
            out[at++] = is_lower ? (char)(c - 32) : c;
            out[at++] = ']';
        } else {
            out[at++] = c;
        }
    }
    out[at] = 0;
}

static void put_filters(SHELL* shell, DBusMessageIter* options, const PLATFORM_FILE_DIALOG_CONFIG* config) {
    DBUS_LOADER* dbus = &shell->dbus;
    DBusMessageIter entry, variant, filters;
    entry_begin(shell, options, "filters", "a(sa(us))", &entry, &variant);
    dbus->message_iter_open_container(&variant, 'a', "(sa(us))", &filters);
    for (u32 i = 0; i < config->filter_count; ++i) {
        DBusMessageIter filter, patterns;
        dbus->message_iter_open_container(&filters, 'r', 0, &filter);
        put_text(shell, &filter, 's', config->filters[i].name ? config->filters[i].name : "");
        dbus->message_iter_open_container(&filter, 'a', "(us)", &patterns);
        const char* at = config->filters[i].patterns ? config->filters[i].patterns : "*";
        while (*at) {
            const u32 length = (u32)strcspn(at, ";");
            char glob[256];
            glob_write(at, length, glob, sizeof(glob));
            if (length) {
                DBusMessageIter pattern;
                dbus->message_iter_open_container(&patterns, 'r', 0, &pattern);
                put_number(shell, &pattern, 'u', 0);  // a glob, not a MIME type
                put_text(shell, &pattern, 's', glob);
                dbus->message_iter_close_container(&patterns, &pattern);
            }
            at += length + (at[length] == ';');
        }
        dbus->message_iter_close_container(&filter, &patterns);
        dbus->message_iter_close_container(&filters, &filter);
    }
    dbus->message_iter_close_container(&variant, &filters);
    entry_end(shell, options, &entry, &variant);
}

static void dialog_open(SHELL* shell, const COMMAND* command) {
    DBUS_LOADER* dbus = &shell->dbus;
    const PLATFORM_FILE_DIALOG_CONFIG* config = command->dialog;
    DIALOG* dialog = dialog_find(shell, 0);
    if (!shell->has_portal || !dialog) {
        dialog_unavailable(shell, command->id);
        return;
    }
    // The request's path is known before the portal answers, so its signal can't be missed.
    char token[32], sender[128];
    snprintf(token, sizeof(token), "ywmaa%u", command->id);
    const char* unique = dbus->bus_get_unique_name(shell->connection);
    snprintf(sender, sizeof(sender), "%s", unique && unique[0] == ':' ? unique + 1 : "");
    for (char* c = sender; *c; ++c) {
        if (*c == '.') *c = '_';
    }
    dialog->id = command->id;
    snprintf(dialog->path, sizeof(dialog->path), PORTAL_PATH "/request/%s/%s", sender, token);

    DBusMessage* message = dbus->message_new_method_call(PORTAL, PORTAL_PATH, "org.freedesktop.portal.FileChooser", config->kind == PLATFORM_FILE_DIALOG_SAVE ? "SaveFile" : "OpenFile");
    if (message) {
        DBusMessageIter to, options, entry, variant;
        dbus->message_iter_init_append(message, &to);
        put_text(shell, &to, 's', command->title);
        put_text(shell, &to, 's', config->title ? config->title : "");
        dbus->message_iter_open_container(&to, 'a', "{sv}", &options);
        entry_text(shell, &options, "handle_token", token);
        entry_bool(shell, &options, "modal", true);
        if (config->kind == PLATFORM_FILE_DIALOG_FOLDER) entry_bool(shell, &options, "directory", true);
        if (config->is_multiple) entry_bool(shell, &options, "multiple", true);
        if (config->kind == PLATFORM_FILE_DIALOG_SAVE && config->file_name) entry_text(shell, &options, "current_name", config->file_name);
        if (config->folder) {
            entry_begin(shell, &options, "current_folder", "ay", &entry, &variant);
            put_bytes(shell, &variant, config->folder, (u32)strlen(config->folder) + 1);
            entry_end(shell, &options, &entry, &variant);
        }
        if (config->filter_count && config->kind != PLATFORM_FILE_DIALOG_FOLDER) put_filters(shell, &options, config);
        dbus->message_iter_close_container(&to, &options);
    }
    if (!call_send(shell, message, CALL_FILE_CHOOSER, command->id)) dialog_unavailable(shell, command->id);
}

static void dialog_close(SHELL* shell, DIALOG* dialog) {
    order_send(shell, shell->dbus.message_new_method_call(PORTAL, dialog->path, PORTAL_REQUEST, "Close"));
    *dialog = (DIALOG){0};
}

// (response, {"uris": as, ...}): 0 is chosen, 1 cancelled, 2 ended in another way.
static void on_response(SHELL* shell, DBusMessage* message) {
    DBUS_LOADER* dbus = &shell->dbus;
    DIALOG* dialog = 0;
    for (u32 i = 0; i < DIALOGS_MAX && !dialog; ++i) {
        if (shell->dialogs[i].id && is_text(shell->dialogs[i].path, dbus->message_get_path(message))) dialog = &shell->dialogs[i];
    }
    DBusMessageIter from;
    if (!dialog || !dbus->message_has_signature(message, "ua{sv}") || !dbus->message_iter_init(message, &from)) return;
    const u32 id = dialog->id;
    *dialog = (DIALOG){0};
    const u32 response = read_number(shell, &from);
    char* paths = 0;
    u32 length = 0, count = 0;
    DBusMessageIter results;
    dbus->message_iter_recurse(&from, &results);
    for (; response == 0 && dbus->message_iter_get_arg_type(&results) == 'e'; dbus->message_iter_next(&results)) {
        DBusMessageIter entry, variant, uris;
        dbus->message_iter_recurse(&results, &entry);
        if (!is_text(read_text(shell, &entry), "uris") || dbus->message_iter_get_arg_type(&entry) != 'v') continue;
        dbus->message_iter_recurse(&entry, &variant);
        if (dbus->message_iter_get_arg_type(&variant) != 'a') continue;
        dbus->message_iter_recurse(&variant, &uris);
        for (const char* uri; (uri = read_text(shell, &uris)) != 0;) {
            const u32 uri_length = (u32)strlen(uri);
            char* grown = realloc(paths, length + uri_length + 1);
            if (!grown) break;
            paths = grown;
            const u32 path_length = platform_file_uri_decode(uri, uri_length, paths + length);
            if (!path_length || memchr(paths + length, 0, path_length)) continue;
            paths[length + path_length] = 0;
            length += path_length + 1;
            count++;
        }
    }
    const E_PLATFORM_FILE_DIALOG_RESULT result = response == 0 && count ? PLATFORM_FILE_DIALOG_CHOSEN
                                                 : response <= 1        ? PLATFORM_FILE_DIALOG_CANCELLED
                                                                        : PLATFORM_FILE_DIALOG_FAILED;
    answer_send(shell->link, ANSWER_DIALOG, id, result, paths, length, count);
    free(paths);
}
//END File dialogs

//START Notifications
static NOTE* note_find(SHELL* shell, u32 id, u32 server_id) {
    for (u32 i = 0; i < NOTES_MAX; ++i) {
        NOTE* note = &shell->notes[i];
        if (server_id ? note->id && note->server_id == server_id : note->id == id) return note;
    }
    return 0;
}

static void note_free(NOTE* note) {
    free(note->next);
    *note = (NOTE){0};
}

static void note_failed(SHELL* shell, u32 id) {
    answer_send(shell->link, ANSWER_NOTE, id, PLATFORM_NOTIFICATION_FAILED, 0, 0, 0);
}

static void put_markup_text(SHELL* shell, DBusMessageIter* to, const char* text) {
    char* escaped = shell->has_markup ? malloc(strlen(text) * 5 + 1) : 0;
    if (escaped) {
        char* at = escaped;
        for (const char* c = text; *c; ++c) {
            const char* name = *c == '&' ? "&amp;" : *c == '<' ? "&lt;" : *c == '>' ? "&gt;" : 0;
            if (name) at = stpcpy(at, name);
            else *at++ = *c;
        }
        *at = 0;
    }
    put_text(shell, to, 's', escaped ? escaped : text);
    free(escaped);
}

static void note_send(SHELL* shell, NOTE* note) {
    DBUS_LOADER* dbus = &shell->dbus;
    DBusMessage* message = dbus->message_new_method_call(NOTIFICATIONS, NOTIFICATIONS_PATH, NOTIFICATIONS, "Notify");
    if (message) {
        DBusMessageIter to, actions, hints;
        dbus->message_iter_init_append(message, &to);
        put_text(shell, &to, 's', shell->link->name);
        put_number(shell, &to, 'u', note->server_id);
        put_text(shell, &to, 's', "");  // an icon's name
        put_text(shell, &to, 's', note->next->title);
        put_markup_text(shell, &to, note->next->text);
        dbus->message_iter_open_container(&to, 'a', "s", &actions);
        put_text(shell, &actions, 's', "default");  // a click on the notification itself
        put_text(shell, &actions, 's', "");
        dbus->message_iter_close_container(&to, &actions);
        dbus->message_iter_open_container(&to, 'a', "{sv}", &hints);
        dbus->message_iter_close_container(&to, &hints);
        put_number(shell, &to, 'i', (u32)-1);  // as long as the desktop likes
    }
    free(note->next);
    note->next = 0;
    note->is_called = call_send(shell, message, CALL_NOTIFY, note->id);
    if (!note->is_called) {
        note_failed(shell, note->id);
        note_free(note);
    }
}

static void notes_send(SHELL* shell) {
    if (!shell->are_capabilities_known) return;
    for (u32 i = 0; i < NOTES_MAX; ++i) {
        if (shell->notes[i].next && !shell->notes[i].is_called) note_send(shell, &shell->notes[i]);
    }
}

// Takes the command.
static void note_show(SHELL* shell, COMMAND* command) {
    if (!shell->has_notifications) {
        note_failed(shell, command->id);
        free(command);
        return;
    }
    NOTE* note = note_find(shell, command->id, 0);
    if (!note) note = note_find(shell, 0, 0);
    if (!note) {
        // Some services never say that one is gone. The first is the oldest.
        note_free(&shell->notes[0]);
        memmove(&shell->notes[0], &shell->notes[1], sizeof(NOTE) * (NOTES_MAX - 1));
        note = &shell->notes[NOTES_MAX - 1];
        *note = (NOTE){0};
    }
    note->id = command->id;
    note->is_removed = false;
    free(note->next);
    note->next = command;
    if (!shell->are_capabilities_asked) {
        shell->are_capabilities_asked = true;
        shell->are_capabilities_known = !call_send(shell, shell->dbus.message_new_method_call(NOTIFICATIONS, NOTIFICATIONS_PATH, NOTIFICATIONS, "GetCapabilities"), CALL_CAPABILITIES, 0);
    }
    notes_send(shell);
}

static void note_close(SHELL* shell, u32 server_id) {
    DBusMessage* message = shell->dbus.message_new_method_call(NOTIFICATIONS, NOTIFICATIONS_PATH, NOTIFICATIONS, "CloseNotification");
    if (message) {
        DBusMessageIter to;
        shell->dbus.message_iter_init_append(message, &to);
        put_number(shell, &to, 'u', server_id);
    }
    order_send(shell, message);
}

static void note_remove(SHELL* shell, u32 id) {
    NOTE* note = note_find(shell, id, 0);
    if (!id || !note) return;
    if (note->is_called) {
        free(note->next);
        note->next = 0;
        note->is_removed = true;
        return;
    }
    if (note->server_id) note_close(shell, note->server_id);
    note_free(note);
}

static void on_notified(SHELL* shell, u32 id, u32 server_id) {
    NOTE* note = note_find(shell, id, 0);
    if (!note) return;
    note->is_called = false;
    note->server_id = server_id;
    if (note->is_removed || !server_id) {
        if (server_id) note_close(shell, server_id);
        else if (!note->is_removed) note_failed(shell, id);
        note_free(note);
    }
    notes_send(shell);
}

static void on_notification_signal(SHELL* shell, DBusMessage* message, b8 is_closed) {
    DBusMessageIter from;
    if (!shell->dbus.message_has_signature(message, is_closed ? "uu" : "us") || !shell->dbus.message_iter_init(message, &from)) return;
    const u32 server_id = read_number(shell, &from);
    NOTE* note = server_id ? note_find(shell, 0, server_id) : 0;
    if (!note) return;
    if (!is_closed) {
        answer_send(shell->link, ANSWER_NOTE, note->id, PLATFORM_NOTIFICATION_CLICKED, 0, 0, 0);
        return;
    }
    if (note->is_called || note->next) {
        note->server_id = 0;  // the next one is on its way
        return;
    }
    answer_send(shell->link, ANSWER_NOTE, note->id, PLATFORM_NOTIFICATION_CLOSED, 0, 0, 0);
    note_free(note);
}
//END Notifications

//START Tray
static void bus_name_call(SHELL* shell, const char* method, const char* name, b8 has_flags) {
    DBusMessage* message = shell->dbus.message_new_method_call(BUS, "/org/freedesktop/DBus", BUS, method);
    if (message) {
        DBusMessageIter to;
        shell->dbus.message_iter_init_append(message, &to);
        put_text(shell, &to, 's', name);
        if (has_flags) put_number(shell, &to, 'u', 0);
    }
    order_send(shell, message);
}

// Panels only forget an icon when its name leaves the bus, so it has a name of its own.
static void tray_hide(SHELL* shell) {
    if (shell->is_tray_named) bus_name_call(shell, "ReleaseName", shell->item_name, false);
    shell->is_tray_named = false;
}

static void tray_show(SHELL* shell) {
    if (!shell->tray || !shell->has_watcher) return;
    if (!shell->is_tray_named) bus_name_call(shell, "RequestName", shell->item_name, true);
    shell->is_tray_named = true;
    DBusMessage* message = shell->dbus.message_new_method_call(WATCHER, "/StatusNotifierWatcher", WATCHER, "RegisterStatusNotifierItem");
    if (message) {
        DBusMessageIter to;
        shell->dbus.message_iter_init_append(message, &to);
        put_text(shell, &to, 's', shell->item_name);
    }
    order_send(shell, message);
}

static void tray_set(SHELL* shell, PLATFORM_TRAY_CONFIG* tray) {
    const b8 is_new = !shell->tray || (shell->tray->item_count == 0) != (tray->item_count == 0);  // panels ask once whether there is a menu
    free(shell->tray);
    shell->tray = tray;
    shell->menu_revision++;
    if (is_new) {
        tray_hide(shell);
        tray_show(shell);
        return;
    }
    if (!shell->is_tray_named) return;
    message_send(shell, shell->dbus.message_new_signal(ITEM_PATH, ITEM, "NewIcon"));
    message_send(shell, shell->dbus.message_new_signal(ITEM_PATH, ITEM, "NewToolTip"));
    DBusMessage* message = shell->dbus.message_new_signal(MENU_PATH, MENU, "LayoutUpdated");
    if (message) {
        DBusMessageIter to;
        shell->dbus.message_iter_init_append(message, &to);
        put_number(shell, &to, 'u', shell->menu_revision);
        put_number(shell, &to, 'i', 0);
    }
    message_send(shell, message);
}

static void put_icon(SHELL* shell, DBusMessageIter* to) {
    DBUS_LOADER* dbus = &shell->dbus;
    const PLATFORM_TRAY_CONFIG* tray = shell->tray;
    DBusMessageIter pictures, picture;
    dbus->message_iter_open_container(to, 'a', "(iiay)", &pictures);
    const u32 count = tray->icon ? tray->icon_width * tray->icon_height : 0;
    u8* pixels = count ? malloc((size_t)count * 4) : 0;
    if (pixels) {
        for (u32 i = 0; i < count; ++i) {
            pixels[i * 4] = tray->icon[i * 4 + 3];
            memcpy(&pixels[i * 4 + 1], &tray->icon[i * 4], 3);
        }
        dbus->message_iter_open_container(&pictures, 'r', 0, &picture);
        put_number(shell, &picture, 'i', tray->icon_width);
        put_number(shell, &picture, 'i', tray->icon_height);
        put_bytes(shell, &picture, pixels, count * 4);
        dbus->message_iter_close_container(&pictures, &picture);
        free(pixels);
    }
    dbus->message_iter_close_container(to, &pictures);
}

typedef struct PROPERTY {
    const char* name;
    const char* type;
    const char* text;
    u32 number;
} PROPERTY;

static void put_property(SHELL* shell, DBusMessageIter* variant, const PROPERTY* property) {
    DBUS_LOADER* dbus = &shell->dbus;
    if (is_text(property->type, "a(iiay)")) {
        put_icon(shell, variant);
    } else if (is_text(property->type, "(sa(iiay)ss)")) {
        DBusMessageIter tip, pictures;
        dbus->message_iter_open_container(variant, 'r', 0, &tip);
        put_text(shell, &tip, 's', "");
        dbus->message_iter_open_container(&tip, 'a', "(iiay)", &pictures);
        dbus->message_iter_close_container(&tip, &pictures);
        put_text(shell, &tip, 's', property->text);
        put_text(shell, &tip, 's', "");
        dbus->message_iter_close_container(variant, &tip);
    } else if (is_text(property->type, "as")) {
        DBusMessageIter list;
        dbus->message_iter_open_container(variant, 'a', "s", &list);
        dbus->message_iter_close_container(variant, &list);
    } else if (property->text) {
        put_text(shell, variant, property->type[0], property->text);
    } else {
        put_number(shell, variant, property->type[0], property->number);
    }
}

// Get, GetAll and Set of org.freedesktop.DBus.Properties. 0: there is no such property.
static DBusMessage* properties_answer(SHELL* shell, DBusMessage* message, const PROPERTY* properties, u32 count) {
    DBUS_LOADER* dbus = &shell->dbus;
    const char* member = dbus->message_get_member(message);
    DBusMessageIter from, to;
    if (!dbus->message_iter_init(message, &from) || !read_text(shell, &from)) return 0;
    if (is_text(member, "GetAll")) {
        DBusMessage* answer = dbus->message_new_method_return(message);
        if (!answer) return 0;
        dbus->message_iter_init_append(answer, &to);
        DBusMessageIter dictionary, entry, variant;
        dbus->message_iter_open_container(&to, 'a', "{sv}", &dictionary);
        for (u32 i = 0; i < count; ++i) {
            entry_begin(shell, &dictionary, properties[i].name, properties[i].type, &entry, &variant);
            put_property(shell, &variant, &properties[i]);
            entry_end(shell, &dictionary, &entry, &variant);
        }
        dbus->message_iter_close_container(&to, &dictionary);
        return answer;
    }
    const char* name = is_text(member, "Get") ? read_text(shell, &from) : 0;
    for (u32 i = 0; i < count; ++i) {
        if (!is_text(name, properties[i].name)) continue;
        DBusMessage* answer = dbus->message_new_method_return(message);
        if (!answer) return 0;
        DBusMessageIter variant;
        dbus->message_iter_init_append(answer, &to);
        dbus->message_iter_open_container(&to, 'v', properties[i].type, &variant);
        put_property(shell, &variant, &properties[i]);
        dbus->message_iter_close_container(&to, &variant);
        return answer;
    }
    return 0;
}

static DBusMessage* item_answer(SHELL* shell, DBusMessage* message) {
    const char* interface = shell->dbus.message_get_interface(message);
    const char* member = shell->dbus.message_get_member(message);
    const PLATFORM_TRAY_CONFIG* tray = shell->tray;
    if (is_text(interface, PROPERTIES)) {
        const PROPERTY properties[] = {
            {"Category", "s", "ApplicationStatus"},
            {"Id", "s", shell->link->name},
            {"Title", "s", shell->link->name},
            {"Status", "s", "Active"},
            {"WindowId", "i"},
            {"IconName", "s", ""},
            {"IconPixmap", "a(iiay)"},
            {"OverlayIconName", "s", ""},
            {"AttentionIconName", "s", ""},
            {"ToolTip", "(sa(iiay)ss)", tray->tooltip ? tray->tooltip : ""},
            {"ItemIsMenu", "b"},
            {"Menu", "o", tray->item_count ? MENU_PATH : "/NO_DBUSMENU"},
        };
        return properties_answer(shell, message, properties, sizeof(properties) / sizeof(properties[0]));
    }
    if (is_text(member, "Activate")) answer_send(shell->link, ANSWER_TRAY, 0, 0, 0, 0, 0);
    else if (!is_text(member, "SecondaryActivate") && !is_text(member, "ContextMenu") && !is_text(member, "Scroll")) return 0;
    return shell->dbus.message_new_method_return(message);
}

// Items are numbered from 1; 0 is the menu itself.
static void put_menu_item_properties(SHELL* shell, DBusMessageIter* to, u32 number) {
    DBUS_LOADER* dbus = &shell->dbus;
    DBusMessageIter dictionary, entry, variant;
    dbus->message_iter_open_container(to, 'a', "{sv}", &dictionary);
    if (number == 0) {
        entry_text(shell, &dictionary, "children-display", "submenu");
    } else {
        const PLATFORM_TRAY_ITEM* item = &shell->tray->items[number - 1];
        if (!item->text || !item->text[0]) {
            entry_text(shell, &dictionary, "type", "separator");
        } else {
            // A single underscore would mark the key to press.
            char* label = malloc(strlen(item->text) * 2 + 1);
            char* at = label;
            for (const char* c = item->text; label && *c; ++c) {
                if (*c == '_') *at++ = '_';
                *at++ = *c;
            }
            if (label) *at = 0;
            entry_text(shell, &dictionary, "label", label ? label : item->text);
            free(label);
            if (item->is_disabled) entry_bool(shell, &dictionary, "enabled", false);
            if (item->is_checked) {
                entry_text(shell, &dictionary, "toggle-type", "checkmark");
                entry_begin(shell, &dictionary, "toggle-state", "i", &entry, &variant);
                put_number(shell, &variant, 'i', 1);
                entry_end(shell, &dictionary, &entry, &variant);
            }
        }
    }
    dbus->message_iter_close_container(to, &dictionary);
}

static void put_menu_item(SHELL* shell, DBusMessageIter* to, u32 number, b8 has_children) {
    DBUS_LOADER* dbus = &shell->dbus;
    DBusMessageIter item, children;
    dbus->message_iter_open_container(to, 'r', 0, &item);
    put_number(shell, &item, 'i', number);
    put_menu_item_properties(shell, &item, number);
    dbus->message_iter_open_container(&item, 'a', "v", &children);
    for (u32 i = 0; has_children && i < shell->tray->item_count; ++i) {
        DBusMessageIter variant;
        dbus->message_iter_open_container(&children, 'v', "(ia{sv}av)", &variant);
        put_menu_item(shell, &variant, i + 1, false);
        dbus->message_iter_close_container(&children, &variant);
    }
    dbus->message_iter_close_container(&item, &children);
    dbus->message_iter_close_container(to, &item);
}

static void menu_event(SHELL* shell, u32 number, const char* what) {
    if (!is_text(what, "clicked") || number == 0 || number > shell->tray->item_count) return;
    const PLATFORM_TRAY_ITEM* item = &shell->tray->items[number - 1];
    if (item->id && !item->is_disabled) answer_send(shell->link, ANSWER_TRAY, item->id, 0, 0, 0, 0);
}

static DBusMessage* menu_answer(SHELL* shell, DBusMessage* message) {
    DBUS_LOADER* dbus = &shell->dbus;
    const char* member = dbus->message_get_member(message);
    if (is_text(dbus->message_get_interface(message), PROPERTIES)) {
        const PROPERTY properties[] = {{"Version", "u", 0, 3}, {"TextDirection", "s", "ltr"}, {"Status", "s", "normal"}, {"IconThemePath", "as"}};
        return properties_answer(shell, message, properties, sizeof(properties) / sizeof(properties[0]));
    }
    const u32 count = shell->tray->item_count;
    DBusMessageIter from, to, array, inside;
    const b8 has_arguments = dbus->message_iter_init(message, &from);
    DBusMessage* answer = dbus->message_new_method_return(message);
    if (!answer) return 0;
    dbus->message_iter_init_append(answer, &to);
    if (is_text(member, "GetLayout") && dbus->message_has_signature(message, "iias")) {
        const u32 parent = read_number(shell, &from), depth = read_number(shell, &from);
        put_number(shell, &to, 'u', shell->menu_revision);
        put_menu_item(shell, &to, parent <= count ? parent : 0, parent == 0 && depth != 0);
        return answer;
    }
    if (is_text(member, "GetGroupProperties") && dbus->message_has_signature(message, "aias")) {
        dbus->message_iter_recurse(&from, &inside);
        dbus->message_iter_open_container(&to, 'a', "(ia{sv})", &array);
        const b8 is_all = dbus->message_iter_get_arg_type(&inside) != 'i';
        for (u32 i = 0; is_all ? i <= count : dbus->message_iter_get_arg_type(&inside) == 'i'; ++i) {
            const u32 number = is_all ? i : read_number(shell, &inside);
            if (number > count) continue;
            DBusMessageIter item;
            dbus->message_iter_open_container(&array, 'r', 0, &item);
            put_number(shell, &item, 'i', number);
            put_menu_item_properties(shell, &item, number);
            dbus->message_iter_close_container(&array, &item);
        }
        dbus->message_iter_close_container(&to, &array);
        return answer;
    }
    if (is_text(member, "Event") && has_arguments) {
        const u32 number = read_number(shell, &from);
        menu_event(shell, number, read_text(shell, &from));
        return answer;
    }
    if (is_text(member, "EventGroup") && dbus->message_has_signature(message, "a(isvu)")) {
        for (dbus->message_iter_recurse(&from, &array); dbus->message_iter_get_arg_type(&array) == 'r'; dbus->message_iter_next(&array)) {
            dbus->message_iter_recurse(&array, &inside);
            const u32 number = read_number(shell, &inside);
            menu_event(shell, number, read_text(shell, &inside));
        }
        dbus->message_iter_open_container(&to, 'a', "i", &array);  // items it didn't know
        dbus->message_iter_close_container(&to, &array);
        return answer;
    }
    if (is_text(member, "AboutToShow")) {
        put_number(shell, &to, 'b', 0);  // nothing changes by that
        return answer;
    }
    if (is_text(member, "AboutToShowGroup")) {
        for (u32 i = 0; i < 2; ++i) {
            dbus->message_iter_open_container(&to, 'a', "i", &array);
            dbus->message_iter_close_container(&to, &array);
        }
        return answer;
    }
    dbus->message_unref(answer);
    return 0;
}
//END Tray

//START Appearance
static const struct {
    const char *space, *key;
} setting_names[SETTING_COUNT] = {
    [SETTING_COLORS] = {"org.freedesktop.appearance", "color-scheme"},
    [SETTING_REDUCED_MOTION] = {"org.freedesktop.appearance", "reduced-motion"},  // only new portals
    [SETTING_GNOME_ANIMATIONS] = {"org.gnome.desktop.interface", "enable-animations"},
    [SETTING_KDE_DURATION] = {"org.kde.kdeglobals.KDE", "AnimationDurationFactor"},
};

// value: at a variant, which may have another one in it.
static void setting_take(SHELL* shell, const char* space, const char* key, const DBusMessageIter* value) {
    DBUS_LOADER* dbus = &shell->dbus;
    E_SETTING setting = 0;
    while (setting < SETTING_COUNT && !(is_text(space, setting_names[setting].space) && is_text(key, setting_names[setting].key))) setting++;
    if (setting == SETTING_COUNT) return;
    DBusMessageIter at = *value;
    while (dbus->message_iter_get_arg_type(&at) == 'v') {
        DBusMessageIter inside;
        dbus->message_iter_recurse(&at, &inside);
        at = inside;
    }
    const int type = dbus->message_iter_get_arg_type(&at);
    f64 number = -1.0;
    if (type == 'd') {
        dbus->message_iter_get_basic(&at, &number);
    } else if (type == 'u' || type == 'i' || type == 'b') {
        number = (f64)read_number(shell, &at);
    } else if (type == 's') {  // KDE's
        const char* text = read_text(shell, &at);
        char* end = 0;
        const f64 read = strtod(text, &end);
        if (end != text) number = read;
    }
    shell->settings[setting] = number;
}

static void settings_ask(SHELL* shell) {
    DBusMessage* message = shell->has_portal ? shell->dbus.message_new_method_call(PORTAL, PORTAL_PATH, PORTAL_SETTINGS, "ReadAll") : 0;
    if (message) {
        DBusMessageIter to, spaces;
        shell->dbus.message_iter_init_append(message, &to);
        shell->dbus.message_iter_open_container(&to, 'a', "s", &spaces);
        for (u32 i = 0; i < SETTING_COUNT; ++i) {
            if (!i || !is_text(setting_names[i].space, setting_names[i - 1].space)) put_text(shell, &spaces, 's', setting_names[i].space);
        }
        shell->dbus.message_iter_close_container(&to, &spaces);
    }
    if (!call_send(shell, message, CALL_SETTINGS, 0)) appearance_send(shell);
}

static void appearance_watch(SHELL* shell) {
    if (shell->watches_appearance) return;
    shell->watches_appearance = true;
    shell->dbus.bus_add_match(shell->connection, "type='signal',sender='" PORTAL "',interface='" PORTAL_SETTINGS "',member='SettingChanged'", 0);
    settings_ask(shell);
}

// ({space: {key: value}}). 0: no answer, and then what was known stays.
static void on_settings(SHELL* shell, DBusMessage* message) {
    DBUS_LOADER* dbus = &shell->dbus;
    DBusMessageIter from, spaces;
    if (message && dbus->message_has_signature(message, "a{sa{sv}}") && dbus->message_iter_init(message, &from)) {
        for (u32 i = 0; i < SETTING_COUNT; ++i) shell->settings[i] = -1.0;
        for (dbus->message_iter_recurse(&from, &spaces); dbus->message_iter_get_arg_type(&spaces) == 'e'; dbus->message_iter_next(&spaces)) {
            DBusMessageIter space, keys;
            dbus->message_iter_recurse(&spaces, &space);
            const char* space_name = read_text(shell, &space);
            for (dbus->message_iter_recurse(&space, &keys); dbus->message_iter_get_arg_type(&keys) == 'e'; dbus->message_iter_next(&keys)) {
                DBusMessageIter entry;
                dbus->message_iter_recurse(&keys, &entry);
                const char* key = read_text(shell, &entry);
                setting_take(shell, space_name, key, &entry);
            }
        }
    }
    appearance_send(shell);
}

static void on_setting_changed(SHELL* shell, DBusMessage* message) {
    DBusMessageIter from;
    if (!shell->watches_appearance || !shell->dbus.message_has_signature(message, "ssv") || !shell->dbus.message_iter_init(message, &from)) return;
    const char* space = read_text(shell, &from);
    const char* key = read_text(shell, &from);
    setting_take(shell, space, key, &from);
    // While the first answer is on its way, that one knows more.
    if (!call_is_open(shell, CALL_SETTINGS)) appearance_send(shell);
}
//END Appearance

//START The thread
static void service_changed(SHELL* shell, const char* name, b8 is_there, b8 is_replaced) {
    if (is_text(name, PORTAL)) {
        // It took its dialogs with it.
        for (u32 i = 0; i < DIALOGS_MAX && is_replaced; ++i) {
            if (shell->dialogs[i].id) dialog_unavailable(shell, shell->dialogs[i].id);
        }
        shell->has_portal = is_there || shell->starts_portal;
        // It may be another one now. If there is none, the last values stay.
        if (is_there && shell->watches_appearance) settings_ask(shell);
    } else if (is_text(name, NOTIFICATIONS)) {
        for (u32 i = 0; i < NOTES_MAX && is_replaced; ++i) {
            NOTE* note = &shell->notes[i];
            if (!note->id || !note->server_id) continue;
            if (!note->next && !note->is_called) {
                answer_send(shell->link, ANSWER_NOTE, note->id, PLATFORM_NOTIFICATION_CLOSED, 0, 0, 0);
                note_free(note);
            } else {
                note->server_id = 0;
            }
        }
        shell->has_notifications = is_there || shell->starts_notifications;
    } else if (is_text(name, WATCHER)) {
        shell->has_watcher = is_there;
        if (is_there) tray_show(shell);
    }
}

static void on_signal(SHELL* shell, DBusMessage* message) {
    DBUS_LOADER* dbus = &shell->dbus;
    const char* interface = dbus->message_get_interface(message);
    const char* member = dbus->message_get_member(message);
    if (is_text(interface, PORTAL_REQUEST) && is_text(member, "Response")) {
        on_response(shell, message);
    } else if (is_text(interface, PORTAL_SETTINGS) && is_text(member, "SettingChanged")) {
        on_setting_changed(shell, message);
    } else if (is_text(interface, NOTIFICATIONS)) {
        if (is_text(member, "ActionInvoked")) on_notification_signal(shell, message, false);
        else if (is_text(member, "NotificationClosed")) on_notification_signal(shell, message, true);
    } else if (is_text(interface, BUS) && is_text(member, "NameOwnerChanged") && dbus->message_has_signature(message, "sss")) {
        DBusMessageIter from;
        dbus->message_iter_init(message, &from);
        const char* name = read_text(shell, &from);
        const char* before = read_text(shell, &from);
        const char* after = read_text(shell, &from);
        service_changed(shell, name, after[0] != 0, before[0] != 0);
        support_send(shell);
    }
}

// message is 0 if none came in time.
static void on_answer(SHELL* shell, const CALL* call, DBusMessage* message) {
    DBUS_LOADER* dbus = &shell->dbus;
    const b8 is_good = message && dbus->message_get_type(message) == DBUS_MESSAGE_RETURN;
    DBusMessageIter from, list;
    const b8 has_result = is_good && dbus->message_iter_init(message, &from);
    const b8 has_list = has_result && dbus->message_has_signature(message, "as");
    if (has_list) dbus->message_iter_recurse(&from, &list);
    switch (call->kind) {
        case CALL_NAMES:
        case CALL_ACTIVATABLE_NAMES:
            for (const char* name; has_list && (name = read_text(shell, &list)) != 0;) {
                if (call->kind == CALL_NAMES) {
                    service_changed(shell, name, true, false);
                } else if (is_text(name, PORTAL)) {
                    shell->has_portal = shell->starts_portal = true;
                } else if (is_text(name, NOTIFICATIONS)) {
                    shell->has_notifications = shell->starts_notifications = true;
                }
            }
            break;
        case CALL_FILE_CHOOSER: {
            DIALOG* dialog = dialog_find(shell, call->id);
            const char* path = has_result ? read_text(shell, &from) : 0;
            if (!path) {
                if (message) PRINT_WARNING("The desktop has no file dialog (%s).", dbus->message_get_error_name(message));
                if (dialog) dialog_unavailable(shell, call->id);
            } else if (dialog) {
                snprintf(dialog->path, sizeof(dialog->path), "%s", path);  // old portals choose it themselves
            }
        } break;
        case CALL_CAPABILITIES:
            for (const char* name; has_list && (name = read_text(shell, &list)) != 0;) shell->has_markup |= is_text(name, "body-markup");
            shell->are_capabilities_known = true;
            notes_send(shell);
            break;
        case CALL_NOTIFY:
            on_notified(shell, call->id, has_result ? read_number(shell, &from) : 0);
            break;
        case CALL_SETTINGS:
            on_settings(shell, is_good ? message : 0);
            break;
    }
}

static void on_call(SHELL* shell, DBusMessage* message) {
    DBUS_LOADER* dbus = &shell->dbus;
    const char* path = dbus->message_get_path(message);
    DBusMessage* answer = 0;
    if (shell->tray && is_text(path, ITEM_PATH)) answer = item_answer(shell, message);
    else if (shell->tray && is_text(path, MENU_PATH)) answer = menu_answer(shell, message);
    if (!answer) answer = dbus->message_new_error(message, "org.freedesktop.DBus.Error.UnknownMethod", "Not here");
    if (dbus->message_get_no_reply(message)) {
        if (answer) dbus->message_unref(answer);
        return;
    }
    message_send(shell, answer);
}

static void on_message(SHELL* shell, DBusMessage* message) {
    const int type = shell->dbus.message_get_type(message);
    if (type == DBUS_MESSAGE_SIGNAL) {
        on_signal(shell, message);
    } else if (type == DBUS_MESSAGE_CALL) {
        on_call(shell, message);
    } else {
        const u32 serial = shell->dbus.message_get_reply_serial(message);
        for (u32 i = 0; i < CALLS_MAX && serial; ++i) {
            if (shell->calls[i].serial != serial) continue;
            const CALL call = shell->calls[i];
            shell->calls[i] = (CALL){0};
            on_answer(shell, &call, message);
            return;
        }
    }
}

// Takes the command.
static void on_command(SHELL* shell, COMMAND* command) {
    switch (command->kind) {
        case COMMAND_DIALOG_OPEN:
            dialog_open(shell, command);
            break;
        case COMMAND_DIALOG_CANCEL: {
            DIALOG* dialog = dialog_find(shell, command->id);
            if (!dialog) break;  // its answer is on the way
            dialog_close(shell, dialog);
            answer_send(shell->link, ANSWER_DIALOG, command->id, PLATFORM_FILE_DIALOG_CANCELLED, 0, 0, 0);
        } break;
        case COMMAND_NOTE_SHOW:
            note_show(shell, command);
            return;
        case COMMAND_NOTE_REMOVE:
            note_remove(shell, command->id);
            break;
        case COMMAND_TRAY_SET:
            tray_set(shell, command->tray);
            break;
        case COMMAND_TRAY_REMOVE:
            tray_hide(shell);
            free(shell->tray);
            shell->tray = 0;
            break;
        case COMMAND_APPEARANCE_WATCH:
            appearance_watch(shell);
            break;
    }
    free(command);
}

static COMMAND* commands_take(LINK* link) {
    pthread_mutex_lock(&link->mutex);
    COMMAND* commands = link->commands;
    link->commands = 0;
    link->commands_end = &link->commands;
    pthread_mutex_unlock(&link->mutex);
    return commands;
}

static void commands_run(SHELL* shell) {
    for (COMMAND *command = commands_take(shell->link), *next; command; command = next) {
        next = command->next;
        command->next = 0;
        on_command(shell, command);
    }
}

static b8 link_stops(LINK* link) {
    pthread_mutex_lock(&link->mutex);
    const b8 stops = link->stops;
    pthread_mutex_unlock(&link->mutex);
    return stops;
}

// Without libdbus's own way to find the bus, which may start one if there is none.
static b8 bus_connect(SHELL* shell) {
    DBUS_LOADER* dbus = &shell->dbus;
    if (!dbus_loader_load(dbus)) {
        PRINT_INFO("No file dialogs, notifications and tray of the desktop: libdbus-1.so.3 is missing.");
        return false;
    }
    char address[512];
    const char* given = getenv("DBUS_SESSION_BUS_ADDRESS");
    const char* runtime = getenv("XDG_RUNTIME_DIR");
    if (given && *given) snprintf(address, sizeof(address), "%s", given);
    else if (runtime && *runtime) snprintf(address, sizeof(address), "unix:path=%s/bus", runtime);
    else return false;
    DBusError error;
    dbus->error_init(&error);
    shell->connection = dbus->connection_open_private(address, &error);
    if (shell->connection) {
        dbus->connection_set_exit_on_disconnect(shell->connection, 0);
        if (!dbus->bus_register(shell->connection, &error)) {
            dbus->connection_close(shell->connection);
            dbus->connection_unref(shell->connection);
            shell->connection = 0;
        }
    }
    if (!shell->connection) PRINT_INFO("No file dialogs, notifications and tray of the desktop: %s", error.message ? error.message : "no D-Bus session");
    dbus->error_free(&error);
    return shell->connection != 0;
}

static void bus_begin(SHELL* shell) {
    DBUS_LOADER* dbus = &shell->dbus;
    static const char* const rules[] = {
        "type='signal',sender='" PORTAL "',interface='" PORTAL_REQUEST "',member='Response'",
        "type='signal',sender='" NOTIFICATIONS "',interface='" NOTIFICATIONS "'",
        "type='signal',sender='" BUS "',member='NameOwnerChanged',arg0='" PORTAL "'",
        "type='signal',sender='" BUS "',member='NameOwnerChanged',arg0='" NOTIFICATIONS "'",
        "type='signal',sender='" BUS "',member='NameOwnerChanged',arg0='" WATCHER "'",
    };
    for (u32 i = 0; i < sizeof(rules) / sizeof(rules[0]); ++i) dbus->bus_add_match(shell->connection, rules[i], 0);  // 0: doesn't wait
    call_send(shell, dbus->message_new_method_call(BUS, "/org/freedesktop/DBus", BUS, "ListNames"), CALL_NAMES, 0);
    call_send(shell, dbus->message_new_method_call(BUS, "/org/freedesktop/DBus", BUS, "ListActivatableNames"), CALL_ACTIVATABLE_NAMES, 0);
    snprintf(shell->item_name, sizeof(shell->item_name), ITEM "-%d-1", (int)getpid());
}

// Waits until something happens. Milliseconds until the next call is too late, -1: never.
static i32 calls_expire(SHELL* shell) {
    const f64 now = seconds_now();
    f64 next = -1.0;
    for (u32 i = 0; i < CALLS_MAX; ++i) {
        const CALL call = shell->calls[i];
        if (!call.serial) continue;
        if (call.deadline <= now) {
            shell->calls[i] = (CALL){0};
            on_answer(shell, &call, 0);
        } else if (next < 0.0 || call.deadline < next) {
            next = call.deadline;
        }
    }
    return next < 0.0 ? -1 : (i32)((next - now) * 1000.0) + 1;
}

static void bus_run(SHELL* shell) {
    DBUS_LOADER* dbus = &shell->dbus;
    int socket = -1;
    dbus->connection_get_unix_fd(shell->connection, &socket);
    b8 is_ready = false;  // what the desktop has is known
    while (!link_stops(shell->link)) {
        dbus->connection_read_write(shell->connection, 0);
        for (DBusMessage* message; (message = dbus->connection_pop_message(shell->connection)) != 0;) {
            on_message(shell, message);
            dbus->message_unref(message);
        }
        if (!dbus->connection_get_is_connected(shell->connection)) return;
        const i32 wait = calls_expire(shell);
        if (!is_ready && !call_is_open(shell, CALL_NAMES) && !call_is_open(shell, CALL_ACTIVATABLE_NAMES)) {
            is_ready = true;
            support_send(shell);
        }
        if (is_ready) commands_run(shell);
        struct pollfd files[2] = {{.fd = shell->link->wake, .events = POLLIN}, {.fd = socket, .events = POLLIN}};
        if (dbus->connection_has_messages_to_send(shell->connection)) {
            dbus->connection_read_write(shell->connection, 0);
            if (dbus->connection_has_messages_to_send(shell->connection)) files[1].events |= POLLOUT;
        }
        // Reading above may have taken in more messages.
        DBusMessage* message = dbus->connection_pop_message(shell->connection);
        if (message) {
            on_message(shell, message);
            dbus->message_unref(message);
            continue;
        }
        poll(files, 2, wait);
        if (files[0].revents) {
            u64 count;
            if (read(shell->link->wake, &count, sizeof(count)) < 0) count = 0;
        }
    }
}

static void* thread_run(void* argument) {
    LINK* link = argument;
    SHELL* shell = calloc(1, sizeof(SHELL));
    if (shell) {
        shell->link = link;
        for (u32 i = 0; i < SETTING_COUNT; ++i) shell->settings[i] = -1.0;
        if (bus_connect(shell)) {
            bus_begin(shell);
            bus_run(shell);
            for (u32 i = 0; i < DIALOGS_MAX; ++i) {
                const u32 id = shell->dialogs[i].id;
                if (id) dialog_close(shell, &shell->dialogs[i]);
                if (id) answer_send(link, ANSWER_DIALOG_UNAVAILABLE, id, 0, 0, 0, 0);
            }
            tray_hide(shell);
            if (shell->dbus.connection_get_is_connected(shell->connection)) shell->dbus.connection_flush(shell->connection);
            shell->dbus.connection_close(shell->connection);
            shell->dbus.connection_unref(shell->connection);
            shell->connection = 0;
        }
        // No bus, or it is gone: everything is refused until the program ends.
        shell->has_portal = shell->has_notifications = shell->has_watcher = false;
        support_send(shell);
        appearance_send(shell);
        while (!link_stops(link)) {
            for (COMMAND *command = commands_take(link), *next; command; command = next) {
                next = command->next;
                if (command->kind == COMMAND_DIALOG_OPEN) dialog_unavailable(shell, command->id);
                if (command->kind == COMMAND_NOTE_SHOW) note_failed(shell, command->id);
                free(command->tray);
                free(command);
            }
            struct pollfd file = {.fd = link->wake, .events = POLLIN};
            poll(&file, 1, -1);
            u64 count;
            if (read(link->wake, &count, sizeof(count)) < 0) count = 0;
        }
        for (u32 i = 0; i < NOTES_MAX; ++i) free(shell->notes[i].next);
        free(shell->tray);
        free(shell);
    }
    pthread_mutex_lock(&link->mutex);
    link->is_done = true;
    pthread_cond_signal(&link->is_done_condition);
    pthread_mutex_unlock(&link->mutex);
    return 0;
}
//END The thread

//START The main thread
// Dialogs whose window doesn't have a name yet.
typedef struct WAITING {
    u32 id;  // 0: free
    const PLATFORM_FILE_DIALOG_CONFIG* config;
    f64 deadline;
} WAITING;

static LINK* link_state;
static pthread_t thread;
static WAITING waiting[DIALOGS_MAX];

static b8 link_start(void) {
    if (link_state) return true;
    LINK* link = calloc(1, sizeof(LINK));
    if (!link) return false;
    link->wake = eventfd(0, EFD_CLOEXEC | EFD_NONBLOCK);
    link->commands_end = &link->commands;
    link->answers_end = &link->answers;
    for (u32 i = 0; i < PLATFORM_SHELL_FEATURE_COUNT; ++i) link->support[i] = PLATFORM_SHELL_CHECKING;
    link->appearance.is_checking = true;
    snprintf(link->name, sizeof(link->name), "%s", platform_shell_name_get());
    pthread_mutex_init(&link->mutex, 0);
    pthread_condattr_t attributes;
    pthread_condattr_init(&attributes);
    pthread_condattr_setclock(&attributes, CLOCK_MONOTONIC);
    pthread_cond_init(&link->is_done_condition, &attributes);
    pthread_condattr_destroy(&attributes);
    if (link->wake < 0 || pthread_create(&thread, 0, thread_run, link) != 0) {
        if (link->wake >= 0) close(link->wake);
        free(link);
        return false;
    }
    link_state = link;
    return true;
}

static void link_wake(LINK* link) {
    const u64 one = 1;
    if (write(link->wake, &one, sizeof(one)) < 0) PRINT_ERROR("The thread for the desktop's services can't be woken.");
}

static b8 command_send(E_COMMAND kind, u32 id, const char* title, const char* text, const PLATFORM_FILE_DIALOG_CONFIG* dialog, PLATFORM_TRAY_CONFIG* tray) {
    if (!link_start()) return false;
    const size_t title_size = title ? strlen(title) + 1 : 1, text_size = text ? strlen(text) + 1 : 1;
    COMMAND* command = calloc(1, sizeof(COMMAND) + title_size + text_size);
    if (!command) return false;
    command->kind = kind;
    command->id = id;
    command->dialog = dialog;
    command->tray = tray;
    if (title) memcpy(command->title, title, title_size);
    if (text) memcpy(command->title + title_size, text, text_size);
    command->text = command->title + title_size;
    pthread_mutex_lock(&link_state->mutex);
    *link_state->commands_end = command;
    link_state->commands_end = &command->next;
    pthread_mutex_unlock(&link_state->mutex);
    link_wake(link_state);
    return true;
}

static E_PLATFORM_SHELL_SUPPORT linux_support_get(E_PLATFORM_SHELL_FEATURE feature) {
    if (!link_start()) return PLATFORM_SHELL_UNSUPPORTED;
    pthread_mutex_lock(&link_state->mutex);
    const E_PLATFORM_SHELL_SUPPORT support = link_state->support[feature];
    pthread_mutex_unlock(&link_state->mutex);
    return support;
}

static void waiting_send(void) {
    for (u32 i = 0; i < DIALOGS_MAX; ++i) {
        if (!waiting[i].id) continue;
        char name[160];
        if (!platform_linux_window_portal_name_get(waiting[i].config->window, name, sizeof(name)) && seconds_now() < waiting[i].deadline) continue;
        const WAITING dialog = waiting[i];
        waiting[i] = (WAITING){0};
        if (!command_send(COMMAND_DIALOG_OPEN, dialog.id, name, 0, dialog.config, 0)) platform_shell_dialog_unavailable(dialog.id);
    }
}

static b8 linux_dialog_open(u32 request, const PLATFORM_FILE_DIALOG_CONFIG* config) {
    for (u32 i = 0; i < DIALOGS_MAX; ++i) {
        if (waiting[i].id) continue;
        waiting[i] = (WAITING){request, config, seconds_now() + 1.0};
        waiting_send();
        return true;
    }
    return false;
}

static void linux_dialog_cancel(u32 request) {
    for (u32 i = 0; i < DIALOGS_MAX; ++i) {
        if (waiting[i].id != request) continue;
        waiting[i] = (WAITING){0};
        platform_shell_dialog_answered(request, PLATFORM_FILE_DIALOG_CANCELLED, 0, 0);
        return;
    }
    command_send(COMMAND_DIALOG_CANCEL, request, 0, 0, 0, 0);
}

static b8 linux_notification_show(u32 id, const PLATFORM_NOTIFICATION* notification) {
    return command_send(COMMAND_NOTE_SHOW, id, notification->title, notification->text, 0, 0);
}

static void linux_notification_remove(u32 id) {
    command_send(COMMAND_NOTE_REMOVE, id, 0, 0, 0, 0);
}

static b8 linux_tray_set(const PLATFORM_TRAY_CONFIG* config) {
    PLATFORM_TRAY_CONFIG* copy = platform_shell_tray_copy(config);
    if (!copy) return false;
    if (command_send(COMMAND_TRAY_SET, 0, 0, 0, 0, copy)) return true;
    free(copy);
    return false;
}

static void linux_tray_remove(void) {
    command_send(COMMAND_TRAY_REMOVE, 0, 0, 0, 0, 0);
}

static PLATFORM_APPEARANCE linux_appearance_get(void) {
    if (!link_start()) return (PLATFORM_APPEARANCE){0};
    if (!link_state->is_appearance_asked) link_state->is_appearance_asked = command_send(COMMAND_APPEARANCE_WATCH, 0, 0, 0, 0, 0);
    pthread_mutex_lock(&link_state->mutex);
    const PLATFORM_APPEARANCE appearance = link_state->appearance;
    pthread_mutex_unlock(&link_state->mutex);
    return appearance;
}

static void answers_free(ANSWER* answer) {
    while (answer) {
        ANSWER* next = answer->next;
        free(answer);
        answer = next;
    }
}

static void linux_update(void) {
    waiting_send();
    // Listeners may stop everything, or ask for more, so they are taken one by one.
    while (link_state) {
        pthread_mutex_lock(&link_state->mutex);
        ANSWER* answer = link_state->answers;
        if (answer) link_state->answers = answer->next;
        if (!link_state->answers) link_state->answers_end = &link_state->answers;
        pthread_mutex_unlock(&link_state->mutex);
        if (!answer) return;
        switch (answer->kind) {
            case ANSWER_DIALOG: platform_shell_dialog_answered(answer->id, (E_PLATFORM_FILE_DIALOG_RESULT)answer->value, answer->paths, answer->count); break;
            case ANSWER_DIALOG_UNAVAILABLE: platform_shell_dialog_unavailable(answer->id); break;
            case ANSWER_NOTE: platform_shell_notification_event(answer->id, (E_PLATFORM_NOTIFICATION_EVENT)answer->value); break;
            case ANSWER_TRAY: platform_shell_tray_event(answer->id); break;
            case ANSWER_SUPPORT: platform_shell_support_changed(); break;
            case ANSWER_APPEARANCE:
                if (link_state->is_appearance_asked) platform_shell_appearance_changed();
                break;
        }
        free(answer);
    }
}

static void linux_stop(void) {
    memset(waiting, 0, sizeof(waiting));
    LINK* link = link_state;
    link_state = 0;
    if (!link) return;
    struct timespec until;
    clock_gettime(CLOCK_MONOTONIC, &until);
    until.tv_sec += 1;
    pthread_mutex_lock(&link->mutex);
    link->stops = true;
    link_wake(link);
    while (!link->is_done && pthread_cond_timedwait(&link->is_done_condition, &link->mutex, &until) == 0) {}
    const b8 is_done = link->is_done;
    pthread_mutex_unlock(&link->mutex);
    if (!is_done) {
        // A bus that doesn't answer. The program shouldn't wait for it, and the thread still uses link.
        PRINT_WARNING("D-Bus doesn't answer. Going on without it.");
        pthread_detach(thread);
        return;
    }
    pthread_join(thread, 0);
    for (COMMAND *command = link->commands, *next; command; command = next) {
        next = command->next;
        free(command->tray);
        free(command);
    }
    answers_free(link->answers);
    pthread_cond_destroy(&link->is_done_condition);
    pthread_mutex_destroy(&link->mutex);
    close(link->wake);
    free(link);
}

static const PLATFORM_SHELL_BACKEND linux_backend = {
    .support_get = linux_support_get,
    .dialog_open = linux_dialog_open,
    .dialog_cancel = linux_dialog_cancel,
    .notification_show = linux_notification_show,
    .notification_remove = linux_notification_remove,
    .tray_set = linux_tray_set,
    .tray_remove = linux_tray_remove,
    .update = linux_update,
    .stop = linux_stop,
    .appearance_get = linux_appearance_get,
};

const PLATFORM_SHELL_BACKEND* platform_shell_backend_get(void) {
    return &linux_backend;
}
//END The main thread

#endif  // YPLATFORM_LINUX && !YPLATFORM_ANDROID
