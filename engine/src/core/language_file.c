// Language files of the program. Not in the UI's library, because it needs the engine.
#include "language.h"

#include "core/logger.h"
#include "core/ymemory.h"
#include "core/ystring.h"
#include "resources/resource_types.h"
#include "systems/resource_system.h"

static struct {
    LANGUAGE language;
    void* memory;
    u64 size;
} files[LANGUAGE_MAX_COUNT];
static u32 file_count;

b8 language_file_load(const char* code) {
    char name[64];
    if (!code || string_length(code) > 16) return false;
    string_format(name, "languages/%s.lang", code);
    RESOURCE resource = {0};
    if (!resource_system_load(name, RESOURCE_TYPE_TEXT, 0, &resource)) return false;
    const u64 size = language_parse_size(resource.data, resource.data_size);
    void* memory = yallocate_aligned(size, 8, MEMORY_TAG_STRING);
    LANGUAGE language = {0};
    b8 is_good = memory && language_parse(resource.data, resource.data_size, memory, &language);
    resource_system_unload(&resource);
    if (is_good && !strings_equal(language.code, code)) {
        PRINT_ERROR("Language: %s says it is '%s'.", name, language.code);
        is_good = false;
    }
    u32 index = 0;
    while (index < file_count && !strings_equal(files[index].language.code, code)) index++;
    if (is_good && index < LANGUAGE_MAX_COUNT) {
        const LANGUAGE before = files[index].language;
        files[index].language = language;
        is_good = language_add(&files[index].language);
        if (!is_good) files[index].language = before;
    } else {
        is_good = false;
    }
    if (!is_good) {
        if (memory) yfree(memory);
        return false;
    }
    if (index == file_count) file_count++;
    else yfree(files[index].memory);
    files[index].memory = memory;
    files[index].size = size;
    return true;
}

void language_files_unload(void) {
    language_remove_all();
    for (u32 i = 0; i < file_count; ++i) yfree(files[i].memory);
    yzero_memory(files, sizeof(files));
    file_count = 0;
}
