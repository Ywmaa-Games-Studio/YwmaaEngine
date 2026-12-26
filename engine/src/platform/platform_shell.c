#include "platform/platform_shell.h"

#include "core/event.h"
#include "io/file_filter.h"

#include <stdlib.h>
#include <string.h>

#define REQUESTS_MAX 16  // one per window

typedef struct REQUEST {
    u32 id;  // 0: free
    PLATFORM_FILE_DIALOG_CONFIG* config;
    b8 is_answered;  // the program knows, and only the system isn't done yet
    b8 is_own;
} REQUEST;

static struct {
    const PLATFORM_SHELL_BACKEND* backend;
    b8 is_backend_known;
    b8 is_used;  // the backend may have something to say
    const PLATFORM_OWN_DIALOG* own;
    REQUEST requests[REQUESTS_MAX];
    u32 last_id;
    // During EVENT_CODE_FILE_DIALOG.
    const char* paths;
    u32 path_count;
    char name[128];
} shell = {.name = "YwmaaEngine"};

#if defined(YPLATFORM_APPLE) || defined(YPLATFORM_ANDROID)
const PLATFORM_SHELL_BACKEND* platform_shell_backend_get(void) {
    return 0;
}
#endif

static const PLATFORM_SHELL_BACKEND* backend_get(void) {
    if (!shell.is_backend_known) platform_shell_backend_set(platform_shell_backend_get());
    return shell.backend;
}

void platform_shell_backend_set(const PLATFORM_SHELL_BACKEND* backend) {
    shell.backend = backend;
    shell.is_backend_known = true;
}

static u32 id_next(void) {
    if (++shell.last_id == 0) shell.last_id = 1;
    return shell.last_id;
}

//START Copies in one block
typedef struct PACKER {
    u8* memory;  // 0: only counts
    u64 size;
} PACKER;

static void* pack(PACKER* packer, const void* data, u64 size, u64 alignment) {
    packer->size = (packer->size + alignment - 1) & ~(alignment - 1);
    void* copy = packer->memory ? packer->memory + packer->size : 0;
    if (copy && size) memcpy(copy, data, size);
    packer->size += size;
    return copy;
}

static const char* pack_text(PACKER* packer, const char* text) {
    return text ? pack(packer, text, strlen(text) + 1, 1) : 0;
}

static PLATFORM_FILE_DIALOG_CONFIG* dialog_pack(PACKER* packer, const PLATFORM_FILE_DIALOG_CONFIG* config) {
    PLATFORM_FILE_DIALOG_CONFIG copy = *config;
    PLATFORM_FILE_DIALOG_CONFIG* packed = pack(packer, config, sizeof(*config), 8);
    PLATFORM_FILE_FILTER* filters = pack(packer, config->filters, sizeof(PLATFORM_FILE_FILTER) * config->filter_count, 8);
    for (u32 i = 0; i < config->filter_count; ++i) {
        const PLATFORM_FILE_FILTER filter = {pack_text(packer, config->filters[i].name), pack_text(packer, config->filters[i].patterns)};
        if (filters) filters[i] = filter;
    }
    copy.filters = filters;
    copy.title = pack_text(packer, config->title);
    copy.folder = pack_text(packer, config->folder);
    copy.file_name = pack_text(packer, config->file_name);
    if (packed) *packed = copy;
    return packed;
}

static PLATFORM_TRAY_CONFIG* tray_pack(PACKER* packer, const PLATFORM_TRAY_CONFIG* config) {
    PLATFORM_TRAY_CONFIG copy = *config;
    PLATFORM_TRAY_CONFIG* packed = pack(packer, config, sizeof(*config), 8);
    PLATFORM_TRAY_ITEM* items = pack(packer, config->items, sizeof(PLATFORM_TRAY_ITEM) * config->item_count, 8);
    for (u32 i = 0; i < config->item_count; ++i) {
        const char* text = pack_text(packer, config->items[i].text);
        if (items) items[i].text = text;
    }
    copy.items = items;
    copy.tooltip = pack_text(packer, config->tooltip);
    copy.icon = config->icon ? pack(packer, config->icon, (u64)config->icon_width * config->icon_height * 4, 4) : 0;
    if (packed) *packed = copy;
    return packed;
}

PLATFORM_TRAY_CONFIG* platform_shell_tray_copy(const PLATFORM_TRAY_CONFIG* config) {
    PACKER packer = {0};
    tray_pack(&packer, config);
    packer = (PACKER){.memory = malloc(packer.size)};
    return packer.memory ? tray_pack(&packer, config) : 0;
}
//END Copies in one block

static E_PLATFORM_SHELL_SUPPORT system_support_get(E_PLATFORM_SHELL_FEATURE feature) {
    const PLATFORM_SHELL_BACKEND* backend = backend_get();
    if (!backend || (u32)feature >= PLATFORM_SHELL_FEATURE_COUNT) return PLATFORM_SHELL_UNSUPPORTED;
    shell.is_used = true;
    return backend->support_get(feature);
}

E_PLATFORM_SHELL_SUPPORT platform_shell_support_get(E_PLATFORM_SHELL_FEATURE feature) {
    const E_PLATFORM_SHELL_SUPPORT support = system_support_get(feature);
    return support == PLATFORM_SHELL_UNSUPPORTED && feature == PLATFORM_SHELL_FILE_DIALOG && shell.own ? PLATFORM_SHELL_SUPPORTED : support;
}

//START File dialogs
b8 platform_file_dialog_has(E_PLATFORM_FILE_DIALOG kind) {
    if (platform_shell_support_get(PLATFORM_SHELL_FILE_DIALOG) == PLATFORM_SHELL_UNSUPPORTED) return false;
    if (shell.own || !shell.backend || !shell.backend->dialog_has) return true;
    return shell.backend->dialog_has(kind);
}

static REQUEST* request_find(u32 id) {
    for (u32 i = 0; i < REQUESTS_MAX && id; ++i) {
        if (shell.requests[i].id == id) return &shell.requests[i];
    }
    return 0;
}

static void request_event(u32 id, u32 purpose, E_PLATFORM_FILE_DIALOG_RESULT result, const char* paths, u32 count) {
    EVENT_CONTEXT context = {0};
    context.data.u32[0] = id;
    context.data.u32[1] = result;
    context.data.u32[2] = count;
    context.data.u32[3] = purpose;
    shell.paths = paths;
    shell.path_count = count;
    event_fire(EVENT_CODE_FILE_DIALOG, 0, context);
    shell.paths = 0;
    shell.path_count = 0;
}

static PLATFORM_WINDOW window_of(PLATFORM_WINDOW window) {
    return platform_window_equal(window, PLATFORM_WINDOW_NONE) ? platform_window_main_get() : window;
}

E_PLATFORM_ERROR_CODE platform_file_dialog_open(const PLATFORM_FILE_DIALOG_CONFIG* config, u32* out_request) {
    if (out_request) *out_request = 0;
    const b8 is_own = config->is_own || system_support_get(PLATFORM_SHELL_FILE_DIALOG) == PLATFORM_SHELL_UNSUPPORTED;
    if (is_own && !shell.own) return PLATFORM_ERROR_UNSUPPORTED;
    PLATFORM_FILE_DIALOG_CONFIG checked = *config;
    checked.window = window_of(config->window);
    if (checked.filter_count > PLATFORM_FILE_FILTERS_MAX) checked.filter_count = PLATFORM_FILE_FILTERS_MAX;
    if (!checked.filters) checked.filter_count = 0;
    if (checked.kind != PLATFORM_FILE_DIALOG_OPEN) checked.is_multiple = false;
    REQUEST* request = 0;
    for (u32 i = 0; i < REQUESTS_MAX; ++i) {
        REQUEST* at = &shell.requests[i];
        if (!at->id) {
            if (!request) request = at;
        } else if (!at->is_answered && platform_window_equal(at->config->window, checked.window)) {
            return PLATFORM_ERROR_LIMIT_REACHED;
        }
    }
    if (!request) return PLATFORM_ERROR_LIMIT_REACHED;
    PACKER packer = {0};
    dialog_pack(&packer, &checked);
    packer = (PACKER){.memory = malloc(packer.size)};
    if (!packer.memory) return PLATFORM_ERROR_UNKNOWN;
    *request = (REQUEST){.id = id_next(), .config = dialog_pack(&packer, &checked), .is_own = is_own};
    if (!(is_own ? shell.own->open : shell.backend->dialog_open)(request->id, request->config)) {
        free(request->config);
        *request = (REQUEST){0};
        return PLATFORM_ERROR_UNKNOWN;
    }
    if (out_request) *out_request = request->id;
    return PLATFORM_ERROR_SUCCESS;
}

void platform_file_dialog_cancel(u32 id) {
    REQUEST* request = request_find(id);
    if (!request || request->is_answered) return;
    if (request->is_own) {
        shell.own->close(id);
        platform_shell_dialog_answered(id, PLATFORM_FILE_DIALOG_CANCELLED, 0, 0);
        return;
    }
    request->is_answered = true;
    const u32 purpose = request->config->purpose;
    shell.backend->dialog_cancel(id);
    request_event(id, purpose, PLATFORM_FILE_DIALOG_CANCELLED, 0, 0);
}

void platform_shell_dialog_answered(u32 id, E_PLATFORM_FILE_DIALOG_RESULT result, const char* paths, u32 count) {
    REQUEST* request = request_find(id);
    if (!request) return;
    const b8 is_answered = request->is_answered;
    const u32 purpose = request->config->purpose;
    free(request->config);
    *request = (REQUEST){0};
    if (is_answered) return;
    if (result == PLATFORM_FILE_DIALOG_CHOSEN && !count) result = PLATFORM_FILE_DIALOG_CANCELLED;
    if (result != PLATFORM_FILE_DIALOG_CHOSEN) count = 0;
    request_event(id, purpose, result, count ? paths : 0, count);
}

b8 platform_shell_dialog_is_waited_for(u32 id) {
    const REQUEST* request = request_find(id);
    return request && !request->is_answered;
}

void platform_shell_dialog_answered_late(u32 purpose, E_PLATFORM_FILE_DIALOG_RESULT result, const char* paths, u32 count) {
    if (result != PLATFORM_FILE_DIALOG_CHOSEN) count = 0;
    request_event(id_next(), purpose, result, count ? paths : 0, count);
}

void platform_shell_dialog_unavailable(u32 id) {
    REQUEST* request = request_find(id);
    if (request && !request->is_answered && !request->is_own && shell.own) {
        request->is_own = true;
        if (shell.own->open(id, request->config)) return;
    }
    platform_shell_dialog_answered(id, PLATFORM_FILE_DIALOG_FAILED, 0, 0);
}

void platform_shell_own_dialog_set(const PLATFORM_OWN_DIALOG* own) {
    for (u32 i = 0; i < REQUESTS_MAX && !own; ++i) {
        if (shell.requests[i].id && shell.requests[i].is_own) platform_file_dialog_cancel(shell.requests[i].id);
    }
    shell.own = own;
}

const char* platform_file_dialog_path_get(u32 index) {
    if (index >= shell.path_count) return 0;
    const char* path = shell.paths;
    while (index--) path += strlen(path) + 1;
    return path;
}

b8 platform_file_filter_matches(const char* patterns, const char* name) {
    return file_filter_matches(patterns, name);
}
//END File dialogs

//START Notifications
E_PLATFORM_ERROR_CODE platform_notification_show(const PLATFORM_NOTIFICATION* notification, u32* out_id) {
    if (out_id) *out_id = 0;
    if (platform_shell_support_get(PLATFORM_SHELL_NOTIFICATION) == PLATFORM_SHELL_UNSUPPORTED) return PLATFORM_ERROR_UNSUPPORTED;
    const PLATFORM_NOTIFICATION checked = {notification->title ? notification->title : "", notification->text ? notification->text : "", notification->replaces};
    const u32 id = checked.replaces ? checked.replaces : id_next();
    if (!shell.backend->notification_show(id, &checked)) return PLATFORM_ERROR_UNKNOWN;
    if (out_id) *out_id = id;
    return PLATFORM_ERROR_SUCCESS;
}

void platform_notification_remove(u32 id) {
    if (shell.is_used && shell.backend && shell.backend->notification_remove && id) shell.backend->notification_remove(id);
}

void platform_shell_notification_event(u32 id, E_PLATFORM_NOTIFICATION_EVENT event) {
    EVENT_CONTEXT context = {0};
    context.data.u32[0] = id;
    context.data.u32[1] = event;
    event_fire(EVENT_CODE_NOTIFICATION, 0, context);
}
//END Notifications

//START Tray
E_PLATFORM_ERROR_CODE platform_tray_set(const PLATFORM_TRAY_CONFIG* config) {
    const PLATFORM_SHELL_BACKEND* backend = backend_get();
    if (!backend || !backend->tray_set) return PLATFORM_ERROR_UNSUPPORTED;
    if (config->icon && (!config->icon_width || !config->icon_height || config->icon_width > PLATFORM_TRAY_ICON_MAX || config->icon_height > PLATFORM_TRAY_ICON_MAX)) {
        return PLATFORM_ERROR_LIMIT_REACHED;
    }
    if (config->items && config->item_count > PLATFORM_TRAY_ITEMS_MAX) return PLATFORM_ERROR_LIMIT_REACHED;
    PLATFORM_TRAY_CONFIG checked = *config;
    if (!checked.items) checked.item_count = 0;
    if (!checked.icon) checked.icon_width = checked.icon_height = 0;
    shell.is_used = true;
    return backend->tray_set(&checked) ? PLATFORM_ERROR_SUCCESS : PLATFORM_ERROR_UNKNOWN;
}

void platform_tray_remove(void) {
    if (shell.is_used && shell.backend && shell.backend->tray_remove) shell.backend->tray_remove();
}

void platform_shell_tray_event(u32 item) {
    EVENT_CONTEXT context = {0};
    context.data.u32[0] = item;
    event_fire(EVENT_CODE_TRAY, 0, context);
}
//END Tray

//START Appearance
PLATFORM_APPEARANCE platform_appearance_get(void) {
    const PLATFORM_SHELL_BACKEND* backend = backend_get();
    if (!backend || !backend->appearance_get) return (PLATFORM_APPEARANCE){0};
    shell.is_used = true;
    return backend->appearance_get();
}

void platform_shell_appearance_changed(void) {
    event_fire(EVENT_CODE_APPEARANCE, 0, (EVENT_CONTEXT){0});
}
//END Appearance

//START For the engine and the platform layers
void platform_shell_name_set(const char* name) {
    if (!name || !*name) return;
    strncpy(shell.name, name, sizeof(shell.name) - 1);
}

const char* platform_shell_name_get(void) {
    return shell.name;
}

void platform_shell_support_changed(void) {
    event_fire(EVENT_CODE_SHELL_SUPPORT, 0, (EVENT_CONTEXT){0});
}

void platform_shell_update(void) {
    if (shell.own) shell.own->update();
    if (shell.is_used && shell.backend) shell.backend->update();
}

void platform_shell_window_closing(PLATFORM_WINDOW window) {
    for (u32 i = 0; i < REQUESTS_MAX; ++i) {
        const REQUEST* request = &shell.requests[i];
        if (!request->id || !platform_window_equal(request->config->window, window)) continue;
        const u32 id = request->id;
        const b8 is_own = request->is_own;
        platform_file_dialog_cancel(id);
        if (!is_own && shell.backend && shell.backend->window_closing) shell.backend->window_closing(id);
    }
}

void platform_shell_stop(void) {
    for (u32 i = 0; i < REQUESTS_MAX; ++i) {
        if (shell.requests[i].id && shell.requests[i].is_own) shell.own->close(shell.requests[i].id);
    }
    if (shell.is_used && shell.backend) shell.backend->stop();
    for (u32 i = 0; i < REQUESTS_MAX; ++i) free(shell.requests[i].config);
    memset(shell.requests, 0, sizeof(shell.requests));
    shell.is_used = shell.is_backend_known = false;
    shell.backend = 0;
}
//END For the engine and the platform layers
