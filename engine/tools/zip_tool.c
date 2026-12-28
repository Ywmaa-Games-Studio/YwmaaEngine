// Host-side stored ZIP creator (zero external deps): zip_tool <out.zip> <src=entry_name> ...
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static uint32_t crc32_ieee(const uint8_t* data, size_t len) {
    uint32_t crc = 0xFFFFFFFFu;
    for (size_t i = 0; i < len; ++i) {
        crc ^= data[i];
        for (int b = 0; b < 8; ++b) crc = (crc >> 1) ^ (0xEDB88320u & (uint32_t)(-(int32_t)(crc & 1u)));
    }
    return ~crc;
}

static void wr16(FILE* f, uint16_t v) { uint8_t b[2] = {(uint8_t)v, (uint8_t)(v >> 8)}; fwrite(b, 1, 2, f); }
static void wr32(FILE* f, uint32_t v) { uint8_t b[4] = {(uint8_t)v, (uint8_t)(v >> 8), (uint8_t)(v >> 16), (uint8_t)(v >> 24)}; fwrite(b, 1, 4, f); }

typedef struct ENTRY {
    const char* name;
    uint32_t crc;
    uint32_t size;
    uint32_t offset;
} ENTRY;

int main(int argc, char** argv) {
    if (argc < 3) {
        fprintf(stderr, "Usage: zip_tool <out.zip> <src=entry_name> ...\n");
        return 1;
    }
    FILE* out = fopen(argv[1], "wb");
    if (!out) {
        fprintf(stderr, "Failed to open '%s'\n", argv[1]);
        return 1;
    }
    int count = argc - 2;
    ENTRY* entries = calloc((size_t)count, sizeof(ENTRY));
    if (!entries) { fclose(out); return 1; }

    for (int i = 0; i < count; ++i) {
        char* eq = strchr(argv[i + 2], '=');
        if (!eq) { fprintf(stderr, "Expected src=entry_name, got '%s'\n", argv[i + 2]); return 1; }
        *eq = 0;
        const char* src = argv[i + 2];
        const char* name = eq + 1;
        FILE* f = fopen(src, "rb");
        if (!f) { fprintf(stderr, "Failed to read '%s'\n", src); return 1; }
        fseek(f, 0, SEEK_END);
        long sz = ftell(f);
        fseek(f, 0, SEEK_SET);
        uint8_t* buf = sz > 0 ? malloc((size_t)sz) : 0;
        if (sz > 0 && (!buf || fread(buf, 1, (size_t)sz, f) != (size_t)sz)) { fprintf(stderr, "Read error '%s'\n", src); return 1; }
        fclose(f);

        uint16_t nlen = (uint16_t)strlen(name);
        uint32_t crc = buf ? crc32_ieee(buf, (size_t)sz) : 0;
        uint32_t off = (uint32_t)ftell(out);
        entries[i] = (ENTRY){name, crc, (uint32_t)sz, off};

        wr32(out, 0x04034b50u); wr16(out, 20); wr16(out, 0); wr16(out, 0);
        wr16(out, 0); wr16(out, 0); wr32(out, crc); wr32(out, (uint32_t)sz);
        wr32(out, (uint32_t)sz); wr16(out, nlen); wr16(out, 0);
        fwrite(name, 1, nlen, out);
        if (buf) { fwrite(buf, 1, (size_t)sz, out); free(buf); }
    }

    uint32_t cd_off = (uint32_t)ftell(out);
    for (int i = 0; i < count; ++i) {
        uint16_t nlen = (uint16_t)strlen(entries[i].name);
        wr32(out, 0x02014b50u); wr16(out, 20); wr16(out, 20); wr16(out, 0); wr16(out, 0);
        wr16(out, 0); wr16(out, 0); wr32(out, entries[i].crc); wr32(out, entries[i].size);
        wr32(out, entries[i].size); wr16(out, nlen); wr16(out, 0); wr16(out, 0);
        wr16(out, 0); wr16(out, 0); wr32(out, 0); wr32(out, entries[i].offset);
        fwrite(entries[i].name, 1, nlen, out);
    }
    uint32_t cd_size = (uint32_t)ftell(out) - cd_off;
    wr32(out, 0x06054b50u); wr16(out, 0); wr16(out, 0); wr16(out, (uint16_t)count);
    wr16(out, (uint16_t)count); wr32(out, cd_size); wr32(out, cd_off); wr16(out, 0);

    free(entries);
    fclose(out);
    return 0;
}
