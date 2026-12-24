#include "resources/image_png.h"

#include "core/logger.h"
#include "core/ymemory.h"
#include "io/filesystem.h"

// The most bytes a block of uncompressed data can have.
#define PNG_BLOCK_MAX 65535u

typedef struct PNG_WRITER {
    u8* bytes;
    u64 length;
    u64 chunk_start;  // where the open chunk's type begins, which is what its checksum covers
} PNG_WRITER;

static void png_u32(PNG_WRITER* w, u32 value) {
    w->bytes[w->length++] = (u8)(value >> 24);
    w->bytes[w->length++] = (u8)(value >> 16);
    w->bytes[w->length++] = (u8)(value >> 8);
    w->bytes[w->length++] = (u8)value;
}

static void png_bytes(PNG_WRITER* w, const void* data, u64 size) {
    ycopy_memory(w->bytes + w->length, data, size);
    w->length += size;
}

static void png_chunk_begin(PNG_WRITER* w, const char* type, u32 size) {
    png_u32(w, size);
    w->chunk_start = w->length;
    png_bytes(w, type, 4);
}

static void png_chunk_end(PNG_WRITER* w) {
    u32 table[256];
    for (u32 i = 0; i < 256; ++i) {
        u32 value = i;
        for (u32 bit = 0; bit < 8; ++bit) {
            value = (value & 1) ? 0xEDB88320u ^ (value >> 1) : value >> 1;
        }
        table[i] = value;
    }
    u32 crc = 0xFFFFFFFFu;
    for (u64 i = w->chunk_start; i < w->length; ++i) {
        crc = table[(crc ^ w->bytes[i]) & 0xFF] ^ (crc >> 8);
    }
    png_u32(w, crc ^ 0xFFFFFFFFu);
}

b8 image_png_write(const char* path, u32 width, u32 height, const u8* rgba, b8 with_alpha) {
    if (!path || !rgba || width == 0 || height == 0) {
        return false;
    }

    // Every row starts with a byte for its filter (0 = none).
    u32 channels = with_alpha ? 4 : 3;
    u64 row_size = 1 + (u64)width * channels;
    u64 raw_size = row_size * height;
    u64 block_count = (raw_size + PNG_BLOCK_MAX - 1) / PNG_BLOCK_MAX;
    u64 data_size = 2 + block_count * 5 + raw_size + 4;
    if (data_size > 0x7FFFFFFFu) {
        PRINT_ERROR("image_png_write: a picture of %ux%u is too large.", width, height);
        return false;
    }

    u64 capacity = data_size + 128;
    PNG_WRITER w = {.bytes = yallocate_aligned(capacity, 8, MEMORY_TAG_ARRAY)};
    u8* raw = yallocate_aligned(raw_size, 8, MEMORY_TAG_ARRAY);

    u8* out = raw;
    const u8* in = rgba;
    for (u32 y = 0; y < height; ++y) {
        *out++ = 0;
        for (u32 x = 0; x < width; ++x, in += 4) {
            for (u32 c = 0; c < channels; ++c) {
                *out++ = in[c];
            }
        }
    }

    static const u8 signature[8] = {0x89, 'P', 'N', 'G', '\r', '\n', 0x1A, '\n'};
    png_bytes(&w, signature, sizeof(signature));

    png_chunk_begin(&w, "IHDR", 13);
    png_u32(&w, width);
    png_u32(&w, height);
    // 8 bits per channel, RGB or RGBA, then the only values PNG has for compression and filters, not interlaced.
    const u8 header[5] = {8, with_alpha ? 6 : 2, 0, 0, 0};
    png_bytes(&w, header, sizeof(header));
    png_chunk_end(&w);

    // A zlib stream of uncompressed blocks.
    png_chunk_begin(&w, "IDAT", (u32)data_size);
    const u8 zlib_header[2] = {0x78, 0x01};
    png_bytes(&w, zlib_header, sizeof(zlib_header));
    for (u64 offset = 0; offset < raw_size; offset += PNG_BLOCK_MAX) {
        u32 size = (u32)YMIN(raw_size - offset, PNG_BLOCK_MAX);
        const u8 block[5] = {offset + size == raw_size, (u8)size, (u8)(size >> 8), (u8)~size, (u8)(~size >> 8)};
        png_bytes(&w, block, sizeof(block));
        png_bytes(&w, raw + offset, size);
    }
    u32 a = 1, b = 0;
    for (u64 i = 0; i < raw_size; ++i) {
        a = (a + raw[i]) % 65521u;
        b = (b + a) % 65521u;
    }
    png_u32(&w, (b << 16) | a);
    png_chunk_end(&w);

    png_chunk_begin(&w, "IEND", 0);
    png_chunk_end(&w);

    FILE_HANDLE file = {0};
    u64 written = 0;
    b8 ok = filesystem_open(path, FILE_MODE_WRITE, true, &file);
    if (ok) {
        ok = filesystem_write(&file, w.length, w.bytes, &written) && written == w.length;
        filesystem_close(&file);
    }
    if (!ok) {
        PRINT_ERROR("Couldn't write the picture '%s'.", path);
    }
    yfree(raw);
    yfree(w.bytes);
    return ok;
}
