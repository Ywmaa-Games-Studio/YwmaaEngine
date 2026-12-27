#include "material_shader_system.h"

#include "core/engine.h"
#include "core/event.h"
#include "core/logger.h"
#include "core/ymemory.h"
#include "core/ystring.h"
#include "data_structures/darray.h"
#include "io/vfs.h"
#include "math/ymath.h"
#include "platform/platform.h"
#include "renderer/renderer_frontend.h"
#include "systems/resource_system.h"
#include "systems/shader_system.h"

#include <stdio.h>

#define COMMON_PATH "shaders/material_common.wgsl"
#define PICTURE_COMMON_PATH "shaders/picture_common.wgsl"
#define WORLD_TEMPLATE_PATH "shaders/shader.wgsl"
#define SHADOW_TEMPLATE_PATH "shaders/shadow.wgsl"
#define PICK_TEMPLATE_PATH "shaders/worldpick_shader.wgsl"
#define PICTURE_TEMPLATE_PATH "shaders/picture.wgsl"
#define TONEMAP_TEMPLATE_PATH "shaders/tonemap.wgsl"
#define PICK_CONFIG_NAME "shader.builtin.worldpick_moved"
// The bindings in group 2 that shader.wgsl has itself.
#define WORLD_FIRST_BINDING 10
// And those in picture.wgsl, without and with the depth buffer, and in tonemap.wgsl.
#define PICTURE_FIRST_BINDING 4
#define PICTURE_DEPTH_FIRST_BINDING 6
#define TONEMAP_FIRST_BINDING 6
// Editors write files in several steps.
#define RELOAD_DELAY_SECONDS 0.2

typedef struct MATERIAL_SHADER {
    char path[VFS_PATH_MAX];
    E_MATERIAL_LOOK look;
    /** @brief How many materials need it, by variant. */
    u32 references[SHADER_VARIANT_COUNT];
    MATERIAL_SHADER_VERSION* current;
    /** @brief Variants of it that don't work, by bit. */
    u32 failed_variants;
    /** @brief One that isn't known to work yet. */
    MATERIAL_SHADER_VERSION* next;
    /** @brief INVALID_ID if the file isn't watched. */
    u32 watch_id;
    /** @brief When to read the file again, or 0. */
    f64 reload_time;
} MATERIAL_SHADER;

typedef struct MATERIAL_SHADERS_STATE {
    MATERIAL_SHADER shaders[MATERIAL_SHADERS_MAX];
    RENDERPASS* world_pass;
    RENDERPASS* shadow_pass;
} MATERIAL_SHADERS_STATE;

static MATERIAL_SHADERS_STATE* state = 0;
// Not in the state, because the view for it can be there first.
static RENDERPASS* pick_pass = 0;

static b8 is_used(const MATERIAL_SHADER* shader) {
    return shader->path[0] != 0;
}

//START Versions
static char* text_load(const char* name) {
    RESOURCE resource;
    if (!resource_system_load(name, RESOURCE_TYPE_TEXT, 0, &resource)) return 0;
    char* text = string_duplicate(resource.data);
    resource_system_unload(&resource);
    return text;
}

static void version_destroy(MATERIAL_SHADER_VERSION* version) {
    if (!version) return;
    // Frames that are still being drawn can use it.
    renderer_device_wait_idle();
    if (version->world_source[0]) renderer_mdi_shader_release(version->world_source);
    if (version->shadow_source[0]) renderer_mdi_shader_release(version->shadow_source);
    if (version->world_shader != INVALID_ID) shader_system_destroy_by_id(version->world_shader);
    for (u32 i = 0; i < 2; ++i) {
        if (version->shadows[i].id != INVALID_ID) shader_system_destroy_by_id(version->shadows[i].id);
    }
    if (version->pick.id != INVALID_ID) shader_system_destroy_by_id(version->pick.id);
    if (version->world_source[0]) shader_source_remove(version->world_source);
    if (version->shadow_source[0]) shader_source_remove(version->shadow_source);
    if (version->pick_source[0]) shader_source_remove(version->pick_source);
    // Their instances go with them.
    if (version->picture.id != INVALID_ID) shader_system_destroy_by_id(version->picture.id);
    if (version->tonemap.id != INVALID_ID) shader_system_destroy_by_id(version->tonemap.id);
    if (version->picture_source[0]) shader_source_remove(version->picture_source);
    if (version->tonemap_source[0]) shader_source_remove(version->tonemap_source);
    yfree(version);
}

static u32 first_binding_get(const MATERIAL_SHADER_INFO* info, const char* engine_path) {
    if (strings_equal(engine_path, WORLD_TEMPLATE_PATH)) return WORLD_FIRST_BINDING;
    if (strings_equal(engine_path, TONEMAP_TEMPLATE_PATH)) return TONEMAP_FIRST_BINDING;
    if (strings_equal(engine_path, PICTURE_TEMPLATE_PATH)) return info->reads_depth ? PICTURE_DEPTH_FIRST_BINDING : PICTURE_FIRST_BINDING;
    return 0;
}

static b8 source_create(const MATERIAL_SHADER_INFO* info, const char* engine_path, const char* author_path, const char* author_text, E_MATERIAL_LOOK look, char* out_name) {
    const b8 is_lit = strings_equal(engine_path, WORLD_TEMPLATE_PATH);
    const char* common_path = info->is_picture ? PICTURE_COMMON_PATH : COMMON_PATH;
    MATERIAL_SHADER_FILES files = {.engine = {engine_path, text_load(engine_path)}, .common = {common_path, text_load(common_path)},
                                   .author = {author_path, author_text}, .look = look, .is_lit = is_lit};
    b8 result = files.engine.text && files.common.text;
    const u32 looks = material_shader_looks_needed(info, look, is_lit);
    char look_paths[MATERIAL_LOOK_COUNT][64];
    for (u32 i = 0; i < MATERIAL_LOOK_COUNT; ++i) {
        if (!(looks & (1u << i))) continue;
        snprintf(look_paths[i], sizeof(look_paths[i]), "shaders/light_%s.wgsl", material_look_name((E_MATERIAL_LOOK)i));
        files.looks[i] = (MATERIAL_SHADER_FILE){look_paths[i], text_load(look_paths[i])};
        result = result && files.looks[i].text;
    }
    if (result) {
        SHADER_SOURCE_PART parts[SHADER_SOURCE_MAX_PARTS];
        u32 part_count = 0;
        char* text = material_shader_assemble(info, &files, first_binding_get(info, engine_path), parts, &part_count);
        if (!text) PRINT_ERROR("'%s' has no place for a material's shader.", engine_path);
        result = text && shader_source_add(text, parts, part_count, out_name);
    }
    if (files.engine.text) string_free((char*)files.engine.text);
    if (files.common.text) string_free((char*)files.common.text);
    for (u32 i = 0; i < MATERIAL_LOOK_COUNT; ++i) {
        if (files.looks[i].text) string_free((char*)files.looks[i].text);
    }
    return result;
}

// Adds the material's values and textures behind the uniforms that all have.
static void uniforms_add(SHADER_CONFIG* config, const MATERIAL_SHADER_INFO* info) {
    if (info->reads_depth) {
        SHADER_UNIFORM_CONFIG depth = {.name = string_duplicate("world_depth"), .type = SHADER_UNIFORM_TYPE_DEPTH_SAMPLER, .scope = SHADER_SCOPE_INSTANCE};
        depth.name_length = (u8)string_length(depth.name);
        darray_push(config->uniforms, depth);
    }
    SHADER_UNIFORM_CONFIG values = {
        .name = string_duplicate("material_values"), .size = (u16)info->values_size, .type = SHADER_UNIFORM_TYPE_CUSTOM, .scope = SHADER_SCOPE_INSTANCE};
    values.name_length = (u8)string_length(values.name);
    darray_push(config->uniforms, values);
    for (u32 i = 0; i < info->texture_count; ++i) {
        char name[32];
        snprintf(name, sizeof(name), "material_texture_%u", i);
        SHADER_UNIFORM_CONFIG texture = {.name = string_duplicate(name), .type = SHADER_UNIFORM_TYPE_SAMPLER, .scope = SHADER_SCOPE_INSTANCE};
        texture.name_length = (u8)string_length(name);
        darray_push(config->uniforms, texture);
    }
    config->uniform_count = (u8)darray_length(config->uniforms);
}

static SHADER* shader_create(const char* config_name, RENDERPASS* pass, const char* source, const MATERIAL_SHADER_INFO* info, b8 is_async, u16* out_values_location) {
    RESOURCE resource;
    if (!resource_system_load(config_name, RESOURCE_TYPE_SHADER, 0, &resource)) return 0;
    SHADER_CONFIG* config = resource.data;
    *out_values_location = (u16)(config->uniform_count + (info->reads_depth ? 1 : 0));
    uniforms_add(config, info);
    config->is_async = is_async;
    char** const files[2] = {config->vulkan_stage_filenames, config->webgpu_stage_filenames};
    for (u32 i = 0; i < 2; ++i) {
        for (u32 s = 0; s < config->stage_count; ++s) {
            string_free(files[i][s]);
            files[i][s] = string_duplicate(source);
        }
    }
    SHADER* shader = shader_system_create_unnamed(pass, config, renderer_get_backend_api());
    if (shader && darray_length(shader->uniforms) != config->uniform_count) {
        PRINT_ERROR("Not all uniforms of '%s' could be added.", config_name);
        shader_system_destroy_by_id(shader->id);
        shader = 0;
    }
    resource_system_unload(&resource);
    return shader;
}

static b8 shadow_ensure(MATERIAL_SHADER_VERSION* version, b8 has_holes) {
    MATERIAL_SHADOW_SHADER* shadow = &version->shadows[has_holes ? 1 : 0];
    if (shadow->id != INVALID_ID) return true;
    SHADER* shader = shader_create(has_holes ? "shader.builtin.shadow_cutout" : "shader.builtin.shadow_moved", state->shadow_pass, version->shadow_source, &version->info, true, &shadow->values);
    if (!shader) return false;
    shadow->id = shader->id;
    shadow->light_space = shader_system_uniform_index(shader, "light_space");
    shadow->view_position = shader_system_uniform_index(shader, "view_position");
    shadow->time = shader_system_uniform_index(shader, "time");
    shadow->model = shader_system_uniform_index(shader, "model");
    shadow->world = shader_system_uniform_index(shader, "world");
    return true;
}

static b8 pick_ensure(MATERIAL_SHADER_VERSION* version) {
    MATERIAL_PICK_SHADER* pick = &version->pick;
    if (pick->id != INVALID_ID) return true;
    SHADER* shader = shader_create(PICK_CONFIG_NAME, pick_pass, version->pick_source, &version->info, true, &pick->values);
    if (!shader) return false;
    pick->id = shader->id;
    pick->projection = shader_system_uniform_index(shader, "projection");
    pick->view = shader_system_uniform_index(shader, "view");
    pick->time = shader_system_uniform_index(shader, "time");
    pick->model = shader_system_uniform_index(shader, "model");
    pick->id_color = shader_system_uniform_index(shader, "id_color");
    return true;
}

static b8 picture_shader_create(MATERIAL_PICTURE_SHADER* picture, const char* config_name, b8 is_light_stage, const char* source, const MATERIAL_SHADER_INFO* info) {
    RENDERPASS* pass = renderer_picture_pass_get(is_light_stage);
    SHADER* shader = pass ? shader_create(config_name, pass, source, info, true, &picture->values) : 0;
    if (!shader) return false;
    picture->id = shader->id;
    picture->depth = info->reads_depth ? (u16)(picture->values - 1) : INVALID_ID_U16;
    return true;
}

static b8 picture_version_fill(MATERIAL_SHADER_VERSION* version, const char* path, const char* author_text) {
    const MATERIAL_SHADER_INFO* info = &version->info;
    return source_create(info, PICTURE_TEMPLATE_PATH, path, author_text, MATERIAL_LOOK_OF_SHADER, version->picture_source) &&
           picture_shader_create(&version->picture, "shader.builtin.picture", info->is_light_stage, version->picture_source, info) &&
           (!material_shader_is_fusable(info) ||
            (source_create(info, TONEMAP_TEMPLATE_PATH, path, author_text, MATERIAL_LOOK_OF_SHADER, version->tonemap_source) &&
             picture_shader_create(&version->tonemap, "shader.builtin.tonemap_picture", false, version->tonemap_source, info)));
}

static E_RHI_SHADER_STATUS picture_status(const MATERIAL_SHADER_VERSION* version) {
    const E_RHI_SHADER_STATUS status = renderer_shader_variant_prepare(shader_system_get_by_id(version->picture.id), 0);
    if (status != RHI_SHADER_READY || version->tonemap.id == INVALID_ID) return status;
    return renderer_shader_variant_prepare(shader_system_get_by_id(version->tonemap.id), 0);
}

// Returns 0 if the file is missing or wrong, which it logs.
static MATERIAL_SHADER_VERSION* version_create(const char* path, E_MATERIAL_LOOK look, b8 is_builtin) {
    // The Render Thread uses the tables of shaders and sources too.
    renderer_render_thread_flush();
    char* author_text = text_load(path);
    if (!author_text) {
        PRINT_ERROR("The shader '%s' of a material is missing.", path);
        return 0;
    }
    MATERIAL_SHADER_VERSION* version = yallocate_aligned(sizeof(MATERIAL_SHADER_VERSION), 8, MEMORY_TAG_RENDERER);
    *version = (MATERIAL_SHADER_VERSION){.world_shader = INVALID_ID, .shadows = {{.id = INVALID_ID}, {.id = INVALID_ID}}, .pick = {.id = INVALID_ID},
                                         .picture = {.id = INVALID_ID}, .tonemap = {.id = INVALID_ID}};
    for (u32 i = 0; i < PICTURE_EFFECTS_MAX; ++i) version->picture.instances[i] = version->tonemap.instances[i] = INVALID_ID;
    char error[MATERIAL_SHADER_ERROR_MAX];
    b8 result = material_shader_parse(author_text, &version->info, error);
    if (!result) {
        PRINT_ERROR("A material's shader is wrong:");
        PRINT_ERROR("%s:%s", path, error);
    }
    if (result && version->info.is_picture) {
        result = picture_version_fill(version, path, author_text);
        string_free(author_text);
        if (result) return version;
        version_destroy(version);
        return 0;
    }
    result = result && source_create(&version->info, WORLD_TEMPLATE_PATH, path, author_text, look, version->world_source) &&
             source_create(&version->info, SHADOW_TEMPLATE_PATH, path, author_text, look, version->shadow_source) &&
             (!version->info.has_vertex || source_create(&version->info, PICK_TEMPLATE_PATH, path, author_text, look, version->pick_source));
    if (result) {
        // The built-in one is what others are replaced with, so it can't be late.
        SHADER* shader = shader_create(MATERIAL_SHADER_BUILTIN_NAME, state->world_pass, version->world_source, &version->info, !is_builtin, &version->world_values_location);
        result = shader != 0;
        if (shader) version->world_shader = shader->id;
    }
    string_free(author_text);
    if (!result) {
        version_destroy(version);
        return 0;
    }
    return version;
}

static E_RHI_SHADER_STATUS version_status(MATERIAL_SHADER_VERSION* version, u32 variant) {
    if (version->info.is_picture) return picture_status(version);
    const RENDERER_GRAPHICS_SETTINGS settings = renderer_graphics_settings_get();
    const RHI_CAPABILITIES* caps = renderer_device_capabilities_get();
    const b8 is_multi_draw = caps->supports_bindless && renderer_graphics_settings_multi_draw(&settings, caps);
    E_RHI_SHADER_STATUS status = RHI_SHADER_READY;
    // What only one kind of draw needs is made on first use, if the backend can.
    if (is_multi_draw) {
        if (!renderer_mdi_shader_prepare(state->world_pass, version->world_source, variant, false)) return RHI_SHADER_FAILED;
    } else {
        status = renderer_shader_variant_prepare(shader_system_get_by_id(version->world_shader), variant);
    }
    // An outline has no shadow and can't be picked.
    if (variant & SHADER_VARIANT_OUTLINE) return status;
    if (status != RHI_SHADER_FAILED && version->info.has_vertex && pick_pass) {
        if (!pick_ensure(version)) return RHI_SHADER_FAILED;
        const E_RHI_SHADER_STATUS pick_status = renderer_shader_variant_prepare(shader_system_get_by_id(version->pick.id), variant & SHADER_VARIANT_DOUBLE_SIDED);
        if (pick_status != RHI_SHADER_READY) status = pick_status;
    }
    const b8 has_holes = (variant & SHADER_VARIANT_CUTOUT) != 0;
    if (status == RHI_SHADER_FAILED || !(has_holes || version->info.has_vertex) || !state->shadow_pass) return status;

    if (!shadow_ensure(version, has_holes)) return RHI_SHADER_FAILED;
    if (is_multi_draw) return renderer_mdi_shader_prepare(state->shadow_pass, version->shadow_source, variant & SHADER_VARIANT_CUTOUT, true) ? status : RHI_SHADER_FAILED;
    const E_RHI_SHADER_STATUS shadow_status = renderer_shader_variant_prepare(shader_system_get_by_id(version->shadows[has_holes ? 1 : 0].id), 0);
    return shadow_status == RHI_SHADER_READY ? status : shadow_status;
}
//END Versions

static void file_watch(MATERIAL_SHADER* shader) {
    char path[VFS_PATH_MAX];
    shader->watch_id = INVALID_ID;
    if (vfs_path_is(shader->path) && vfs_resolve(shader->path, false, path, sizeof(path)) && !platform_watch_file(path, &shader->watch_id)) {
        shader->watch_id = INVALID_ID;
    }
}

static b8 on_file_event(u16 code, void* sender, void* listener, EVENT_CONTEXT context) {
    (void)sender;
    (void)listener;
    for (u32 i = 0; state && i < MATERIAL_SHADERS_MAX; ++i) {
        MATERIAL_SHADER* shader = &state->shaders[i];
        if (!is_used(shader) || shader->watch_id == INVALID_ID || shader->watch_id != context.data.u32[0]) continue;
        shader->reload_time = platform_get_absolute_time() + RELOAD_DELAY_SECONDS;
        engine_request_redraw();
        // Some editors replace the file. Then the new one has to be watched.
        if (code == EVENT_CODE_WATCHED_FILE_DELETED) shader->watch_id = INVALID_ID;
    }
    return false;
}

b8 material_shaders_init(RENDERPASS* world_pass, RENDERPASS* shadow_pass) {
    if (state) return false;
    state = yallocate_aligned(sizeof(MATERIAL_SHADERS_STATE), 8, MEMORY_TAG_RENDERER);
    yzero_memory(state, sizeof(*state));
    state->world_pass = world_pass;
    state->shadow_pass = shadow_pass;
    MATERIAL_SHADER* builtin = &state->shaders[MATERIAL_SHADER_BUILTIN];
    snprintf(builtin->path, sizeof(builtin->path), "%s", MATERIAL_SHADER_BUILTIN_PATH);
    builtin->watch_id = INVALID_ID;
    builtin->current = version_create(MATERIAL_SHADER_BUILTIN_PATH, MATERIAL_LOOK_OF_SHADER, true);
    if (!builtin->current) {
        PRINT_ERROR("The built-in shader for materials doesn't work.");
        material_shaders_shutdown();
        return false;
    }
    event_register(EVENT_CODE_WATCHED_FILE_WRITTEN, state, on_file_event);
    event_register(EVENT_CODE_WATCHED_FILE_DELETED, state, on_file_event);
    return true;
}

void material_shaders_pick_pass_set(RENDERPASS* pass) {
    pick_pass = pass;
}

static void shader_clear(MATERIAL_SHADER* shader) {
    renderer_render_thread_flush();
    version_destroy(shader->next);
    version_destroy(shader->current);
    if (is_used(shader) && shader->watch_id != INVALID_ID) platform_unwatch_file(shader->watch_id);
    yzero_memory(shader, sizeof(*shader));
}

void material_shaders_shutdown(void) {
    if (!state) return;
    event_unregister(EVENT_CODE_WATCHED_FILE_WRITTEN, state, on_file_event);
    event_unregister(EVENT_CODE_WATCHED_FILE_DELETED, state, on_file_event);
    for (u32 i = 0; i < MATERIAL_SHADERS_MAX; ++i) shader_clear(&state->shaders[i]);
    yfree(state);
    state = 0;
}

u32 material_shader_acquire(const char* path, E_MATERIAL_LOOK look, u32 variant) {
    if (!state) return INVALID_ID;
    u32 free_place = INVALID_ID;
    for (u32 i = MATERIAL_SHADERS_MAX; i-- > 0;) {
        MATERIAL_SHADER* shader = &state->shaders[i];
        if (!is_used(shader)) {
            free_place = i;
        } else if (shader->look == look && strings_equal(shader->path, path)) {
            shader->references[variant]++;
            return i;
        }
    }
    if (free_place == INVALID_ID) {
        PRINT_ERROR("There can be at most %u shaders of materials, so '%s' is not used.", MATERIAL_SHADERS_MAX, path);
        return INVALID_ID;
    }
    MATERIAL_SHADER* shader = &state->shaders[free_place];
    snprintf(shader->path, sizeof(shader->path), "%s", path);
    shader->look = look;
    shader->references[variant] = 1;
    file_watch(shader);
    shader->next = version_create(path, look, false);
    return free_place;
}

void material_shader_variant_acquire(u32 shader, u32 variant) {
    if (state && shader < MATERIAL_SHADERS_MAX) state->shaders[shader].references[variant]++;
}

void material_shader_release(u32 index, u32 variant) {
    if (!state || index >= MATERIAL_SHADERS_MAX || index == MATERIAL_SHADER_BUILTIN) return;
    MATERIAL_SHADER* shader = &state->shaders[index];
    if (shader->references[variant] > 0) shader->references[variant]--;
    for (u32 i = 0; i < SHADER_VARIANT_COUNT; ++i) {
        if (shader->references[i] > 0) return;
    }
    shader_clear(shader);
}

const MATERIAL_SHADER_VERSION* material_shader_get(u32 shader) {
    return state && shader < MATERIAL_SHADERS_MAX ? state->shaders[shader].current : 0;
}

MATERIAL_PICTURE_SHADER* material_picture_shader_get(u32 shader, b8 with_tonemapping) {
    if (!material_shader_get(shader)) return 0;
    MATERIAL_SHADER_VERSION* version = state->shaders[shader].current;
    MATERIAL_PICTURE_SHADER* picture = with_tonemapping ? &version->tonemap : &version->picture;
    return picture->id != INVALID_ID ? picture : 0;
}

E_RHI_SHADER_STATUS material_shader_status_get(u32 shader, u32 variant) {
    if (!material_shader_get(shader)) return RHI_SHADER_PENDING;
    MATERIAL_SHADER* known = &state->shaders[shader];
    // Trying again would only log it again.
    if (known->failed_variants & (1u << variant)) return RHI_SHADER_FAILED;
    const E_RHI_SHADER_STATUS status = version_status(known->current, variant);
    if (status == RHI_SHADER_FAILED) known->failed_variants |= 1u << variant;
    if (status == RHI_SHADER_PENDING) engine_request_redraw();
    return status;
}

static void reload(MATERIAL_SHADER* shader) {
    shader->reload_time = 0;
    if (shader->watch_id == INVALID_ID) file_watch(shader);
    version_destroy(shader->next);
    shader->next = version_create(shader->path, shader->look, false);
    if (!shader->next && shader->current) PRINT_WARNING("'%s' stays as it was.", shader->path);
}

u32 material_shaders_update(void) {
    u32 ready = 0;
    for (u32 i = 0; state && i < MATERIAL_SHADERS_MAX; ++i) {
        MATERIAL_SHADER* shader = &state->shaders[i];
        if (!is_used(shader)) continue;
        if (shader->reload_time > 0 && platform_get_absolute_time() >= shader->reload_time) reload(shader);
        // Programs that only draw when something changes go on until it is done.
        if (shader->reload_time > 0) engine_request_redraw();
        if (!shader->next) continue;

        b8 is_pending = false, is_wrong = false;
        for (u32 variant = 0; variant < SHADER_VARIANT_COUNT && !is_wrong; ++variant) {
            if (shader->references[variant] == 0) continue;
            const E_RHI_SHADER_STATUS status = version_status(shader->next, variant);
            is_pending = is_pending || status == RHI_SHADER_PENDING;
            is_wrong = status == RHI_SHADER_FAILED;
        }
        if (is_wrong) {
            version_destroy(shader->next);
            shader->next = 0;
            if (shader->current) {
                PRINT_WARNING("'%s' stays as it was.", shader->path);
            } else {
                PRINT_WARNING("Materials with '%s' are drawn like the default one.", shader->path);
            }
        } else if (is_pending) {
            engine_request_redraw();
        } else {
            ready |= 1u << i;
        }
    }
    return ready;
}

void material_shader_swap(u32 index) {
    MATERIAL_SHADER* shader = &state->shaders[index];
    if (!shader->next) return;
    if (shader->current) PRINT_INFO("'%s' was read again.", shader->path);
    version_destroy(shader->current);
    shader->current = shader->next;
    shader->failed_variants = 0;
    shader->next = 0;
}

b8 material_shader_reload(const char* path) {
    b8 is_found = false;
    for (u32 i = 1; state && i < MATERIAL_SHADERS_MAX; ++i) {
        if (!is_used(&state->shaders[i]) || !strings_equal(state->shaders[i].path, path)) continue;
        reload(&state->shaders[i]);
        is_found = true;
    }
    return is_found;
}
