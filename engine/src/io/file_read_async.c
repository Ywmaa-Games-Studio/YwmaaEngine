// filesystem_read_async: a thread that reads one request after the other, and ends when there are none.
#include "core/event.h"
#include "core/logger.h"
#include "core/ymutex.h"
#include "core/ythread.h"
#include "io/filesystem.h"
#include "io/file_read_async.h"

#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define PIECE_SIZE (4u * 1024 * 1024)

// From malloc, as is everything here: a disk that doesn't answer may keep the thread for longer than the engine lives.
typedef struct READ {
    struct READ* next;
    u32 id;
    u64 offset, size, done;
    void* out;  // only touched with the lock held, and not after it was cancelled
    b8 is_cancelled, is_failed;
    char path[];
} READ;

static struct {
    YMUTEX mutex;
    b8 is_started;
    b8 is_thread_running;
    READ* waiting;  // the first one is being read
    READ* ended;    // the newest first
    _Atomic u32 has_ended;
    u32 last_id;
} reads;

static b8 stream_seek(void* file, u64 offset) {
#ifdef _WIN32
    return _fseeki64(file, (i64)offset, SEEK_SET) == 0;
#else
    return fseeko(file, (off_t)offset, SEEK_SET) == 0;
#endif
}

// False if it couldn't be read.
static b8 read_run(READ* read, FILE_HANDLE* file, u8* piece) {
    if (!stream_seek(file->handle, read->offset)) return false;
    while (read->done < read->size) {
        const u64 left = read->size - read->done;
        const u64 wanted = left < PIECE_SIZE ? left : PIECE_SIZE;
        const u64 got = fread(piece, 1, wanted, file->handle);
        ymutex_lock(&reads.mutex);
        const b8 is_cancelled = read->is_cancelled;
        if (!is_cancelled) memcpy((u8*)read->out + read->done, piece, got);
        ymutex_unlock(&reads.mutex);
        if (is_cancelled) return true;
        read->done += got;
        if (got < wanted) return !ferror((FILE*)file->handle);
    }
    return true;
}

static u32 reader_run(void* unused) {
    u8* piece = malloc(PIECE_SIZE);
    FILE_HANDLE file = {0};
    char* open_path = 0;
    ymutex_lock(&reads.mutex);
    while (reads.waiting) {
        READ* read = reads.waiting;
        const b8 is_cancelled = read->is_cancelled;
        ymutex_unlock(&reads.mutex);
        b8 is_read = is_cancelled;
        if (!is_cancelled && piece) {
            // Several pieces of the same file, one after the other, open it once.
            if (!open_path || strcmp(open_path, read->path) != 0) {
                filesystem_close(&file);
                free(open_path);
                open_path = 0;
                if (filesystem_open(read->path, FILE_MODE_READ, true, &file)) open_path = strdup(read->path);
            }
            if (open_path) is_read = read_run(read, &file, piece);
        }
        ymutex_lock(&reads.mutex);
        read->is_failed = !is_read;
        reads.waiting = read->next;
        if (read->is_cancelled) {
            free(read);
        } else {
            read->next = reads.ended;
            reads.ended = read;
            atomic_store(&reads.has_ended, 1);
        }
        if (reads.waiting) continue;
        // Closing may take a while, and there may be new ones after it.
        ymutex_unlock(&reads.mutex);
        filesystem_close(&file);
        free(open_path);
        open_path = 0;
        ymutex_lock(&reads.mutex);
    }
    reads.is_thread_running = false;
    ymutex_unlock(&reads.mutex);
    free(piece);
    return 0;
}

b8 filesystem_read_async(const char* path, u64 offset, u64 size, void* out, u32* out_request) {
    if (out_request) *out_request = 0;
    if (!path || !out) return false;
    if (!reads.is_started) reads.is_started = ymutex_create(&reads.mutex);
    const u64 length = strlen(path) + 1;
    READ* read = reads.is_started ? malloc(sizeof(READ) + length) : 0;
    if (!read) return false;
    *read = (READ){.offset = offset, .size = size, .out = out};
    memcpy(read->path, path, length);
    ymutex_lock(&reads.mutex);
    if (++reads.last_id == 0) reads.last_id = 1;
    read->id = reads.last_id;
    READ** end = &reads.waiting;
    while (*end) end = &(*end)->next;
    *end = read;
    if (!reads.is_thread_running) {
        YTHREAD thread = {0};
        reads.is_thread_running = ythread_create(reader_run, 0, false, &thread);
        if (reads.is_thread_running) ythread_detach(&thread);
    }
    const b8 is_running = reads.is_thread_running;
    if (!is_running) *end = 0;
    if (is_running && out_request) *out_request = read->id;
    ymutex_unlock(&reads.mutex);
    if (!is_running) free(read);
    return is_running;
}

void filesystem_read_cancel(u32 request) {
    if (!reads.is_started || !request) return;
    ymutex_lock(&reads.mutex);
    for (READ* read = reads.waiting; read; read = read->next) {
        if (read->id == request) read->is_cancelled = true;
    }
    for (READ* read = reads.ended; read; read = read->next) {
        if (read->id == request) read->is_cancelled = true;
    }
    ymutex_unlock(&reads.mutex);
}

void file_reads_update(void) {
    if (!atomic_load_explicit(&reads.has_ended, memory_order_relaxed)) return;
    for (;;) {
        // One at a time: an answer may cancel another one. The oldest is the last.
        ymutex_lock(&reads.mutex);
        READ** at = &reads.ended;
        while (*at && (*at)->next) at = &(*at)->next;
        READ* read = *at;
        *at = 0;
        if (!read) atomic_store(&reads.has_ended, 0);
        ymutex_unlock(&reads.mutex);
        if (!read) return;
        if (!read->is_cancelled) {
            EVENT_CONTEXT context = {0};
            context.data.u32[0] = read->id;
            context.data.u32[1] = !read->is_failed;
            context.data.u64[1] = read->done;
            event_fire(EVENT_CODE_FILE_READ, 0, context);
        }
        free(read);
    }
}

void file_reads_stop(void) {
    if (!reads.is_started) return;
    ymutex_lock(&reads.mutex);
    for (READ* read = reads.waiting; read; read = read->next) read->is_cancelled = true;
    READ* ended = reads.ended;
    reads.ended = 0;
    atomic_store(&reads.has_ended, 0);
    ymutex_unlock(&reads.mutex);
    while (ended) {
        READ* next = ended->next;
        free(ended);
        ended = next;
    }
}
