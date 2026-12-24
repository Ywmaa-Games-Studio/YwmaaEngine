#include "input/input_stream.h"

#include "core/logger.h"
#include "core/ymemory.h"
#include "input/input_record.h"
#include "io/filesystem.h"

// All supported platforms are little-endian, so values are stored as they are in memory.

#define INPUT_RECORDING_MAGIC 0x504E4959  // "YINP"
#define INPUT_RECORDING_VERSION 1

typedef struct INPUT_RECORDING_HEADER {
    u32 magic;
    u32 version;
    u64 size;
    u64 tick_count;
    u64 first_tick;
} INPUT_RECORDING_HEADER;

void input_stream_write(INPUT_WRITER* writer, const void* bytes, u64 size) {
    if (writer->size + size > writer->capacity) {
        u64 capacity = writer->capacity ? writer->capacity * 2 : 4096;
        while (capacity < writer->size + size) capacity *= 2;
        u8* data = yallocate_aligned(capacity, 8, MEMORY_TAG_ARRAY);
        if (writer->data) {
            ycopy_memory(data, writer->data, writer->size);
            yfree(writer->data);
        }
        writer->data = data;
        writer->capacity = capacity;
    }
    ycopy_memory(writer->data + writer->size, bytes, size);
    writer->size += size;
}

void input_stream_write_u8(INPUT_WRITER* writer, u8 value) {
    input_stream_write(writer, &value, 1);
}

void input_stream_read(INPUT_READER* reader, void* out_bytes, u64 size) {
    if (reader->failed || size > reader->size - reader->offset) {
        reader->failed = true;
        yzero_memory(out_bytes, size);
        return;
    }
    ycopy_memory(out_bytes, reader->data + reader->offset, size);
    reader->offset += size;
}

u8 input_stream_read_u8(INPUT_READER* reader) {
    u8 value = 0;
    input_stream_read(reader, &value, 1);
    return value;
}

void input_recording_destroy(INPUT_RECORDING* recording) {
    if (!recording) return;
    if (recording->data) yfree(recording->data);
    yzero_memory(recording, sizeof(INPUT_RECORDING));
}

b8 input_recording_save(const INPUT_RECORDING* recording, const char* path) {
    if (!recording || !recording->data || !path) return false;
    FILE_HANDLE file;
    if (!filesystem_open(path, FILE_MODE_WRITE, true, &file)) return false;
    INPUT_RECORDING_HEADER header = {INPUT_RECORDING_MAGIC, INPUT_RECORDING_VERSION, recording->size, recording->tick_count, recording->first_tick};
    u64 written = 0;
    b8 ok = filesystem_write(&file, sizeof(header), &header, &written) &&
            filesystem_write(&file, recording->size, recording->data, &written);
    filesystem_close(&file);
    if (!ok) PRINT_ERROR("input_recording_save: failed to write '%s'.", path);
    return ok;
}

b8 input_recording_load(const char* path, INPUT_RECORDING* out_recording) {
    if (!path || !out_recording) return false;
    yzero_memory(out_recording, sizeof(INPUT_RECORDING));
    FILE_HANDLE file;
    if (!filesystem_open(path, FILE_MODE_READ, true, &file)) return false;

    INPUT_RECORDING_HEADER header = {0};
    u64 file_size = 0, read = 0;
    b8 ok = filesystem_size(&file, &file_size) && filesystem_read(&file, sizeof(header), &header, &read) &&
            header.magic == INPUT_RECORDING_MAGIC && header.version == INPUT_RECORDING_VERSION &&
            header.size > 0 && header.size == file_size - sizeof(header);
    if (ok) {
        out_recording->data = yallocate_aligned(header.size, 8, MEMORY_TAG_ARRAY);
        out_recording->size = header.size;
        out_recording->tick_count = header.tick_count;
        out_recording->first_tick = header.first_tick;
        ok = filesystem_read(&file, header.size, out_recording->data, &read);
        if (!ok) input_recording_destroy(out_recording);
    }
    filesystem_close(&file);
    if (!ok) PRINT_ERROR("input_recording_load: '%s' is not an input recording of this version.", path);
    return ok;
}
