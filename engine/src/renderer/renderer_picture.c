#include "renderer/renderer_picture.h"

#include "core/logger.h"
#include "core/ymemory.h"
#include "core/ystring.h"
#include "renderer/renderer_frontend.h"
#include "resources/image_png.h"

#if defined(YMEMORY_NO_THREADS) || defined(YPLATFORM_NONE) || (defined(YPLATFORM_WEB) && !defined(YJOB_WEB_THREADS))
#define PIC_LOAD_ACQUIRE(p) (*(p))
#define PIC_STORE_RELEASE(p, v) (*(p) = (v))
#else
#include <stdatomic.h>
#define PIC_LOAD_ACQUIRE(p) atomic_load_explicit((p), memory_order_acquire)
#define PIC_STORE_RELEASE(p, v) atomic_store_explicit((p), (v), memory_order_release)
#endif

#define PICTURE_MAX_EYES 2

typedef struct PICTURE_COPY {
    RENDER_BUFFER buffer;
    u32 width, height;
    b8 is_bgra;
    b8 is_copied;
} PICTURE_COPY;

#if defined(YMEMORY_NO_THREADS) || defined(YPLATFORM_NONE) || (defined(YPLATFORM_WEB) && !defined(YJOB_WEB_THREADS))
static b8 pending;
#else
static _Atomic b8 pending;
#endif
static char pending_path[512];
static u8 pending_eye_count;
static PICTURE_COPY copies[PICTURE_MAX_EYES];

b8 renderer_picture_save(const char* path) {
    // Flush any in-flight Render Thread frame so it cannot hijack the pending capture.
    renderer_render_thread_flush();
    if (PIC_LOAD_ACQUIRE(&pending) || !path || string_length(path) + 16 > sizeof(pending_path)) {
        return false;
    }
    string_ncopy(pending_path, path, sizeof(pending_path));
    PIC_STORE_RELEASE(&pending, true);
    return true;
}

b8 renderer_picture_is_pending(void) {
    return PIC_LOAD_ACQUIRE(&pending);
}

void renderer_picture_on_drawn(RENDERER_PLUGIN* plugin, u8 attachment_index, u8 eye, u8 eye_count) {
    if (!PIC_LOAD_ACQUIRE(&pending) || eye >= PICTURE_MAX_EYES) {
        return;
    }
    pending_eye_count = eye_count;
    PICTURE_COPY* copy = &copies[eye];
    yzero_memory(copy, sizeof(PICTURE_COPY));

    TEXTURE* window = plugin->window_attachment_get(plugin, attachment_index);
    if (!window) {
        return;
    }
    copy->width = window->width;
    copy->height = window->height;
    u64 size = (u64)renderer_picture_row_size(copy->width) * copy->height;
    if (!renderer_renderbuffer_create(RENDERBUFFER_TYPE_READ, size, false, &copy->buffer)) {
        return;
    }
    renderer_renderbuffer_bind(&copy->buffer, 0);
    copy->is_copied = plugin->window_picture_copy && plugin->window_picture_copy(plugin, attachment_index, eye, &copy->buffer, &copy->is_bgra);
    if (!copy->is_copied) {
        renderer_renderbuffer_destroy(&copy->buffer);
    }
}

static b8 picture_write(PICTURE_COPY* copy, const char* suffix) {
    u32 row_size = renderer_picture_row_size(copy->width);
    u64 size = (u64)row_size * copy->height;
    u8* rows = yallocate_aligned(size, 8, MEMORY_TAG_RENDERER);
    b8 ok = renderer_renderbuffer_read(&copy->buffer, 0, size, (void**)&rows);
    if (ok) {
        // Close the gaps at the ends of the rows. The target never gets ahead of the source.
        u8* out = rows;
        for (u32 y = 0; y < copy->height; ++y) {
            const u8* in = rows + (u64)y * row_size;
            for (u32 x = 0; x < copy->width; ++x, in += 4, out += 4) {
                u8 first = in[0], third = in[2];
                out[0] = copy->is_bgra ? third : first;
                out[1] = in[1];
                out[2] = copy->is_bgra ? first : third;
                out[3] = in[3];
            }
        }
        char path[sizeof(pending_path) + 16];
        string_format(path, "%s%s.png", pending_path, suffix);
        ok = image_png_write(path, copy->width, copy->height, rows, false);
    }
    yfree(rows);
    return ok;
}

void renderer_picture_on_submitted(RENDERER_PLUGIN* plugin) {
    if (!PIC_LOAD_ACQUIRE(&pending)) {
        return;
    }
    renderer_device_wait_idle();

    static const char* eye_suffixes[PICTURE_MAX_EYES] = {"_left", "_right"};
    u8 count = pending_eye_count == 0 ? 1 : YMIN(pending_eye_count, PICTURE_MAX_EYES);
    for (u8 i = 0; i < count; ++i) {
        b8 ok = copies[i].is_copied && picture_write(&copies[i], pending_eye_count == 0 ? "" : eye_suffixes[i]);
        if (copies[i].is_copied) {
            renderer_renderbuffer_destroy(&copies[i].buffer);
            copies[i].is_copied = false;
        }
        if (!ok) {
            PRINT_ERROR("Couldn't save the picture '%s'.", pending_path);
        }
    }
    // Clear pending LAST so Main Thread only sees pending==false after PNG write and buffer destroy finish.
    PIC_STORE_RELEASE(&pending, false);
}
