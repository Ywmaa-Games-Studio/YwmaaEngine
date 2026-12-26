#include "asset_cooker.h"

#include "assets/asset_cook_model.h"
#include "assets/asset_cook_texture.h"
#include "assets/asset_import.h"
#include "core/logger.h"
#include "core/ymemory.h"
#include "core/ymutex.h"
#include "data_structures/darray.h"
#include "io/filesystem.h"
#include "platform/platform.h"

#include <stdio.h>
#include <string.h>

#define IMPORTER_MAX 16
// Raise it when a picture gives another texture: another encoder, or other mipmaps.
#define TEXTURE_VERSION 1

struct ASSET_COOKER {
    ASSET_COOKER_CONFIG config;
    YMUTEX mutex;
    const ASSET_IMPORTER_PLUGIN* importers[IMPORTER_MAX];
    u32 importer_count;
};

// One file that is cooked.
typedef struct JOB {
    ASSET_COOKER* cooker;
    const char* path;
    ASSET_ID id;
    YTEXT* import;           // The .import file, or 0.
    COOKED_SOURCE* sources;  // darray
    char* texts;             // darray, their paths
} JOB;

//START Hashes
static u64 mix(u64 value) {
    value = (value ^ (value >> 32)) * 0xd6e8feb86659fd93ULL;
    value = (value ^ (value >> 32)) * 0xd6e8feb86659fd93ULL;
    return value ^ (value >> 32);
}

// Two different ones at once, 8 bytes at a time.
static COOKED_HASH hash_add(COOKED_HASH hash, const void* data, u64 size) {
    const u8* bytes = data;
    for (u64 i = 0; i < size; i += 8) {
        u64 word = 0;
        memcpy(&word, bytes + i, size - i < 8 ? size - i : 8);
        hash.lo = (hash.lo ^ word) * 0x100000001b3ULL;
        hash.lo ^= hash.lo >> 29;
        hash.hi = (hash.hi + word) * 0x9e3779b97f4a7c15ULL;
        hash.hi ^= hash.hi >> 32;
    }
    hash.lo ^= size;
    return (COOKED_HASH){mix(hash.lo), mix(hash.hi + hash.lo)};
}

static const COOKED_HASH hash_start = {0xcbf29ce484222325ULL, 0x84222325cbf29ce4ULL};

static b8 hash_same(COOKED_HASH a, COOKED_HASH b) {
    return a.lo == b.lo && a.hi == b.hi;
}

// The same ID each time for something that has none in a .import file. UUIDs of version 8 are for such numbers.
static ASSET_ID id_from_text(ASSET_ID base, const char* text) {
    COOKED_HASH hash = hash_add(hash_start, &base, sizeof(base));
    hash = hash_add(hash, text, strlen(text));
    return (ASSET_ID){.hi = (hash.hi & ~0xF000ULL) | 0x8000ULL, .lo = (hash.lo & ~(3ULL << 62)) | (2ULL << 62)};
}
//END Hashes

//START Sources
static COOKED_SOURCE source_look(const char* path, b8 is_read) {
    COOKED_SOURCE source = {0};
    if (!filesystem_file_info(path, &source.size, &source.modified)) return source;
    source.state = is_read ? COOKED_SOURCE_READ : COOKED_SOURCE_THERE;
    if (!is_read) return (COOKED_SOURCE){.state = COOKED_SOURCE_THERE};
    u64 size = 0;
    void* bytes = filesystem_read_file(path, &size);
    if (!bytes) return (COOKED_SOURCE){0};
    source.hash = hash_add(hash_start, bytes, size);
    yfree(bytes);
    return source;
}

static void source_add(void* user, const char* path, b8 is_read) {
    JOB* job = user;
    const u32 count = (u32)darray_length(job->sources);
    for (u32 i = 0; i < count; ++i) {
        COOKED_SOURCE* known = &job->sources[i];
        if (strcmp(job->texts + known->path, path) != 0) continue;
        if (is_read && known->state == COOKED_SOURCE_THERE) {
            const u32 place = known->path;
            *known = source_look(path, true);
            known->path = place;
        }
        return;
    }
    COOKED_SOURCE source = source_look(path, is_read);
    source.path = (u32)darray_length(job->texts);
    for (const char* c = path;; ++c) {
        const char letter = *c;
        darray_push(job->texts, letter);
        if (!letter) break;
    }
    darray_push(job->sources, source);
}

// Whether a source is as it was. Its times may differ although nothing else does, after a checkout for example.
// Times are in seconds, so those of a file that was cooked in the second of its last change say nothing.
static b8 source_is_same(const COOKED_SOURCE* source, const char* path, i64 cooked, COOKED_SOURCE* out_now) {
    u64 size = 0;
    i64 modified = 0;
    const b8 is_there = filesystem_file_info(path, &size, &modified);
    if (source->state != COOKED_SOURCE_READ) return is_there == (source->state == COOKED_SOURCE_THERE);
    if (!is_there || size != source->size) return false;
    if (modified && modified == source->modified && modified < cooked) return true;
    *out_now = source_look(path, true);
    return hash_same(out_now->hash, source->hash);
}

// So that the sources needn't be read again the next time.
static void times_write(const char* path, const COOKED_SOURCE* sources, u32 count) {
    u64 size = 0;
    u8* bytes = filesystem_read_file(path, &size);
    if (!bytes) return;
    if (size >= sizeof(COOKED_HEADER) + sizeof(COOKED_SOURCE) * (u64)count) {
        memcpy(bytes + sizeof(COOKED_HEADER), sources, sizeof(COOKED_SOURCE) * (u64)count);
        filesystem_write_file(path, bytes, size);
    }
    yfree(bytes);
}

static b8 is_unchanged(const ASSET_COOKER* cooker, u32 importer_version, const char* path) {
    COOKED_FILE file;
    if (!asset_cooked_open(path, true, &file)) return false;
    b8 result = file.header->target == (u32)cooker->config.target && file.header->importer_version == importer_version;
    b8 has_new_times = false;
    u64 cooked_size = 0;
    i64 cooked = 0;
    filesystem_file_info(path, &cooked_size, &cooked);
    COOKED_SOURCE* sources = darray_reserve(COOKED_SOURCE, file.header->source_count + 1);
    for (u32 i = 0; result && !cooker->config.is_app && i < file.header->source_count; ++i) {
        COOKED_SOURCE now = file.sources[i];
        result = source_is_same(&file.sources[i], asset_cooked_text(&file, file.sources[i].path), cooked, &now);
        now.path = file.sources[i].path;
        has_new_times = has_new_times || now.modified != file.sources[i].modified || (now.modified && now.modified >= cooked);
        darray_push(sources, now);
    }
    for (u32 i = 0; result && i < file.header->output_count; ++i) result = filesystem_exists(asset_cooked_text(&file, file.outputs[i]));
    if (result && has_new_times) times_write(path, sources, file.header->source_count);
    darray_destroy(sources);
    asset_cooked_close(&file);
    return result;
}

static COOKED_HASH key_make(const JOB* job, u32 importer_version) {
    const u32 versions[] = {ASSET_COOKED_VERSION, importer_version, job->cooker->config.target, 0};
    COOKED_HASH key = hash_add(hash_start, versions, sizeof(versions));
    const u32 count = (u32)darray_length(job->sources);
    for (u32 i = 0; i < count; ++i) {
        const COOKED_SOURCE* source = &job->sources[i];
        const char* path = job->texts + source->path;
        const u64 state = source->state;
        key = hash_add(key, path, strlen(path));
        key = hash_add(key, &state, sizeof(state));
        key = hash_add(key, &source->hash, sizeof(source->hash));
    }
    return key;
}
//END Sources

//START Cooking
static const ASSET_IMPORTER_PLUGIN* importer_find(const ASSET_COOKER* cooker, const char* name) {
    for (u32 i = 0; i < cooker->importer_count; ++i) {
        if (strcmp(cooker->importers[i]->name, name) == 0) return cooker->importers[i];
    }
    return 0;
}

static ASSET_ID part_id(void* user, const char* key) {
    const JOB* job = user;
    const YTEXT_SECTION* parts = job->import ? ytext_section(job->import, "sub_assets") : 0;
    const ASSET_ID id = parts ? ytext_get_id(&parts->values, key) : ASSET_ID_NONE;
    if (asset_id_is_valid(id)) return id;
    ASSET_INFO info;
    if (job->cooker->config.registry && asset_registry_find(job->cooker->config.registry, job->path, key, &info)) return info.id;
    return id_from_text(job->id, key);
}

static ASSET_ID file_id(const ASSET_COOKER* cooker, const char* path, YTEXT* import) {
    ASSET_INFO info;
    if (cooker->config.registry && asset_registry_find(cooker->config.registry, path, "", &info)) return info.id;
    const ASSET_ID id = import ? ytext_get_id(ytext_root(import), "id") : ASSET_ID_NONE;
    return asset_id_is_valid(id) ? id : id_from_text(ASSET_ID_NONE, path);
}

static const YTEXT_TABLE* section_values(YTEXT* text, const char* name) {
    const YTEXT_SECTION* section = text ? ytext_section(text, name) : 0;
    return section ? &section->values : 0;
}

static void settings_check(const char* import_path, const YTEXT_TABLE* settings, const char* what, const char* const* known, u32 known_count) {
    for (u32 i = 0; settings && i < settings->count; ++i) {
        b8 is_known = false;
        for (u32 k = 0; k < known_count; ++k) is_known = is_known || strcmp(settings->entries[i].key, known[k]) == 0;
        if (!is_known) PRINT_WARNING("'%s': %s have no setting '%s'.", import_path, what, settings->entries[i].key);
    }
}

static b8 job_cook(JOB* job, const ASSET_IMPORTER_PLUGIN* importer, const char* import_path, const char* out_path) {
    source_add(job, job->path, true);
    source_add(job, import_path, true);
    const YTEXT_TABLE* settings = section_values(job->import, "settings");
    static const char* const known[] = {"import_animations", "scale", "separate_parts"};
    settings_check(import_path, settings, "models", known, 3);

    ASSET_DOC doc;
    asset_doc_create(&doc);
    const ASSET_IMPORT_REQUEST request = {.path = job->path, .settings = settings, .source_add = source_add, .user = job};
    b8 result = importer->import(&request, &doc);
    f32 scale = (f32)ytext_get_f64(settings, "scale", 1.0);
    if (result && !(scale > 0.0f)) {
        PRINT_WARNING("'%s': scale has to be above 0.", import_path);
        scale = 1.0f;
    }
    if (result) {
        asset_doc_normalize(&doc, scale);
        const u32 count = (u32)darray_length(job->sources);
        const COOKED_HASH key = key_make(job, importer->version);
        const ASSET_COOK_MODEL model = {
            .doc = &doc, .source_name = job->path, .id = job->id, .target = job->cooker->config.target, .importer_version = importer->version,
            .has_separate_parts = ytext_get_b8(settings, "separate_parts", false), .key = key, .sources = job->sources, .source_texts = job->texts,
            .source_count = count, .overrides = section_values(job->import, "sub_asset_overrides"), .part_id = part_id, .user = job};
        result = asset_cook_model_write(&model, out_path);
    }
    asset_doc_destroy(&doc);
    return result;
}

// Removes what the file from before lists and the new one doesn't: parts that were separate, or that the model no longer has.
static void outputs_clean(const COOKED_FILE* before, const char* path) {
    COOKED_FILE now;
    if (!asset_cooked_open(path, true, &now)) return;
    for (u32 i = 0; i < before->header->output_count; ++i) {
        const char* output = asset_cooked_text(before, before->outputs[i]);
        b8 is_used = strncmp(output, ASSET_COOKED_MOUNT "://", sizeof(ASSET_COOKED_MOUNT "://") - 1) != 0;
        for (u32 n = 0; !is_used && n < now.header->output_count; ++n) is_used = strcmp(output, asset_cooked_text(&now, now.outputs[n])) == 0;
        if (!is_used && filesystem_exists(output)) filesystem_remove(output);
    }
    asset_cooked_close(&now);
}

// With the lock held.
static b8 model_cook(ASSET_COOKER* cooker, const char* path, const ASSET_FILE_TYPE* type, ASSET_COOK_RESULT* result) {
    const ASSET_IMPORTER_PLUGIN* importer = importer_find(cooker, type->importer);
    char import_path[VFS_PATH_MAX];
    if (!importer || !asset_import_path(path, import_path)) {
        PRINT_ERROR("'%s' is of a kind that no importer reads.", path);
        ++result->failed_count;
        return false;
    }
    JOB job = {.cooker = cooker, .path = path};
    ASSET_INFO info;
    const b8 is_known = cooker->config.registry && asset_registry_find(cooker->config.registry, path, "", &info);
    // The registry spares reading the file only to see that nothing has changed.
    if (!is_known && filesystem_exists(import_path)) job.import = ytext_load(import_path, false);
    job.id = is_known ? info.id : file_id(cooker, path, job.import);
    asset_cooked_path(job.id, ASSET_TYPE_MODEL, cooker->config.target, result->path);
    if (is_unchanged(cooker, importer->version, result->path)) {
        ++result->unchanged_count;
        ytext_destroy(job.import);
        return true;
    }

    PRINT_INFO("Cooking '%s'...", path);
    b8 ok = true;
    if (!job.import && filesystem_exists(import_path)) ok = (job.import = ytext_load(import_path, false)) != 0;
    job.sources = darray_create(COOKED_SOURCE);
    job.texts = darray_reserve(char, 1024);
    COOKED_FILE before;
    const b8 has_before = asset_cooked_open(result->path, true, &before);
    ok = ok && job_cook(&job, importer, import_path, result->path);
    if (ok && has_before) outputs_clean(&before, result->path);
    if (has_before) asset_cooked_close(&before);
    darray_destroy(job.sources);
    darray_destroy(job.texts);
    ytext_destroy(job.import);
    if (ok) {
        ++result->cooked_count;
        if (is_known) asset_registry_cooked_update(cooker->config.registry, job.id, cooker->config.target);
    } else {
        ++result->failed_count;
    }
    return ok;
}

// Whether a picture is part of a sky, whose pixels the CPU reads.
static b8 is_in_sky(ASSET_REGISTRY* registry, ASSET_ID id) {
    ASSET_ID users[32];
    const u32 count = YMIN(asset_registry_users(registry, id, users, 32), 32);
    for (u32 i = 0; i < count; ++i) {
        ASSET_INFO user;
        if (asset_registry_get(registry, users[i], &user) && user.type == ASSET_TYPE_SKY) return true;
    }
    return false;
}

static b8 texture_make(JOB* job, const char* import_path, u32 version, b8 is_in_sky, const char* out_path) {
    source_add(job, job->path, true);
    source_add(job, import_path, true);
    static const char* const known[] = {"usage"};
    const YTEXT_TABLE* settings = section_values(job->import, "settings");
    settings_check(import_path, settings, "textures", known, 1);
    const char* usage = ytext_get_string(settings, "usage", is_in_sky ? "picture" : "material");
    const b8 is_picture = strcmp(usage, "picture") == 0;
    if (!is_picture && strcmp(usage, "material") != 0) PRINT_WARNING("'%s': usage has to be \"material\" or \"picture\".", import_path);

    u64 size = 0;
    u8* bytes = filesystem_read_file(job->path, &size);
    if (!bytes) return false;
    const ASSET_COOK_TEXTURE texture = {
        .source_name = job->path, .bytes = bytes, .size = size, .is_picture = is_picture, .sources = job->sources, .source_texts = job->texts,
        .header = {.target = job->cooker->config.target, .importer_version = version, .id = job->id, .key = key_make(job, version), .source_count = (u32)darray_length(job->sources)}};
    const b8 result = asset_cook_texture_write(&texture, out_path, 0);
    yfree(bytes);
    return result;
}

// Needs no lock: two threads that make the same file write it one after the other, and it is the same.
static b8 texture_cook(ASSET_COOKER* cooker, const char* path, ASSET_COOK_RESULT* result) {
    char import_path[VFS_PATH_MAX];
    if (!asset_import_path(path, import_path)) return ++result->failed_count, false;
    JOB job = {.cooker = cooker, .path = path};
    ASSET_INFO info;
    const b8 is_known = cooker->config.registry && asset_registry_find(cooker->config.registry, path, "", &info);
    if (!is_known && filesystem_exists(import_path)) job.import = ytext_load(import_path, false);
    job.id = is_known ? info.id : file_id(cooker, path, job.import);
    asset_cooked_path(job.id, ASSET_TYPE_TEXTURE, cooker->config.target, result->path);
    // A sky that begins to use it, or stops, changes none of its sources.
    const b8 is_sky = is_known && is_in_sky(cooker->config.registry, info.id);
    const u32 version = TEXTURE_VERSION * 2 + is_sky;
    if (is_unchanged(cooker, version, result->path)) {
        ++result->unchanged_count;
        ytext_destroy(job.import);
        return true;
    }
    b8 ok = true;
    if (!job.import && filesystem_exists(import_path)) ok = (job.import = ytext_load(import_path, false)) != 0;
    job.sources = darray_create(COOKED_SOURCE);
    job.texts = darray_reserve(char, 1024);
    ok = ok && texture_make(&job, import_path, version, is_sky, result->path);
    darray_destroy(job.sources);
    darray_destroy(job.texts);
    ytext_destroy(job.import);
    if (!ok) return ++result->failed_count, false;
    ++result->cooked_count;
    if (is_known) asset_registry_cooked_update(cooker->config.registry, job.id, cooker->config.target);
    return true;
}

typedef struct TEXTURE_LIST {
    ASSET_COOKER* cooker;
    const char** paths;  // darray
    ASSET_COOK_RESULT* result;
} TEXTURE_LIST;

static void texture_list_cook(void* user, u32 index) {
    TEXTURE_LIST* list = user;
    ASSET_COOK_RESULT result = {0};
    texture_cook(list->cooker, list->paths[index], &result);
    ymutex_lock(&list->cooker->mutex);
    list->result->cooked_count += result.cooked_count;
    list->result->unchanged_count += result.unchanged_count;
    list->result->failed_count += result.failed_count;
    ymutex_unlock(&list->cooker->mutex);
}
//END Cooking

ASSET_COOKER* asset_cooker_create(const ASSET_COOKER_CONFIG* config) {
    ASSET_COOKER* cooker = yallocate_aligned(sizeof(ASSET_COOKER), 8, MEMORY_TAG_RESOURCE);
    yzero_memory(cooker, sizeof(ASSET_COOKER));
    cooker->config = *config;
    if (!ymutex_create(&cooker->mutex)) {
        yfree(cooker);
        return 0;
    }
    asset_cooker_importer_add(cooker, asset_importer_gltf());
    asset_cooker_importer_add(cooker, asset_importer_obj());
    return cooker;
}

void asset_cooker_destroy(ASSET_COOKER* cooker) {
    if (!cooker) return;
    ymutex_destroy(&cooker->mutex);
    yfree(cooker);
}

b8 asset_cooker_importer_add(ASSET_COOKER* cooker, const ASSET_IMPORTER_PLUGIN* plugin) {
    if (plugin->api_version != ASSET_PLUGIN_API_VERSION) {
        PRINT_ERROR("The importer '%s' is for another version of the engine.", plugin->name);
        return false;
    }
    u32 index = 0;
    while (index < cooker->importer_count && strcmp(cooker->importers[index]->name, plugin->name) != 0) ++index;
    if (index == IMPORTER_MAX) {
        PRINT_ERROR("There are too many importers for '%s'.", plugin->name);
        return false;
    }
    cooker->importers[index] = plugin;
    if (index == cooker->importer_count) ++cooker->importer_count;
    return true;
}

b8 asset_cook_path(ASSET_COOKER* cooker, const char* path, ASSET_COOK_RESULT* result) {
    ASSET_COOK_RESULT unused = {0};
    if (!result) result = &unused;
    const ASSET_FILE_TYPE* type = asset_file_type(path);
    if (type && type->type == ASSET_TYPE_TEXTURE) return texture_cook(cooker, path, result);
    if (!type || type->type != ASSET_TYPE_MODEL) {
        PRINT_ERROR("'%s' is neither a model nor a picture, so it can't be cooked.", path);
        ++result->failed_count;
        return false;
    }
    ymutex_lock(&cooker->mutex);
    const b8 ok = model_cook(cooker, path, type, result);
    ymutex_unlock(&cooker->mutex);
    return ok;
}

b8 asset_cook(ASSET_COOKER* cooker, ASSET_ID id, ASSET_COOK_RESULT* result) {
    ASSET_INFO info;
    if (cooker->config.registry && asset_registry_get(cooker->config.registry, id, &info)) return asset_cook_path(cooker, info.path, result);
    char text[UUID_TEXT_SIZE];
    asset_id_to_string(id, text);
    PRINT_ERROR("There is no asset with the ID %s, so it can't be cooked.", text);
    if (result) ++result->failed_count;
    return false;
}

b8 asset_cook_all(ASSET_COOKER* cooker, ASSET_COOK_RESULT* result) {
    b8 ok = true;
    ASSET_COOK_RESULT textures = {0};
    TEXTURE_LIST list = {.cooker = cooker, .paths = darray_create(const char*), .result = &textures};
    const u32 count = cooker->config.registry ? asset_registry_count(cooker->config.registry) : 0;
    for (u32 i = 0; i < count; ++i) {
        ASSET_INFO info;
        if (!asset_registry_at(cooker->config.registry, i, &info) || info.key[0]) continue;
        if (info.type == ASSET_TYPE_MODEL) ok = asset_cook_path(cooker, info.path, result) && ok;
        if (info.type == ASSET_TYPE_TEXTURE) darray_push(list.paths, info.path);
    }
    asset_cook_parallel((u32)darray_length(list.paths), texture_list_cook, &list);
    darray_destroy(list.paths);
    if (result) {
        result->cooked_count += textures.cooked_count;
        result->unchanged_count += textures.unchanged_count;
        result->failed_count += textures.failed_count;
    }
    return ok && !textures.failed_count;
}

static f64 mib(u64 bytes) {
    return (f64)bytes / (1024.0 * 1024.0);
}

static void footprints_print(ASSET_REGISTRY* registry) {
    ASSET_MEMORY_FOOTPRINT all = {0};
    const u32 count = asset_registry_count(registry);
    for (u32 i = 0; i < count; ++i) {
        ASSET_INFO info;
        ASSET_MEMORY_FOOTPRINT footprint;
        // Parts are in what their model says.
        if (asset_registry_at(registry, i, &info) && !info.key[0] && asset_registry_footprint(registry, info.id, &footprint)) asset_footprint_add(&all, &footprint);
    }
    PRINT_INFO("All of them loaded take %.1f MiB on the GPU (textures %.1f, vertices %.1f, indices %.1f, skinning %.1f) and %.1f MiB besides. The largest needs %.1f MiB while it loads.",
               mib(all.gpu_texture_bytes + all.gpu_vertex_bytes + all.gpu_index_bytes + all.gpu_skinning_bytes), mib(all.gpu_texture_bytes), mib(all.gpu_vertex_bytes),
               mib(all.gpu_index_bytes), mib(all.gpu_skinning_bytes), mib(all.cpu_persistent_bytes), mib(all.cpu_load_scratch_bytes));
}

b8 asset_cook_folder(const char* assets_folder, const char* cooked_folder, E_ASSET_TARGET target) {
    const f64 start = platform_get_absolute_time();
    if (!vfs_mount("res", assets_folder, false) || !vfs_mount(ASSET_COOKED_MOUNT, cooked_folder, false)) return false;
    ASSET_REGISTRY* registry = asset_registry_create();
    asset_registry_target_set(registry, target);
    ASSET_SCAN_RESULT scan = {0};
    ASSET_COOK_RESULT cook = {0};
    b8 ok = asset_registry_scan(registry, true, &scan);
    if (ok) {
        PRINT_INFO("Assets: %u files with %u parts. %u files written.", scan.file_count, scan.part_count, scan.written_count);
        ASSET_COOKER* cooker = asset_cooker_create(&(ASSET_COOKER_CONFIG){.registry = registry, .target = target});
        ok = asset_cook_all(cooker, &cook) && !scan.error_count;
        asset_cooker_destroy(cooker);
        PRINT_INFO("Models and textures for %s: %u cooked, %u unchanged, %u failed (%.2f s).", asset_target_name(target), cook.cooked_count, cook.unchanged_count, cook.failed_count,
                   platform_get_absolute_time() - start);
        footprints_print(registry);
    }
    asset_registry_destroy(registry);
    return ok;
}
