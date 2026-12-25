#include "platform/platform_drag_out.h"

#include "core/logger.h"

#include <stdlib.h>
#include <string.h>

// One block with all of it: the paths one after another, each with its 0, the list of URIs, and the text.
static char* block;
static u32 file_count;
static char *uris, *text;
static u32 uris_length, text_length;

static b8 is_full_path(const char* path) {
    if (!path) return false;
#ifdef YPLATFORM_WINDOWS
    const b8 has_drive = ((path[0] | 32) >= 'a' && (path[0] | 32) <= 'z') && path[1] == ':' && (path[2] == '\\' || path[2] == '/');
    return has_drive || (path[0] == '\\' && path[1] == '\\');
#else
    return path[0] == '/';
#endif
}

u32 platform_file_uri_encode(const char* path, u32 length, char* out_uri) {
    static const char digits[] = "0123456789ABCDEF";
    memcpy(out_uri, "file://", 7);
    u32 at = 7;
    for (u32 i = 0; i < length; ++i) {
        const u8 c = (u8)path[i];
        const b8 is_plain = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || (c && strchr("/-._~", c));
        if (is_plain) {
            out_uri[at++] = (char)c;
            continue;
        }
        out_uri[at++] = '%';
        out_uri[at++] = digits[c >> 4];
        out_uri[at++] = digits[c & 15];
    }
    out_uri[at] = 0;
    return at;
}

b8 platform_drag_out_keep(const PLATFORM_DRAG_CONTENT* content) {
    if (!content || (!content->file_count && !(content->text && content->text[0]))) return false;
    u64 paths_size = 0;
    for (u32 i = 0; i < content->file_count; ++i) {
        if (!is_full_path(content->files[i])) {
            PRINT_WARNING("Dragging out: '%s' isn't a full path.", content->files[i] ? content->files[i] : "");
            return false;
        }
        paths_size += strlen(content->files[i]) + 1;
    }
    const u64 text_size = content->text ? strlen(content->text) + 1 : 1;
    // A letter becomes at most three, and each line has "file://" and its end.
    const u64 size = paths_size * 4 + (u64)content->file_count * 10 + text_size + 1;
    if (size > 0x7FFFFFFF) return false;
    char* made = malloc(size);
    if (!made) return false;
    free(block);
    block = made;
    file_count = content->file_count;
    char* at = block;
    for (u32 i = 0; i < file_count; ++i) {
        const u64 length = strlen(content->files[i]) + 1;
        memcpy(at, content->files[i], length);
        at += length;
    }
    uris = at;
    for (u32 i = 0; i < file_count; ++i) {
        at += platform_file_uri_encode(content->files[i], (u32)strlen(content->files[i]), at);
        *at++ = '\r';
        *at++ = '\n';
    }
    uris_length = (u32)(at - uris);
    *at++ = 0;
    text = at;
    text_length = (u32)(text_size - 1);
    if (text_length) memcpy(text, content->text, text_length);
    text[text_length] = 0;
    return true;
}

u32 platform_drag_out_file_count(void) {
    return file_count;
}

const char* platform_drag_out_file_get(u32 index) {
    if (index >= file_count) return 0;
    const char* path = block;
    while (index--) path += strlen(path) + 1;
    return path;
}

const char* platform_drag_out_uris(u32* out_length) {
    *out_length = uris_length;
    return uris_length ? uris : 0;
}

const char* platform_drag_out_text(u32* out_length) {
    *out_length = text_length;
    return text_length ? text : 0;
}
