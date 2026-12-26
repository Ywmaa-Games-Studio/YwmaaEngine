/**
 * @file platform_shell.h
 * @brief The system's file dialogs, notifications, an icon next to its clock (the tray), and how the user wants programs to look.
 *
 * Every function returns at once, and what the user does comes later as an event: EVENT_CODE_FILE_DIALOG,
 * EVENT_CODE_NOTIFICATION, EVENT_CODE_TRAY and EVENT_CODE_APPEARANCE. Only on the main thread. All text is UTF-8, and copied.
 *
 * Where the system has no file dialog, the program's own one opens, if there is one (PLATFORM_OWN_DIALOG).
 *
 * Nothing is loaded or started before the first call here. Linux (over D-Bus) and Windows have all of it, web and Android the
 * file dialogs.
 */
#pragma once

#include "platform/platform.h"

typedef enum E_PLATFORM_SHELL_FEATURE {
    PLATFORM_SHELL_FILE_DIALOG = 0,
    PLATFORM_SHELL_NOTIFICATION,
    PLATFORM_SHELL_TRAY,
    PLATFORM_SHELL_FEATURE_COUNT
} E_PLATFORM_SHELL_FEATURE;

typedef enum E_PLATFORM_SHELL_SUPPORT {
    PLATFORM_SHELL_UNSUPPORTED = 0,
    /** @brief The system is being asked. Requests are taken meanwhile, and wait. */
    PLATFORM_SHELL_CHECKING,
    PLATFORM_SHELL_SUPPORTED
} E_PLATFORM_SHELL_SUPPORT;

/**
 * @brief Whether this desktop has it. It can change while the program runs, such as when a panel with a tray starts, and
 * EVENT_CODE_SHELL_SUPPORT tells. Asking the first time starts the connection to the system on Linux.
 */
YAPI E_PLATFORM_SHELL_SUPPORT platform_shell_support_get(E_PLATFORM_SHELL_FEATURE feature);

//START File dialogs
typedef enum E_PLATFORM_FILE_DIALOG {
    PLATFORM_FILE_DIALOG_OPEN = 0,
    PLATFORM_FILE_DIALOG_SAVE,
    PLATFORM_FILE_DIALOG_FOLDER
} E_PLATFORM_FILE_DIALOG;

typedef struct PLATFORM_FILE_FILTER {
    /** @brief What the user reads, such as "Pictures". */
    const char* name;
    /** @brief Such as "*.png;*.jpg", or "*". Upper and lower case are the same. */
    const char* patterns;
} PLATFORM_FILE_FILTER;

#define PLATFORM_FILE_FILTERS_MAX 16

typedef struct PLATFORM_FILE_DIALOG_CONFIG {
    E_PLATFORM_FILE_DIALOG kind;
    /** @brief The window it belongs to: it stays in front of it, and closes with it. PLATFORM_WINDOW_NONE: the main one. */
    PLATFORM_WINDOW window;
    /** @brief 0: the system's own title. */
    const char* title;
    /** @brief Where it starts, a full path. 0: where the system likes. */
    const char* folder;
    /** @brief For saving: the name that is filled in. */
    const char* file_name;
    const PLATFORM_FILE_FILTER* filters;
    u32 filter_count;
    /** @brief For opening: more than one file can be chosen. */
    b8 is_multiple;
    /** @brief Always the dialog that the program draws itself, also where the system has one. Without this it is only for systems without. */
    b8 is_own;
    /**
     * @brief The program's own number for what it asks this for. The event gives it back. Android may end a program while its
     * dialog is open, and starts it again for the answer: that event has a request nobody knows, and this number.
     */
    u32 purpose;
} PLATFORM_FILE_DIALOG_CONFIG;

typedef enum E_PLATFORM_FILE_DIALOG_RESULT {
    PLATFORM_FILE_DIALOG_CHOSEN = 0,
    PLATFORM_FILE_DIALOG_CANCELLED,
    /** @brief The system has none after all, or it broke. */
    PLATFORM_FILE_DIALOG_FAILED
} E_PLATFORM_FILE_DIALOG_RESULT;

/**
 * @brief Whether there is a dialog of this kind, for programs that hide what they can't do. Only some browsers have folders.
 * As with platform_shell_support_get, asking starts the connection to the system on Linux.
 */
YAPI b8 platform_file_dialog_has(E_PLATFORM_FILE_DIALOG kind);
/**
 * @brief Asks the user for files. Exactly one EVENT_CODE_FILE_DIALOG follows, unless the program ends first.
 * On web only shortly after a click or a key, otherwise it fails. Browsers without a dialog for saving take the name in config,
 * and make a download of what is saved.
 * @param out_request To tell the answers apart, never 0. May be 0 itself.
 * @return PLATFORM_ERROR_UNSUPPORTED, or PLATFORM_ERROR_LIMIT_REACHED if the window already has one open.
 */
YAPI E_PLATFORM_ERROR_CODE platform_file_dialog_open(const PLATFORM_FILE_DIALOG_CONFIG* config, u32* out_request);
/** @brief Closes it. The answer is PLATFORM_FILE_DIALOG_CANCELLED, and comes before this returns. */
YAPI void platform_file_dialog_cancel(u32 request);
/**
 * @brief During EVENT_CODE_FILE_DIALOG: what was chosen, as full paths. 0 past the last. On web and Android these are
 * addresses for the functions in io/filesystem.h, which has more about them.
 */
YAPI const char* platform_file_dialog_path_get(u32 index);
/** @brief Whether a file name matches patterns as in PLATFORM_FILE_FILTER. */
YAPI b8 platform_file_filter_matches(const char* patterns, const char* name);
//END File dialogs

//START Notifications
typedef struct PLATFORM_NOTIFICATION {
    const char* title;
    const char* text;
    /** @brief An earlier one that this one takes the place of. 0: a new one. */
    u32 replaces;
} PLATFORM_NOTIFICATION;

typedef enum E_PLATFORM_NOTIFICATION_EVENT {
    PLATFORM_NOTIFICATION_CLICKED = 0,
    /** @brief It is gone: the user closed it, or its time was over. Some systems never tell. */
    PLATFORM_NOTIFICATION_CLOSED,
    PLATFORM_NOTIFICATION_FAILED
} E_PLATFORM_NOTIFICATION_EVENT;

/**
 * @param out_id For the events and to replace or remove it. The same as notification->replaces if that isn't 0. May be 0.
 * @return PLATFORM_ERROR_UNSUPPORTED if the system has none.
 */
YAPI E_PLATFORM_ERROR_CODE platform_notification_show(const PLATFORM_NOTIFICATION* notification, u32* out_id);
YAPI void platform_notification_remove(u32 id);
//END Notifications

//START Tray
typedef struct PLATFORM_TRAY_ITEM {
    /** @brief 0 or empty: a line between items. */
    const char* text;
    /** @brief What EVENT_CODE_TRAY gives. Not 0. */
    u32 id;
    b8 is_checked;
    b8 is_disabled;
} PLATFORM_TRAY_ITEM;

#define PLATFORM_TRAY_ITEMS_MAX 64
#define PLATFORM_TRAY_ICON_MAX 256

typedef struct PLATFORM_TRAY_CONFIG {
    /** @brief Shown while the pointer rests on it. */
    const char* tooltip;
    /** @brief 8-bit RGBA, row by row, at most PLATFORM_TRAY_ICON_MAX wide and high. Colors not multiplied by alpha. */
    const u8* icon;
    u32 icon_width, icon_height;
    /** @brief The menu. 0: none. */
    const PLATFORM_TRAY_ITEM* items;
    u32 item_count;
} PLATFORM_TRAY_CONFIG;

/**
 * @brief Shows the program's icon, or changes it. EVENT_CODE_TRAY tells when it or an item is chosen. If the desktop has no
 * tray yet, it comes as soon as there is one.
 * @return PLATFORM_ERROR_UNSUPPORTED where there never is one.
 */
YAPI E_PLATFORM_ERROR_CODE platform_tray_set(const PLATFORM_TRAY_CONFIG* config);
YAPI void platform_tray_remove(void);
//END Tray

//START Appearance
typedef enum E_PLATFORM_COLORS {
    /** @brief The system can't tell, or hasn't yet. */
    PLATFORM_COLORS_UNKNOWN = 0,
    PLATFORM_COLORS_LIGHT,  // also if the user has no preference
    PLATFORM_COLORS_DARK
} E_PLATFORM_COLORS;

typedef enum E_PLATFORM_MOTION {
    PLATFORM_MOTION_UNKNOWN = 0,
    PLATFORM_MOTION_FULL,
    /** @brief The user wants less animation: it can distract, or make dizzy. */
    PLATFORM_MOTION_REDUCED
} E_PLATFORM_MOTION;

/** @brief What the user chose for all programs. */
typedef struct PLATFORM_APPEARANCE {
    E_PLATFORM_COLORS colors;
    E_PLATFORM_MOTION motion;
    /** @brief The system is being asked, which takes a moment on Linux. EVENT_CODE_APPEARANCE tells when it has answered. */
    b8 is_checking;
} PLATFORM_APPEARANCE;

/**
 * @brief Cheap. From the first call on, EVENT_CODE_APPEARANCE tells when it changes. That call starts the connection to the
 * system on Linux. With ywmaa_ui, ui_theme_follow_system does the rest.
 */
YAPI PLATFORM_APPEARANCE platform_appearance_get(void);
//END Appearance

//START For the engine and the platform layers
/** @brief What notifications and the tray call the program. */
YAPI void platform_shell_name_set(const char* name);
YAPI const char* platform_shell_name_get(void);
/** @brief Sends the events that came in. Once per round of the engine's loop, also if it draws nothing. */
YAPI void platform_shell_update(void);
/** @brief A window is about to close: its dialog goes first. */
YAPI void platform_shell_window_closing(PLATFORM_WINDOW window);
/** @brief The program ends. Closes everything, without events. */
YAPI void platform_shell_stop(void);

/** @brief What a platform does. 0 for what it doesn't have. All on the main thread; it answers from inside update. */
typedef struct PLATFORM_SHELL_BACKEND {
    E_PLATFORM_SHELL_SUPPORT (*support_get)(E_PLATFORM_SHELL_FEATURE feature);
    /** @brief config stays valid until platform_shell_dialog_answered or platform_shell_dialog_unavailable, on any thread. */
    b8 (*dialog_open)(u32 request, const PLATFORM_FILE_DIALOG_CONFIG* config);
    /** @brief Closes it. It still has to be answered, and that may take a moment. */
    void (*dialog_cancel)(u32 request);
    /** @brief A window with a dialog that was cancelled is about to go. May wait a moment. 0: nothing to do then. */
    void (*window_closing)(u32 request);
    b8 (*notification_show)(u32 id, const PLATFORM_NOTIFICATION* notification);
    void (*notification_remove)(u32 id);
    b8 (*tray_set)(const PLATFORM_TRAY_CONFIG* config);
    void (*tray_remove)(void);
    void (*update)(void);
    /** @brief Nothing may use a config afterwards. */
    void (*stop)(void);
    /** @brief From the first call on, it tells about changes with platform_shell_appearance_changed, from inside update. */
    PLATFORM_APPEARANCE (*appearance_get)(void);
    /** @brief 0: it has all kinds of dialogs. */
    b8 (*dialog_has)(E_PLATFORM_FILE_DIALOG kind);
} PLATFORM_SHELL_BACKEND;

/**
 * @brief A file dialog that the program draws itself: ywmaa_ui has one. All on the main thread. It answers with
 * platform_shell_dialog_answered, from inside update.
 */
typedef struct PLATFORM_OWN_DIALOG {
    /** @brief config stays valid until it has answered, or close. */
    b8 (*open)(u32 request, const PLATFORM_FILE_DIALOG_CONFIG* config);
    /** @brief It was cancelled, and doesn't answer any more. */
    void (*close)(u32 request);
    void (*update)(void);
} PLATFORM_OWN_DIALOG;
/** @brief 0: there is none any more, and those that are open are cancelled. */
YAPI void platform_shell_own_dialog_set(const PLATFORM_OWN_DIALOG* own);

/** @brief 0: this platform has nothing of it. */
const PLATFORM_SHELL_BACKEND* platform_shell_backend_get(void);
/** @brief For tests. */
YAPI void platform_shell_backend_set(const PLATFORM_SHELL_BACKEND* backend);

/** @param paths One after another, each with its 0. */
YAPI void platform_shell_dialog_answered(u32 request, E_PLATFORM_FILE_DIALOG_RESULT result, const char* paths, u32 count);
/** @brief Whether the program still waits for the answer. If not, there is no use in making one. */
YAPI b8 platform_shell_dialog_is_waited_for(u32 request);
/** @brief An answer to a dialog from before the program was ended and started again. */
YAPI void platform_shell_dialog_answered_late(u32 purpose, E_PLATFORM_FILE_DIALOG_RESULT result, const char* paths, u32 count);
/** @brief The system can't show it after all. It goes to the program's own dialog, if there is one. */
YAPI void platform_shell_dialog_unavailable(u32 request);
YAPI void platform_shell_notification_event(u32 id, E_PLATFORM_NOTIFICATION_EVENT event);
/** @param item 0: the icon itself. */
YAPI void platform_shell_tray_event(u32 item);
YAPI void platform_shell_support_changed(void);
YAPI void platform_shell_appearance_changed(void);
/** @brief A copy in one block, for another thread. Free it with free(). */
YAPI PLATFORM_TRAY_CONFIG* platform_shell_tray_copy(const PLATFORM_TRAY_CONFIG* config);
//END For the engine and the platform layers
