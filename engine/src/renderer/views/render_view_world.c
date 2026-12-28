#include "render_view_world.h"

#include "core/logger.h"
#include "core/ymemory.h"
#include "core/event.h"
#include "math/ymath.h"
#include "math/transform.h"
#include "memory/linear_allocator.h"
#include "memory/scratch_arena.h"
#include "data_structures/darray.h"
#include "systems/resource_system.h"
#include "systems/material_shader_system.h"
#include "systems/material_system.h"
#include "systems/render_view_system.h"
#include "systems/shader_system.h"
#include "systems/camera_system.h"
#include "systems/light_system.h"
#include "renderer/renderer_frontend.h"
#include "renderer/shadow_map.h"
#include "renderer/gpu_driven.h"
#include "renderer/light_grid.h"
#include "renderer/render_objects.h"
#include "renderer/skinning.h"
#include "platform/xr/platform_xr.h"

#define WORLD_MAX_SLOTS 16
// Uniform buffer ranges have to start at a multiple of 256 bytes.
#define WORLD_CULL_UNIFORM_STRIDE 1536u
STATIC_ASSERT(sizeof(GPU_CULL_UNIFORM) <= WORLD_CULL_UNIFORM_STRIDE, "WORLD_CULL_UNIFORM_STRIDE is too small.");
// Draw commands: one range for the camera, then one per shadow cascade. Each has room for every object.
#define WORLD_COMMAND_VIEWS (1u + SHADOW_MAP_CASCADE_COUNT)
#define WORLD_COMMAND_RANGE_SIZE ((u64)RENDER_OBJECT_MAX_COUNT * sizeof(RHI_DRAW_INDEXED_INDIRECT_COMMAND))
#define WORLD_COMMAND_SLOT_SIZE (WORLD_COMMAND_VIEWS * WORLD_COMMAND_RANGE_SIZE)
#define WORLD_OBJECT_SLOT_SIZE ((u64)RENDER_OBJECT_MAX_COUNT * sizeof(GPU_CULL_OBJECT))
// Storage buffer ranges have to start at a multiple of 256 bytes.
#define WORLD_VISIBILITY_SLOT_SIZE ((sizeof(GPU_CULL_VISIBILITY) + 255u) & ~(u64)255u)
STATIC_ASSERT(RENDER_OBJECT_MAX_COUNT <= GPU_CULL_MAX_OBJECTS, "The culling shaders can't take that many objects.");
// Changed objects closer together than this are uploaded as one range.
#define WORLD_UPLOAD_GAP 16u

#define WORLD_MAX_EYES PLATFORM_XR_MAX_EYES
STATIC_ASSERT(WORLD_MAX_EYES <= RENDER_MAX_EYES, "RENDER_EYES is too small.");
// One pyramid to cull with, one to write, each with one per eye.
#define WORLD_HIZ_SLOT_COUNT 2u
#define WORLD_HIZ_SLOT_FLOATS (WORLD_MAX_EYES * GPU_HIZ_SLOT_FLOATS)

/** @brief The depth pyramids of the previous frame. In XR, objects are hidden only if they are behind something for both eyes. */
typedef struct WORLD_HIZ_HISTORY {
    Matrice4 view_projections[RENDER_MAX_EYES];
    u32 last_slot;
    b8 valid;
} WORLD_HIZ_HISTORY;

/** @brief Objects that are drawn with the same pipeline, in one call with multi-draw. */
typedef struct WORLD_GROUP {
    /** @brief In the material shader system. */
    u32 shader;
    /** @brief E_SHADER_VARIANT bits. With SHADER_VARIANT_OUTLINE, the objects are drawn, and then their outlines. */
    u32 variant;
} WORLD_GROUP;

#define WORLD_PLAIN_SHADOWS ((WORLD_GROUP){.shader = INVALID_ID})
// Of shadows: one per material shader with and without holes, and the plain ones.
#define WORLD_SHADOW_GROUPS_MAX (1 + 2 * MATERIAL_SHADERS_MAX)

/** @brief What on_prepare worked out for on_render of the same frame. */
typedef struct WORLD_FRAME {
    b8 ready;
    b8 gpu_cull;
    b8 world_mdi;
    b8 cubes_active;
    // One draw call each, only for the pipelines that some object needs. Those with outlines are drawn once more for them.
    RHI_MDI_DRAW_RANGE world_ranges[2 * GPU_CULL_CAMERA_LISTS];
    u32 world_range_count;
    u64 commands_offset;
    u64 cube_indirect_offset;
} WORLD_FRAME;

typedef struct RENDER_VIEW_WORLD_INTERNAL_DATA {
    WORLD_FRAME frame;
    Matrice4 projection_matrix;
    RENDER_LIGHT_GRID light_grid;
    Camera* world_camera;
    Vector4 ambient_color;
    u32 render_mode;

    //START Directional shadow map pass state.
    SHADOW_MAP_CONFIG shadow_config;
    RENDERPASS shadow_pass;
    // One layer per cascade, for all window images and eyes. They are only drawn again when the cache is out of date.
    TEXTURE shadow_texture;
    TEXTURE_MAP shadow_map;
    b8 shadow_layout_ready;
    SHADOW_CACHE shadow_cache;
    u64 shadow_unsynced_revision;  // of the object list, for when world_objects_sync() can't take it
    // For most casters. Those with material_has_own_shadow() have one per material shader.
    SHADER* shadow_shader;
    u16 shadow_light_space_location;
    u16 shadow_model_location;
    u64 shadow_material_revision;  // material_system_shadow_revision_get() of what is drawn
    f32 shadow_time;               // the same for the time of the materials
    b8 shadow_ready;
    //END Directional shadow map pass state.

    //START World objects on the GPU.
    // The GPU buffers have one slot per window image, so a slot is never written while a frame still uses it.
    // A slot is only written where an object has changed since the slot's revision.
    GPU_DRIVEN_CULLER gpu_culler;
    RENDER_BUFFER cull_uniform_buf;
    RENDER_BUFFER cull_objects_ssbo;
    RENDER_BUFFER commands_buf;
    RENDER_BUFFER visibility_buf;  // GPU_CULL_VISIBILITY per slot, written by the GPU
    u32 slot_count;
    u64 slot_objects_revision[WORLD_MAX_SLOTS];
    u64 slot_commands_revision[WORLD_MAX_SLOTS];  // of the solo commands; 0 when others have replaced them

    // CPU copies of what goes into the buffers, kept in step with the scene's object list.
    u64 synced_list_id;
    u64 synced_list_revision;
    u32 synced_count;
    u64 synced_revision;                               // the newest revision in mdi_objects
    RHI_MDI_OBJECT* mdi_objects;                       // each object's revision is in here
    GPU_CULL_OBJECT* cull_objects;
    RHI_DRAW_INDEXED_INDIRECT_COMMAND* mdi_commands;   // for one draw call over the shared vertex and index buffers
    RHI_DRAW_INDEXED_INDIRECT_COMMAND* solo_commands;  // for one draw call per object
    RHI_DRAW_INDEXED_INDIRECT_COMMAND* scratch_commands;
    u32* shadow_caster_indices;
    b8 all_support_mdi;
    u64 synced_material_revision;  // material_system_revision_get()
    // One per list of the culling, see GPU_CULL_CAMERA_LISTS, and how many objects are in each.
    WORLD_GROUP camera_groups[GPU_CULL_CAMERA_LISTS];
    u32 camera_group_count;
    u32 camera_list_counts[GPU_CULL_CAMERA_LISTS];
    // The first is for casters that need nothing of their material, WORLD_PLAIN_SHADOWS.
    WORLD_GROUP shadow_groups[GPU_CULL_SHADOW_LISTS];
    u32 shadow_group_count;
    u32 shadow_list_counts[GPU_CULL_SHADOW_LISTS];
    b8 were_groups_full;
    b8 gpu_cull_ready;
    b8 objects_ready;
    //END World objects on the GPU.

    //START Lazy 1M-cube GPU-driven stress scene state.
    GPU_CUBE_CULLER cube_culler;
    RENDER_BUFFER cube_instances_ssbo;
    RENDER_BUFFER cube_visible_indices_ssbo;
    RENDER_BUFFER cube_cull_ubo;
    RENDER_BUFFER cube_indirect_buf;
    Vector4* cube_cpu_pos_scale;
    u32* cube_cpu_visible_indices;
    u32 cube_cpu_list_count;
    u32 cube_allocated_count;
    u32 cube_slot_count;
    b8 cube_ready;
    //END Lazy 1M-cube GPU-driven stress scene state.

    //START Hi-Z depth pyramid occlusion culling state.
    GPU_HIZ_BUILDER hiz_builder;
    RENDER_BUFFER hiz_pyramid_ssbo;
    RENDER_BUFFER hiz_build_ubo;
    WORLD_HIZ_HISTORY hiz_history;
    b8 hiz_ready;
    //END Hi-Z depth pyramid occlusion culling state.
} RENDER_VIEW_WORLD_INTERNAL_DATA;

static void world_hiz_destroy(RENDER_VIEW_WORLD_INTERNAL_DATA* data) {
    if (!data) {
        return;
    }
    gpu_hiz_builder_destroy(&data->hiz_builder);
    if (data->hiz_pyramid_ssbo.internal_data) {
        renderer_renderbuffer_unbind(&data->hiz_pyramid_ssbo);
        renderer_renderbuffer_destroy(&data->hiz_pyramid_ssbo);
    }
    if (data->hiz_build_ubo.internal_data) {
        renderer_renderbuffer_unbind(&data->hiz_build_ubo);
        renderer_renderbuffer_destroy(&data->hiz_build_ubo);
    }
    data->hiz_ready = false;
    yzero_memory(&data->hiz_history, sizeof(data->hiz_history));
}

static void world_cube_stress_destroy(RENDER_VIEW_WORLD_INTERNAL_DATA* data) {
    if (!data) {
        return;
    }
    gpu_cube_culler_destroy(&data->cube_culler);
    if (data->cube_instances_ssbo.internal_data) {
        renderer_renderbuffer_unbind(&data->cube_instances_ssbo);
        renderer_renderbuffer_destroy(&data->cube_instances_ssbo);
    }
    if (data->cube_visible_indices_ssbo.internal_data) {
        renderer_renderbuffer_unbind(&data->cube_visible_indices_ssbo);
        renderer_renderbuffer_destroy(&data->cube_visible_indices_ssbo);
    }
    if (data->cube_cull_ubo.internal_data) {
        renderer_renderbuffer_unbind(&data->cube_cull_ubo);
        renderer_renderbuffer_destroy(&data->cube_cull_ubo);
    }
    if (data->cube_indirect_buf.internal_data) {
        renderer_renderbuffer_unbind(&data->cube_indirect_buf);
        renderer_renderbuffer_destroy(&data->cube_indirect_buf);
    }
    if (data->cube_cpu_pos_scale) {
        yfree(data->cube_cpu_pos_scale);
        data->cube_cpu_pos_scale = 0;
    }
    if (data->cube_cpu_visible_indices) {
        yfree(data->cube_cpu_visible_indices);
        data->cube_cpu_visible_indices = 0;
    }
    data->cube_allocated_count = 0;
    data->cube_ready = false;
}

static b8 world_cube_stress_ensure(RENDER_VIEW_WORLD_INTERNAL_DATA* data, u32 requested_count) {
    if (!data) {
        return false;
    }
    if (requested_count == 0) {
        if (data->cube_allocated_count > 0 || data->cube_ready) {
            renderer_device_wait_idle();
            world_cube_stress_destroy(data);
        }
        return false;
    }
    if (requested_count > 1000000u) {
        requested_count = 1000000u;
    }
    if (data->cube_ready && data->cube_allocated_count == requested_count) {
        return true;
    }

    renderer_device_wait_idle();
    world_cube_stress_destroy(data);

    u32 slots = data->slot_count > 0 ? data->slot_count : 1;
    data->cube_slot_count = slots;
    if (!gpu_cube_culler_create(&data->cube_culler)) {
        PRINT_WARNING("world_cube_stress: failed to create GPU cube culler; continuing with CPU culling.");
    }

    u64 inst_bytes = (u64)requested_count * sizeof(GPU_CUBE_INSTANCE);
    u64 vis_bytes = (u64)requested_count * sizeof(u32);
    // With CPU culling, every window image needs its own list, because the GPU may still read the previous one.
    // WebGPU orders buffer writes itself, and can't draw with a first instance other than 0.
    data->cube_cpu_list_count = renderer_get_backend_api() == RENDERER_BACKEND_API_VULKAN ? slots : 1;
    u64 ubo_bytes = (u64)slots * 256u;
    u64 ind_bytes = (u64)slots * 256u;

    if (!renderer_renderbuffer_create(RENDERBUFFER_TYPE_STORAGE, inst_bytes, false, &data->cube_instances_ssbo) ||
        !renderer_renderbuffer_bind(&data->cube_instances_ssbo, 0) ||
        !renderer_renderbuffer_create(RENDERBUFFER_TYPE_STORAGE, vis_bytes * data->cube_cpu_list_count, false, &data->cube_visible_indices_ssbo) ||
        !renderer_renderbuffer_bind(&data->cube_visible_indices_ssbo, 0) ||
        !renderer_renderbuffer_create(RENDERBUFFER_TYPE_UNIFORM, ubo_bytes, false, &data->cube_cull_ubo) ||
        !renderer_renderbuffer_bind(&data->cube_cull_ubo, 0) ||
        !renderer_renderbuffer_create(RENDERBUFFER_TYPE_INDIRECT, ind_bytes, false, &data->cube_indirect_buf) ||
        !renderer_renderbuffer_bind(&data->cube_indirect_buf, 0)) {
        PRINT_ERROR("world_cube_stress: failed to create/bind GPU buffers for %u cubes.", requested_count);
        world_cube_stress_destroy(data);
        return false;
    }

    data->cube_cpu_pos_scale = yallocate_aligned((u64)requested_count * sizeof(Vector4), 16, MEMORY_TAG_RENDERER);
    data->cube_cpu_visible_indices = yallocate_aligned(vis_bytes, 8, MEMORY_TAG_RENDERER);
    if (!data->cube_cpu_pos_scale || !data->cube_cpu_visible_indices) {
        PRINT_ERROR("world_cube_stress: failed to allocate CPU scratch for %u cubes.", requested_count);
        world_cube_stress_destroy(data);
        return false;
    }

    const u32 chunk_cap = 65536u;
    GPU_CUBE_INSTANCE* chunk = yallocate_aligned((u64)chunk_cap * sizeof(GPU_CUBE_INSTANCE), 16, MEMORY_TAG_RENDERER);
    if (!chunk) {
        world_cube_stress_destroy(data);
        return false;
    }

    u32 dim = 1;
    while ((u64)dim * (u64)dim * (u64)dim < (u64)requested_count) {
        dim++;
    }
    const f32 spacing = 3.2f;
    const f32 half_ext = 0.65f;
    const f32 offset_xy = (f32)(dim - 1) * 0.5f * spacing;
    const f32 center_z = -(f32)dim * 1.6f - 10.0f;
    const f32 inv_dim = (dim > 1) ? (1.0f / (f32)(dim - 1)) : 1.0f;

    b8 upload_ok = true;
    u32 generated = 0;
    while (generated < requested_count) {
        u32 batch = requested_count - generated;
        if (batch > chunk_cap) {
            batch = chunk_cap;
        }
        for (u32 k = 0; k < batch; ++k) {
            u32 idx = generated + k;
            u32 ix = idx % dim;
            u32 iy = (idx / dim) % dim;
            u32 iz = idx / (dim * dim);

            f32 px = (f32)ix * spacing - offset_xy;
            f32 py = (f32)iy * spacing - offset_xy;
            f32 pz = center_z - ((f32)iz - (f32)(dim - 1) * 0.5f) * spacing;
            Vector4 ps = {{{px, py, pz, half_ext}}};
            Vector4 col = {{{
                0.20f + 0.80f * ((f32)ix * inv_dim),
                0.20f + 0.80f * ((f32)iy * inv_dim),
                0.20f + 0.80f * ((f32)iz * inv_dim),
                (f32)(idx & 255u) * (1.0f / 255.0f)}}};

            chunk[k].pos_scale = ps;
            chunk[k].color_phase = col;
            data->cube_cpu_pos_scale[idx] = ps;
        }
        if (!renderer_renderbuffer_load_range(&data->cube_instances_ssbo, (u64)generated * sizeof(GPU_CUBE_INSTANCE), (u64)batch * sizeof(GPU_CUBE_INSTANCE), chunk)) {
            upload_ok = false;
            break;
        }
        generated += batch;
    }
    yfree(chunk);

    if (!upload_ok) {
        PRINT_ERROR("world_cube_stress: failed to upload cube instances.");
        world_cube_stress_destroy(data);
        return false;
    }

    data->cube_allocated_count = requested_count;
    data->cube_ready = true;
    PRINT_INFO("Cube stress scene ready: %u cubes (%ux%ux%u lattice, %.1f MiB SSBO).", requested_count, dim, dim, dim, (f64)inst_bytes / (1024.0 * 1024.0));
    return true;
}

static void world_buffer_destroy(RENDER_BUFFER* buffer) {
    if (buffer->internal_data) {
        renderer_renderbuffer_unbind(buffer);
        renderer_renderbuffer_destroy(buffer);
    }
}

static b8 world_buffer_create(E_RENDERBUFFER_TYPE type, u64 size, RENDER_BUFFER* out_buffer) {
    return renderer_renderbuffer_create(type, size, false, out_buffer) && renderer_renderbuffer_bind(out_buffer, 0);
}

static void world_objects_destroy(RENDER_VIEW_WORLD_INTERNAL_DATA* data) {
    gpu_driven_culler_destroy(&data->gpu_culler);
    world_buffer_destroy(&data->cull_uniform_buf);
    world_buffer_destroy(&data->cull_objects_ssbo);
    world_buffer_destroy(&data->commands_buf);
    world_buffer_destroy(&data->visibility_buf);
    void** arrays[] = {
        (void**)&data->mdi_objects,
        (void**)&data->cull_objects,
        (void**)&data->mdi_commands,
        (void**)&data->solo_commands,
        (void**)&data->scratch_commands,
        (void**)&data->shadow_caster_indices,
    };
    for (u32 i = 0; i < sizeof(arrays) / sizeof(arrays[0]); ++i) {
        if (*arrays[i]) {
            yfree(*arrays[i]);
            *arrays[i] = 0;
        }
    }
    data->gpu_cull_ready = false;
    data->objects_ready = false;
}

static void world_objects_create(RENDER_VIEW_WORLD_INTERNAL_DATA* data) {
    // Everything here starts out zeroed (see render_view_world_on_create), so all slots begin at revision 0.
    data->slot_count = YCLAMP(renderer_window_attachment_count_get(), 1, WORLD_MAX_SLOTS);

    if (!world_buffer_create(RENDERBUFFER_TYPE_INDIRECT, WORLD_COMMAND_SLOT_SIZE * data->slot_count, &data->commands_buf)) {
        PRINT_WARNING("render_view_world: could not create the draw command buffer; drawing objects one by one.");
        world_objects_destroy(data);
        return;
    }
    const u64 count = RENDER_OBJECT_MAX_COUNT;
    data->mdi_objects = yallocate_aligned(count * sizeof(RHI_MDI_OBJECT), 16, MEMORY_TAG_RENDERER);
    data->cull_objects = yallocate_aligned(count * sizeof(GPU_CULL_OBJECT), 16, MEMORY_TAG_RENDERER);
    data->mdi_commands = yallocate_aligned(WORLD_COMMAND_RANGE_SIZE, 8, MEMORY_TAG_RENDERER);
    data->solo_commands = yallocate_aligned(WORLD_COMMAND_RANGE_SIZE, 8, MEMORY_TAG_RENDERER);
    data->scratch_commands = yallocate_aligned(WORLD_COMMAND_RANGE_SIZE, 8, MEMORY_TAG_RENDERER);
    data->shadow_caster_indices = yallocate_aligned(count * sizeof(u32), 8, MEMORY_TAG_RENDERER);
    data->objects_ready = true;

    data->gpu_cull_ready = gpu_driven_culler_create(&data->gpu_culler) &&
                           world_buffer_create(RENDERBUFFER_TYPE_UNIFORM, (u64)WORLD_CULL_UNIFORM_STRIDE * data->slot_count, &data->cull_uniform_buf) &&
                           world_buffer_create(RENDERBUFFER_TYPE_STORAGE, WORLD_OBJECT_SLOT_SIZE * data->slot_count, &data->cull_objects_ssbo) &&
                           world_buffer_create(RENDERBUFFER_TYPE_INDIRECT, WORLD_VISIBILITY_SLOT_SIZE * data->slot_count, &data->visibility_buf);
    if (data->gpu_cull_ready) {
        PRINT_INFO("GPU-driven compute culler ready (%u slots, max %u objects).", data->slot_count, RENDER_OBJECT_MAX_COUNT);
    } else {
        PRINT_WARNING("render_view_world: GPU-driven culler setup failed; falling back to CPU culling.");
    }
}

static void world_groups_reset(RENDER_VIEW_WORLD_INTERNAL_DATA* data) {
    data->camera_groups[0] = (WORLD_GROUP){.shader = MATERIAL_SHADER_BUILTIN};
    data->camera_group_count = 1;
    data->shadow_groups[0] = WORLD_PLAIN_SHADOWS;
    data->shadow_group_count = 1;
}

static WORLD_GROUP world_shadow_group_of(const MATERIAL* m) {
    return material_has_own_shadow(m) ? (WORLD_GROUP){.shader = m->material_shader, .variant = m->variant & SHADER_VARIANT_CUTOUT} : WORLD_PLAIN_SHADOWS;
}

static b8 world_groups_same(WORLD_GROUP a, WORLD_GROUP b) {
    return a.shader == b.shader && a.variant == b.variant;
}

// Returns INVALID_ID if there are too many groups.
static u32 world_camera_group_ensure(RENDER_VIEW_WORLD_INTERNAL_DATA* data, const MATERIAL* m) {
    const WORLD_GROUP group = {.shader = m->material_shader, .variant = m->variant | (m->has_outline ? SHADER_VARIANT_OUTLINE : 0)};
    for (u32 i = 0; i < data->camera_group_count; ++i) {
        if (world_groups_same(data->camera_groups[i], group)) return i;
    }
    if (data->camera_group_count == GPU_CULL_CAMERA_LISTS) return INVALID_ID;
    data->camera_groups[data->camera_group_count] = group;
    return data->camera_group_count++;
}

static u32 world_shadow_group_ensure(RENDER_VIEW_WORLD_INTERNAL_DATA* data, const MATERIAL* m) {
    const WORLD_GROUP group = world_shadow_group_of(m);
    for (u32 i = 0; i < data->shadow_group_count; ++i) {
        if (world_groups_same(data->shadow_groups[i], group)) return i;
    }
    if (data->shadow_group_count == GPU_CULL_SHADOW_LISTS) return INVALID_ID;
    data->shadow_groups[data->shadow_group_count] = group;
    return data->shadow_group_count++;
}

// Refreshes the CPU copies of the objects that changed since the last call, and tells the shadow cache where they are and
// were.
static b8 world_objects_sync(RENDER_VIEW_WORLD_INTERNAL_DATA* data, const RENDER_OBJECT_LIST* list) {
    if (!data->objects_ready || !list || list->count == 0 || list->count > RENDER_OBJECT_MAX_COUNT) {
        return false;
    }
    b8 same_list = data->synced_list_id != 0 && data->synced_list_id == list->source_id;
    const u64 material_revision = material_system_revision_get();
    b8 same_materials = same_list && data->synced_material_revision == material_revision;
    if (same_materials && data->synced_list_revision == list->revision) {
        return true;
    }
    if (!same_materials) world_groups_reset(data);

    // Not the list's own revisions: switching to another list changes every object, however old they are.
    // Static, so that a recreated view never repeats a revision the backend has seen.
    static u64 last_revision = 0;
    data->synced_revision = ++last_revision;
    data->all_support_mdi = true;
    yzero_memory(data->camera_list_counts, sizeof(data->camera_list_counts));
    yzero_memory(data->shadow_list_counts, sizeof(data->shadow_list_counts));
    if (!same_list) {
        data->shadow_cache = (SHADOW_CACHE){0};
        data->synced_count = 0;
    }
    for (u32 i = 0; i < list->count; ++i) {
        const RENDER_OBJECT* object = &list->objects[i];
        if (!same_materials || object->revision > data->synced_list_revision) {
            GEOMETRY* g = object->draw.geometry;
            MATERIAL* m = material_system_drawn_get(object->draw.material);
            const u32 camera_group = object->transparent ? 0 : world_camera_group_ensure(data, m);
            const u32 shadow_group = world_shadow_group_ensure(data, m);
            if (camera_group == INVALID_ID || shadow_group == INVALID_ID) {
                // Some groups may be from materials that are gone, so the next try starts from nothing.
                data->synced_list_id = 0;
                if (!same_materials) {
                    if (!data->were_groups_full) PRINT_WARNING("There are too many different material shaders for multi-draw, so objects are drawn one by one.");
                    data->were_groups_full = true;
                    return false;
                }
                return world_objects_sync(data, list);
            }

            RHI_MDI_OBJECT* mdi = &data->mdi_objects[i];
            mdi->revision = data->synced_revision;
            mdi->model = object->draw.model;
            mdi->material = m->place;

            GPU_CULL_OBJECT* cull = &data->cull_objects[i];
            // With only another shader, its shadow is the same. The material system knows about those that need it.
            if (!same_list || i >= data->synced_count || object->revision > data->synced_list_revision) {
                if (i < data->synced_count) {
                    shadow_cache_box_changed(&data->shadow_cache, cull->center, cull->half_extents);
                }
                shadow_cache_box_changed(&data->shadow_cache, object->center, object->half_extents);
            }
            cull->center = object->center;
            cull->half_extents = object->half_extents;
            // Transparent objects are sorted and drawn by the CPU.
            cull->flags = GPU_CULL_OBJECT_FLAG_SHADOW | (object->transparent ? 0u : GPU_CULL_OBJECT_FLAG_CAMERA) |
                          (camera_group << GPU_CULL_OBJECT_CAMERA_LIST_SHIFT) | (shadow_group << GPU_CULL_OBJECT_SHADOW_LIST_SHIFT);

            RHI_DRAW_INDEXED_INDIRECT_COMMAND* solo = &data->solo_commands[i];
            yzero_memory(solo, sizeof(*solo));
            solo->index_count = renderer_geometry_index_count_get(g);

            RHI_DRAW_INDEXED_INDIRECT_COMMAND* command = &data->mdi_commands[i];
            yzero_memory(command, sizeof(*command));
            if (!renderer_geometry_mdi_info_get(g, &command->index_count, &command->first_index, &command->vertex_offset)) {
                command->index_count = 0;
            }
            command->first_instance = i;
            cull->index_count = command->index_count;
            cull->first_index = command->first_index;
            cull->vertex_offset = command->vertex_offset;
            cull->pad0 = 0;
            cull->pad1 = 0;
        }
        if (data->mdi_commands[i].index_count == 0) {
            data->all_support_mdi = false;
        }
        const u32 flags = data->cull_objects[i].flags;
        if (flags & GPU_CULL_OBJECT_FLAG_CAMERA) data->camera_list_counts[gpu_cull_view_list(0, flags)]++;
        data->shadow_list_counts[gpu_cull_view_list(1, flags)]++;
    }
    // Objects that are gone.
    for (u32 i = list->count; i < data->synced_count; ++i) {
        shadow_cache_box_changed(&data->shadow_cache, data->cull_objects[i].center, data->cull_objects[i].half_extents);
    }
    data->synced_list_id = list->source_id;
    data->synced_list_revision = list->revision;
    data->synced_material_revision = material_revision;
    data->synced_count = list->count;
    return true;
}

// Shadows of materials that move with the time are those of the time they are drawn with. Without such materials, this costs nothing.
static void world_animated_shadows_mark(RENDER_VIEW_WORLD_INTERNAL_DATA* data, const RENDER_OBJECT_LIST* list) {
    const f32 time = material_system_time_get();
    const b8 is_same = data->shadow_time == time;
    data->shadow_time = time;
    if (is_same || !list || !material_system_has_animated_shadows()) return;
    for (u32 i = 0; i < list->count; ++i) {
        const RENDER_OBJECT* object = &list->objects[i];
        if (material_system_drawn_get(object->draw.material)->has_animated_shadow) shadow_cache_box_animated(&data->shadow_cache, object->center, object->half_extents);
    }
}

// Finds the next range of objects newer than a revision, starting at *start. Returns false when there are no more.
static b8 world_changed_range(const RENDER_VIEW_WORLD_INTERNAL_DATA* data, u32 count, u64 revision, u32* start, u32* out_end) {
    u32 i = *start;
    while (i < count && data->mdi_objects[i].revision <= revision) {
        ++i;
    }
    if (i >= count) {
        return false;
    }
    *start = i;
    u32 end = i + 1;
    for (++i; i < count && i < end + WORLD_UPLOAD_GAP; ++i) {
        if (data->mdi_objects[i].revision > revision) {
            end = i + 1;
        }
    }
    *out_end = end;
    return true;
}

// Uploads what changed for GPU culling. For one draw call per object that includes the draw commands, with everything
// but the instance count; with multi-draw, the GPU writes whole commands.
static b8 world_objects_upload(RENDER_VIEW_WORLD_INTERNAL_DATA* data, u32 count, u32 slot, b8 use_mdi) {
    u32 start = 0, end = 0;
    if (data->slot_objects_revision[slot] != data->synced_revision) {
        for (; world_changed_range(data, count, data->slot_objects_revision[slot], &start, &end); start = end) {
            if (!renderer_renderbuffer_load_range(
                    &data->cull_objects_ssbo,
                    slot * WORLD_OBJECT_SLOT_SIZE + (u64)start * sizeof(GPU_CULL_OBJECT),
                    (u64)(end - start) * sizeof(GPU_CULL_OBJECT),
                    &data->cull_objects[start])) {
                return false;
            }
            renderer_object_updates_add(end - start);
        }
        data->slot_objects_revision[slot] = data->synced_revision;
    }

    if (use_mdi) {
        data->slot_commands_revision[slot] = 0;
    } else if (data->slot_commands_revision[slot] != data->synced_revision) {
        start = 0;
        for (; world_changed_range(data, count, data->slot_commands_revision[slot], &start, &end); start = end) {
            if (!renderer_renderbuffer_load_range(
                    &data->commands_buf,
                    slot * WORLD_COMMAND_SLOT_SIZE + (u64)start * sizeof(RHI_DRAW_INDEXED_INDIRECT_COMMAND),
                    (u64)(end - start) * sizeof(RHI_DRAW_INDEXED_INDIRECT_COMMAND),
                    &data->solo_commands[start])) {
                return false;
            }
        }
        data->slot_commands_revision[slot] = data->synced_revision;
    }
    return true;
}

/**
 * @brief Uploads the draw commands of objects that the CPU picked, those of the same list one after another.
 * @param view As for the culling shader: 0 is the camera.
 * @param out_counts How many commands each list of the view has.
 */
static b8 world_commands_upload(RENDER_VIEW_WORLD_INTERNAL_DATA* data, u64 offset, const u32* indices, u32 count, u32 view, u32* out_counts) {
    const u32 list_count = view == 0 ? data->camera_group_count : data->shadow_group_count;
    u32 next[GPU_CULL_CAMERA_LISTS] = {0};
    yzero_memory(out_counts, list_count * sizeof(u32));
    for (u32 n = 0; n < count; ++n) {
        out_counts[gpu_cull_view_list(view, data->cull_objects[indices[n]].flags)]++;
    }
    for (u32 i = 1; i < list_count; ++i) next[i] = next[i - 1] + out_counts[i - 1];
    for (u32 n = 0; n < count; ++n) {
        RHI_DRAW_INDEXED_INDIRECT_COMMAND* command = &data->scratch_commands[next[gpu_cull_view_list(view, data->cull_objects[indices[n]].flags)]++];
        *command = data->mdi_commands[indices[n]];
        command->instance_count = 1;
    }
    return count == 0 || renderer_renderbuffer_load_range(
                             &data->commands_buf, offset, (u64)count * sizeof(RHI_DRAW_INDEXED_INDIRECT_COMMAND), data->scratch_commands);
}

// What the packet's matrices see. In XR that is what the eyes see together, not the window's camera.
static void world_packet_planes(const RENDER_VIEW_PACKET* packet, Vector4 out_planes[6]) {
    Matrice4 view_projections[RENDER_MAX_EYES];
    for (u32 eye = 0; eye < packet->eyes.count; ++eye) {
        view_projections[eye] = Matrice4_multiply(packet->eyes.views[eye], packet->eyes.projections[eye]);
    }
    gpu_driven_eyes_planes(view_projections, packet->eyes.count, out_planes);
}

/** @brief A private structure used to sort transparent objects by distance from the camera. */
typedef struct GEOMETRY_DISTANCE {
    /** @brief Index in the scene's object list. */
    u32 index;
    /** @brief The distance from the camera. */
    f32 distance;
} GEOMETRY_DISTANCE;

/**
 * @brief A private, recursive, in-place sort function for geometry_distance structures.
 *
 * @param arr The array of geometry_distance structures to be sorted.
 * @param low_index The low index to start the sort from (typically 0)
 * @param high_index The high index to end with (typically the array length - 1)
 * @param ascending True to sort in ascending order; otherwise descending.
 */
static void quick_sort(GEOMETRY_DISTANCE arr[], i32 low_index, i32 high_index, b8 ascending);

// The window can have more images than at the start, when its swapchain is made again. The GPU has nothing to do then.
static void world_slots_grow(RENDER_VIEW_WORLD_INTERNAL_DATA* data) {
    if (!data->objects_ready || YMIN(renderer_window_attachment_count_get(), WORLD_MAX_SLOTS) <= data->slot_count) return;
    world_objects_destroy(data);
    yzero_memory(data->slot_objects_revision, sizeof(data->slot_objects_revision));
    yzero_memory(data->slot_commands_revision, sizeof(data->slot_commands_revision));
    data->synced_list_id = 0;
    world_objects_create(data);
    if (data->cube_ready) world_cube_stress_destroy(data);  // made again when it is drawn
}

static b8 render_view_on_event(u16 code, void* sender, void* listener_inst, EVENT_CONTEXT context) {
    RENDER_VIEW* self = (RENDER_VIEW*)listener_inst;
    if (!self) {
        return false;
    }
    RENDER_VIEW_WORLD_INTERNAL_DATA* data = (RENDER_VIEW_WORLD_INTERNAL_DATA*)self->internal_data;
    if (!data) {
        return false;
    }

    switch (code) {
        case EVENT_CODE_SET_RENDER_MODE: {
            i32 mode = context.data.i32[0];
            switch (mode) {
                default:
                case RENDERER_VIEW_MODE_DEFAULT:
                    PRINT_DEBUG("Renderer mode set to default.");
                    data->render_mode = RENDERER_VIEW_MODE_DEFAULT;
                    break;
                case RENDERER_VIEW_MODE_LIGHTING:
                    PRINT_DEBUG("Renderer mode set to lighting.");
                    data->render_mode = RENDERER_VIEW_MODE_LIGHTING;
                    break;
                case RENDERER_VIEW_MODE_NORMALS:
                    PRINT_DEBUG("Renderer mode set to normals.");
                    data->render_mode = RENDERER_VIEW_MODE_NORMALS;
                    break;
            }
            return true;
        }
        case EVENT_CODE_DEFAULT_RENDERTARGET_REFRESH_REQUIRED:
            render_view_system_render_targets_regenerate(self);
            world_slots_grow(data);
            // This needs to be consumed by other views, so consider it _not_ handled.
            return false;
    }

    // Event purposely not handled to allow other listeners to get this.
    return false;
}

b8 render_view_world_on_create(struct RENDER_VIEW* self) {
    if (self) {
        self->internal_data = yallocate_aligned(sizeof(RENDER_VIEW_WORLD_INTERNAL_DATA), 8, MEMORY_TAG_RENDERER);
        yzero_memory(self->internal_data, sizeof(RENDER_VIEW_WORLD_INTERNAL_DATA));
        RENDER_VIEW_WORLD_INTERNAL_DATA* data = self->internal_data;

        data->world_camera = camera_system_get_default();

        // TODO: Obtain from scene
        data->ambient_color = (Vector4){0.25f, 0.25f, 0.25f, 1.0f};

        // Listen for mode changes.
        if (!event_register(EVENT_CODE_SET_RENDER_MODE, self, render_view_on_event)) {
            PRINT_ERROR("Unable to listen for render mode set event, creation failed.");
            return false;
        }

        if (!event_register(EVENT_CODE_DEFAULT_RENDERTARGET_REFRESH_REQUIRED, self, render_view_on_event)) {
            PRINT_ERROR("Unable to listen for refresh required event, creation failed.");
            return false;
        }

        //START Directional shadow map setup.
        data->shadow_ready = false;
        data->shadow_config = shadow_map_config_default();
        u32 shadow_res = shadow_map_cascade_resolution(&data->shadow_config);

        RENDER_TARGET_ATTACHMENT_CONFIG shadow_att_cfg = {0};
        shadow_att_cfg.type = RENDER_TARGET_ATTACHMENT_TYPE_DEPTH;
        shadow_att_cfg.source = RENDER_TARGET_ATTACHMENT_SOURCE_VIEW;
        shadow_att_cfg.load_operation = RENDER_TARGET_ATTACHMENT_LOAD_OPERATION_DONT_CARE;
        shadow_att_cfg.store_operation = RENDER_TARGET_ATTACHMENT_STORE_OPERATION_STORE;
        shadow_att_cfg.present_after = false;

        RENDERPASS_CONFIG shadow_pass_cfg = {0};
        shadow_pass_cfg.name = "renderpass.builtin.shadow";
        shadow_pass_cfg.depth = 1.0f;
        shadow_pass_cfg.stencil = 0;
        shadow_pass_cfg.render_area = (Vector4){{{0.0f, 0.0f, (f32)shadow_res, (f32)shadow_res}}};
        shadow_pass_cfg.clear_flags = RENDERPASS_CLEAR_DEPTH_BUFFER_FLAG;
        shadow_pass_cfg.render_target_count = SHADOW_MAP_CASCADE_COUNT;
        shadow_pass_cfg.target.attachment_count = 1;
        shadow_pass_cfg.target.attachments = &shadow_att_cfg;

        if (renderer_renderpass_create(&shadow_pass_cfg, &data->shadow_pass)) {
            yzero_memory(&data->shadow_texture, sizeof(TEXTURE));
            data->shadow_texture.id = 0x7F000000u;
            data->shadow_texture.type = TEXTURE_TYPE_2D_ARRAY;
            data->shadow_texture.layer_count = SHADOW_MAP_CASCADE_COUNT;
            data->shadow_texture.width = shadow_res;
            data->shadow_texture.height = shadow_res;
            data->shadow_texture.channel_count = 4;
            data->shadow_texture.generation = 0;
            data->shadow_texture.flags = TEXTURE_FLAG_DEPTH | TEXTURE_FLAG_IS_WRITEABLE;
            renderer_texture_create_writeable(&data->shadow_texture);

            RENDER_TARGET_ATTACHMENT shadow_att = {0};
            shadow_att.type = RENDER_TARGET_ATTACHMENT_TYPE_DEPTH;
            shadow_att.source = RENDER_TARGET_ATTACHMENT_SOURCE_VIEW;
            shadow_att.load_operation = RENDER_TARGET_ATTACHMENT_LOAD_OPERATION_DONT_CARE;
            shadow_att.store_operation = RENDER_TARGET_ATTACHMENT_STORE_OPERATION_STORE;
            shadow_att.present_after = false;
            shadow_att.texture = &data->shadow_texture;
            for (u32 c = 0; c < SHADOW_MAP_CASCADE_COUNT; ++c) {
                shadow_att.layer = c;
                renderer_render_target_create(1, &shadow_att, &data->shadow_pass, shadow_res, shadow_res, &data->shadow_pass.targets[c]);
            }

            yzero_memory(&data->shadow_map, sizeof(TEXTURE_MAP));
            data->shadow_map.texture = &data->shadow_texture;
            data->shadow_map.filter_minify = TEXTURE_FILTER_MODE_NEAREST;
            data->shadow_map.filter_magnify = TEXTURE_FILTER_MODE_NEAREST;
            data->shadow_map.repeat_u = TEXTURE_REPEAT_CLAMP_TO_EDGE;
            data->shadow_map.repeat_v = TEXTURE_REPEAT_CLAMP_TO_EDGE;
            data->shadow_map.repeat_w = TEXTURE_REPEAT_CLAMP_TO_EDGE;
            data->shadow_map.use = TEXTURE_USE_UNKNOWN;

            b8 map_ok = renderer_texture_map_resources_acquire(&data->shadow_map);

            static const char* const shadow_shader_name = "shader.builtin.shadow";
            RESOURCE shadow_shader_res;
            if (map_ok && resource_system_load(shadow_shader_name, RESOURCE_TYPE_SHADER, 0, &shadow_shader_res)) {
                if (shader_system_create(&data->shadow_pass, (SHADER_CONFIG*)shadow_shader_res.data, renderer_get_backend_api())) {
                    data->shadow_shader = shader_system_get(shadow_shader_name);
                    data->shadow_light_space_location = shader_system_uniform_index(data->shadow_shader, "light_space");
                    data->shadow_model_location = shader_system_uniform_index(data->shadow_shader, "model");
                }
                resource_system_unload(&shadow_shader_res);
            }
            data->shadow_ready = data->shadow_shader != 0;
            if (data->shadow_ready) {
                Vector4 disabled_splits = Vector4_zero();
                material_system_shadow_state_set(0, 0, &disabled_splits, &data->shadow_map);
            } else {
                PRINT_WARNING("render_view_world_on_create: shadow map setup failed; continuing without shadows.");
            }
        }
        //END Directional shadow map setup.

        // NOTE: Assuming the first pass since that's all this view has.
        if (!material_shaders_init(&self->passes[0], data->shadow_ready ? &data->shadow_pass : 0)) {
            PRINT_ERROR("Failed to load builtin material shader.");
            return false;
        }

        world_objects_create(data);

        //START Hi-Z depth pyramid occlusion culling setup.
        yzero_memory(&data->hiz_builder, sizeof(GPU_HIZ_BUILDER));
        yzero_memory(&data->hiz_pyramid_ssbo, sizeof(RENDER_BUFFER));
        yzero_memory(&data->hiz_build_ubo, sizeof(RENDER_BUFFER));
        data->hiz_ready = false;
        yzero_memory(&data->hiz_history, sizeof(data->hiz_history));

        if (data->gpu_cull_ready) {
            const u64 hiz_total_bytes = (u64)WORLD_HIZ_SLOT_COUNT * (u64)WORLD_HIZ_SLOT_FLOATS * sizeof(f32);
            const u64 hiz_ubo_bytes = (u64)WORLD_HIZ_SLOT_COUNT * 256u;
            if (gpu_hiz_builder_create(&data->hiz_builder) &&
                renderer_renderbuffer_create(RENDERBUFFER_TYPE_STORAGE, hiz_total_bytes, false, &data->hiz_pyramid_ssbo) &&
                renderer_renderbuffer_bind(&data->hiz_pyramid_ssbo, 0) &&
                renderer_renderbuffer_create(RENDERBUFFER_TYPE_UNIFORM, hiz_ubo_bytes, false, &data->hiz_build_ubo) &&
                renderer_renderbuffer_bind(&data->hiz_build_ubo, 0)) {
                data->hiz_ready = true;
                PRINT_INFO("Hi-Z depth pyramid occlusion culling ready (%ux%u, %u mips, %u slots).",
                           GPU_HIZ_BASE_WIDTH, GPU_HIZ_BASE_HEIGHT, GPU_HIZ_MIP_COUNT, WORLD_HIZ_SLOT_COUNT);
            } else {
                PRINT_WARNING("render_view_world_on_create: Hi-Z setup failed; occlusion culling disabled.");
                world_hiz_destroy(data);
            }
        }
        //END Hi-Z depth pyramid occlusion culling setup.

        return true;
    }

    PRINT_ERROR("render_view_world_on_create - Requires a valid pointer to a view.");
    return false;
}

void render_view_world_on_destroy(struct RENDER_VIEW* self) {
    if (self && self->internal_data) {
        RENDER_VIEW_WORLD_INTERNAL_DATA* data = (RENDER_VIEW_WORLD_INTERNAL_DATA*)self->internal_data;
        world_objects_destroy(data);
        world_cube_stress_destroy(data);
        world_hiz_destroy(data);
        if (data->shadow_ready) {
            material_system_shadow_state_set(0, 0, 0, 0);
            renderer_texture_map_resources_release(&data->shadow_map);
            renderer_renderpass_destroy(&data->shadow_pass);
            renderer_texture_destroy(&data->shadow_texture);
            data->shadow_ready = false;
        }
        event_unregister(EVENT_CODE_SET_RENDER_MODE, self, render_view_on_event);

        // Unregister from the event.
        event_unregister(EVENT_CODE_DEFAULT_RENDERTARGET_REFRESH_REQUIRED, self, render_view_on_event);

        yfree(self->internal_data);
        self->internal_data = 0;
    }
}

void render_view_world_on_resize(struct RENDER_VIEW* self, u32 width, u32 height) {
    if (width != self->width || height != self->height) {
        RENDER_VIEW_WORLD_INTERNAL_DATA* data = self->internal_data;

        self->width = width;
        self->height = height;
        yzero_memory(&data->hiz_history, sizeof(data->hiz_history));

        for (u32 i = 0; i < self->renderpass_count; ++i) {
            self->passes[i].render_area.x = 0;
            self->passes[i].render_area.y = 0;
            self->passes[i].render_area.z = width;
            self->passes[i].render_area.w = height;
        }
    }
}

b8 render_view_world_on_packet_build(const struct RENDER_VIEW* self, struct LINEAR_ALLOCATOR* frame_allocator, void* data, struct RENDER_VIEW_PACKET* out_packet) {
    if (!self || !data || !out_packet) {
        PRINT_WARNING("render_view_world_on_packet_build requires valid pointer to view, packet, and data.");
        return false;
    }

    const WORLD_PACKET_DATA* world_data = data;
    const RENDER_OBJECT_LIST* list = world_data->objects;
    RENDER_VIEW_WORLD_INTERNAL_DATA* internal_data = (RENDER_VIEW_WORLD_INTERNAL_DATA*)self->internal_data;

    out_packet->view = self;

    // Set matrices, etc. (Do not mutate internal_data->projection_matrix or hiz_history here;
    // the Render Thread compares projections and resets hiz_history in on_prepare.)
    Camera* camera = world_data->camera ? world_data->camera : internal_data->world_camera;
    Matrice4 view = camera_view_get(camera);
    const f32 aspect = world_data->camera ? world_data->aspect : self->width > 0 && self->height > 0 ? (f32)self->width / self->height : 1280 / 720.0f;
    const Matrice4 projection = camera_projection_get(camera, aspect);
    out_packet->is_exact = world_data->is_exact;
    out_packet->picture_effect_count = YMIN(world_data->picture_effect_count, PICTURE_EFFECTS_MAX);
    for (u32 i = 0; i < out_packet->picture_effect_count; ++i) out_packet->picture_effects[i] = world_data->picture_effects[i];
    out_packet->shadow_forward = Matrice4_forward(view);
    out_packet->shadow_start = camera->shadow_start;
    out_packet->shadow_position = Vector3_add(camera_position_get(camera), Vector3_multiply_scalar(out_packet->shadow_forward, camera->shadow_start));
    out_packet->eyes = render_eyes_single(projection, view, camera_position_get(camera));
    out_packet->ambient_color = internal_data->ambient_color;
    out_packet->objects = list;
    if (!list || list->count == 0) {
        return true;
    }

    // With GPU culling, the GPU picks the opaque objects.
    if (!renderer_graphics_settings_get().gpu_culling_enabled) {
        out_packet->opaque_indices = linear_allocator_allocate(frame_allocator, sizeof(u32) * list->count);
        if (!out_packet->opaque_indices) {
            return false;
        }
    }
    if (list->transparent_count > 0) {
        out_packet->transparent_indices = linear_allocator_allocate(frame_allocator, sizeof(u32) * list->transparent_count);
        if (!out_packet->transparent_indices) {
            return false;
        }
    }
    render_view_world_packet_cull(out_packet);
    return true;
}

void render_view_world_packet_cull(struct RENDER_VIEW_PACKET* packet) {
    const RENDER_OBJECT_LIST* list = packet->objects;
    packet->opaque_count = 0;
    packet->transparent_count = 0;
    if (!list || list->count == 0) {
        return;
    }
    Vector4 planes[6];
    world_packet_planes(packet, planes);

    for (u32 i = 0; packet->opaque_indices && i < list->count; ++i) {
        const RENDER_OBJECT* object = &list->objects[i];
        if (!object->transparent && gpu_driven_aabb_in_planes(planes, object->center, object->half_extents)) {
            packet->opaque_indices[packet->opaque_count++] = i;
        }
    }

    // Transparent objects are drawn after the others, furthest first.
    // NOTE: This isn't perfect for translucent meshes that intersect, but is enough for our purposes now.
    // Both XR eyes are drawn at once, so there is one order for them: from the middle.
    Vector3 view_position = Vector3_zero();
    for (u32 eye = 0; eye < packet->eyes.count; ++eye) {
        const Vector4* position = &packet->eyes.positions[eye];
        view_position = Vector3_add(view_position, (Vector3){{{position->x, position->y, position->z}}});
    }
    view_position = Vector3_multiply_scalar(view_position, 1.0f / (f32)packet->eyes.count);
    if (packet->transparent_indices && list->transparent_count > 0) {
        SCRATCH_SCOPE scratch = scratch_arena_begin(0);
        u32 cap = YMIN(list->transparent_count, RENDER_OBJECT_MAX_COUNT);
        GEOMETRY_DISTANCE* distances = scratch_allocate_aligned(&scratch, sizeof(GEOMETRY_DISTANCE) * cap, 8);
        u32 count = 0;
        if (distances) {
            for (u32 i = 0; i < cap; ++i) {
                const RENDER_OBJECT* object = &list->objects[list->transparent_indices[i]];
                if (gpu_driven_aabb_in_planes(planes, object->center, object->half_extents)) {
                    distances[count].index = list->transparent_indices[i];
                    distances[count].distance = Vector3_distance(object->center, view_position);
                    count++;
                }
            }
            quick_sort(distances, 0, (i32)count - 1, false);
            for (u32 i = 0; i < count; ++i) {
                packet->transparent_indices[i] = distances[i].index;
            }
        }
        packet->transparent_count = count;
        scratch_arena_end(scratch);
    }
}

void render_view_world_on_packet_destroy(const struct RENDER_VIEW* self, struct RENDER_VIEW_PACKET* packet) {
    yzero_memory(packet, sizeof(RENDER_VIEW_PACKET));
}

// Finds the groups of shadow casters in a list that isn't synced.
static u32 world_shadow_groups_find(const RENDER_OBJECT_LIST* list, WORLD_GROUP out_groups[WORLD_SHADOW_GROUPS_MAX]) {
    u32 count = 0, known[2] = {0};
    out_groups[count++] = WORLD_PLAIN_SHADOWS;
    for (u32 i = 0; i < list->count; ++i) {
        const WORLD_GROUP group = world_shadow_group_of(material_system_drawn_get(list->objects[i].draw.material));
        u32* known_shaders = &known[group.variant ? 1 : 0];
        if (group.shader == INVALID_ID || (*known_shaders & (1u << group.shader))) continue;
        *known_shaders |= 1u << group.shader;
        out_groups[count++] = group;
    }
    return count;
}

// Draws the shadow casters of a group one by one, for when multi-draw can't.
static b8 world_shadows_draw(
    RENDER_VIEW_WORLD_INTERNAL_DATA* data, const RENDER_OBJECT_LIST* list, const Vector4 planes[6], const Matrice4* light_space, Vector4 viewport,
    Vector4 scissor, WORLD_GROUP group, Vector3 view_position, u64 frame_number) {
    const b8 is_plain = group.shader == INVALID_ID;
    SHADER* shader = is_plain ? data->shadow_shader : shader_system_get_by_id(material_shadow_shader_get(material_shader_get(group.shader), group.variant)->id);
    if (!shader) return false;
    b8 is_ready = false;
    for (u32 i = 0; i < list->count; ++i) {
        RENDER_OBJECT* object = &list->objects[i];
        MATERIAL* m = material_system_drawn_get(object->draw.material);
        if (!world_groups_same(world_shadow_group_of(m), group)) continue;
        if (!gpu_driven_aabb_in_planes(planes, object->center, object->half_extents)) continue;
        if (!is_ready) {
            // Also bound again if the pass before used it last, which the shader system would skip.
            if (!shader_system_use_by_id(shader->id) || !renderer_shader_use(shader)) return false;
            // The global uniform is always the identity, so Vulkan's static global UBO never changes in a frame;
            // each draw multiplies model * light_space into its per-draw local uniform / push constant.
            Matrice4 identity = Matrice4_identity();
            if (!is_plain) {
                if (!material_system_apply_shadow_global(group.shader, group.variant, &identity, view_position)) return false;
            } else {
                shader_system_uniform_set_by_index(data->shadow_light_space_location, &identity);
                shader_system_apply_global();
            }
            renderer_viewport_set(viewport);
            renderer_scissor_set(scissor);
            is_ready = true;
        }
        Matrice4 light_mvp = Matrice4_multiply(object->draw.model, *light_space);
        if (!is_plain) {
            if (!material_system_apply_shadow(m, frame_number, m->has_vertex ? light_space : &light_mvp, &object->draw.model)) continue;
        } else {
            shader_system_uniform_set_by_index(data->shadow_model_location, &light_mvp);
        }
        renderer_geometry_draw(&object->draw);
    }
    return true;
}

/** @brief What is bound while objects are drawn one by one. */
typedef struct WORLD_BINDINGS {
    /** @brief In the shader system. INVALID_ID at first. */
    u32 shader_id;
    /** @brief INVALID_ID if none is. */
    u32 variant;
} WORLD_BINDINGS;

// Draws one object with everything it needs, or its outline. False only if nothing can be drawn at all.
static b8 world_object_draw(
    RENDER_VIEW_WORLD_INTERNAL_DATA* data, const RENDER_VIEW_PACKET* packet, WORLD_BINDINGS* bindings, u32 index, b8 is_outline, b8 use_commands, u64 frame_number) {
    RENDER_OBJECT* object = &packet->objects->objects[index];
    MATERIAL* m = material_system_drawn_get(object->draw.material);
    SHADER* shader = shader_system_get_by_id(m->shader_id);
    if (bindings->shader_id != m->shader_id) {
        // Also bound again if it was in use before multi-draw, which the shader system would skip.
        if (!shader_system_use_by_id(m->shader_id) || !renderer_shader_use(shader)) {
            PRINT_ERROR("Failed to use material shader. Render frame failed.");
            return false;
        }
        // TODO: Find a generic way to request data such as ambient color (which should be from a scene),
        // and mode (from the renderer)
        if (!material_system_apply_global(m->shader_id, frame_number, &packet->eyes, &packet->ambient_color, data->render_mode)) {
            PRINT_ERROR("Failed to use apply globals for material shader. Render frame failed.");
            return false;
        }
        *bindings = (WORLD_BINDINGS){.shader_id = m->shader_id, .variant = INVALID_ID};
    }
    const u32 variant = m->variant | (is_outline ? SHADER_VARIANT_OUTLINE : 0);
    if (bindings->variant != variant) {
        bindings->variant = INVALID_ID;
        if (!renderer_shader_variant_use(shader, variant)) return true;
        bindings->variant = variant;
    }

    if (!material_system_apply_instance(m, m->render_frame_number != (u32)frame_number)) {
        PRINT_WARNING("Failed to apply material '%s'. Skipping draw.", m->name);
        return true;
    }
    m->render_frame_number = (u32)frame_number;
    material_system_apply_local(m, &object->draw.model);

    if (use_commands && data->solo_commands[index].index_count > 0) {
        renderer_geometry_draw_indirect(
            &object->draw, &data->commands_buf, data->frame.commands_offset + (u64)index * sizeof(RHI_DRAW_INDEXED_INDIRECT_COMMAND));
    } else {
        renderer_geometry_draw(&object->draw);
    }
    return true;
}

b8 render_view_world_on_prepare(const struct RENDER_VIEW* self, const struct RENDER_VIEW_PACKET* packet, u64 frame_number, u64 render_target_index) {
    RENDER_VIEW_WORLD_INTERNAL_DATA* data = self->internal_data;
    data->frame.ready = false;

    RENDERER_GRAPHICS_SETTINGS gfx = renderer_graphics_settings_get();
    const RHI_CAPABILITIES* caps = renderer_device_capabilities_get();
    const RENDER_OBJECT_LIST* list = packet->objects;
    u32 object_count = list ? list->count : 0;
    u32 slot = renderer_frame_slot_get(render_target_index);
    if (slot >= data->slot_count) slot = 0;
    u64 commands_offset = slot * WORLD_COMMAND_SLOT_SIZE;
    u64 visibility_offset = slot * WORLD_VISIBILITY_SLOT_SIZE;

    POINT_LIGHT_DATA lights[MAX_POINT_LIGHTS];
    u32 light_count = light_system_point_lights_get(lights);
    light_grid_build(&data->light_grid, &packet->eyes, lights, light_count);
    renderer_light_grid_set(&data->light_grid);

    for (u32 i = 0; i < 16; ++i) {
        if (packet->eyes.projections[0].data[i] == data->projection_matrix.data[i]) continue;
        // Another window size or lens.
        data->projection_matrix = packet->eyes.projections[0];
        yzero_memory(&data->hiz_history, sizeof(data->hiz_history));
        break;
    }
    if (packet->is_exact) yzero_memory(&data->hiz_history, sizeof(data->hiz_history));

    b8 objects_synced = world_objects_sync(data, list);
    if (!objects_synced && list && data->shadow_unsynced_revision != list->revision) {
        // Which objects changed is not known then, neither now nor when it works again.
        data->shadow_unsynced_revision = list->revision;
        data->synced_list_id = 0;
        data->shadow_cache = (SHADOW_CACHE){0};
    }

    const u64 shadow_material_rev = material_system_shadow_revision_get();
    if (data->shadow_material_revision != shadow_material_rev) {
        data->shadow_material_revision = shadow_material_rev;
        data->shadow_cache = (SHADOW_CACHE){0};
    }

    world_animated_shadows_mark(data, list);

    // Without a sun nothing reads the shadow map.
    const DIRECTIONAL_LIGHT* dir_light = light_system_directional_light_get();
    b8 use_shadows = gfx.shadows_enabled && data->shadow_ready && object_count > 0 && dir_light;
    SHADOW_CASCADE_DATA cascades;
    // The cascades to draw in this frame, and the planes of each to cull with.
    u32 drawn_cascades[SHADOW_MAP_CASCADE_COUNT];
    u32 drawn_cascade_count = 0;
    Vector4 cascade_planes[SHADOW_MAP_CASCADE_COUNT][6];
    if (use_shadows) {
        Vector3 light_dir = {{{dir_light->data.direction.x, dir_light->data.direction.y, dir_light->data.direction.z}}};
        shadow_map_compute_cascades(light_dir, packet->shadow_position, packet->shadow_forward, &data->shadow_config, &cascades);
        for (u32 c = 0; c < SHADOW_MAP_CASCADE_COUNT; ++c) cascades.split_depths.elements[c] += packet->shadow_start;
        u32 outdated = shadow_cache_outdated_cascades(&data->shadow_cache, &cascades, gfx.shadow_lag_enabled && !packet->is_exact);
        for (u32 c = 0; c < SHADOW_MAP_CASCADE_COUNT; ++c) {
            if (outdated & (1u << c)) {
                shadow_map_cull_planes(&cascades.light_spaces[c], cascade_planes[drawn_cascade_count]);
                drawn_cascades[drawn_cascade_count++] = c;
            }
        }
    } else {
        // When they come back, they must not start with old ones, not even for the few frames of the lag.
        data->shadow_cache = (SHADOW_CACHE){0};
    }
    b8 draw_shadows = drawn_cascade_count > 0;

    Vector4 view_planes[6];
    world_packet_planes(packet, view_planes);
    const WORLD_HIZ_HISTORY* hiz_history = &data->hiz_history;

    //START Bring the GPU's objects up to date and cull them (outside any active renderpass).
    // GPU time of the culling dispatch counts towards the first pass that uses it.
    E_RHI_GPU_TIMING_SCOPE first_scope = draw_shadows ? RHI_GPU_TIMING_SCOPE_SHADOW : RHI_GPU_TIMING_SCOPE_WORLD;
    renderer_gpu_timing_scope_begin(first_scope);

    skinning_dispatch(slot, data->slot_count);

    b8 can_mdi = objects_synced && data->all_support_mdi && renderer_graphics_settings_multi_draw(&gfx, caps) &&
                 self->renderpass_count > 0 &&
                 renderer_mdi_objects_update(&self->passes[0], data->mdi_objects, object_count, data->synced_revision);
    b8 world_mdi = can_mdi && caps->supports_bindless && material_system_upload();
    const b8 materials_uploaded = world_mdi;
    b8 shadow_mdi = can_mdi && draw_shadows;
    // The packet has no opaque objects if the setting was on when it was built.
    b8 gpu_cull = objects_synced && data->gpu_cull_ready && !packet->opaque_indices;
    b8 gpu_cull_shadows = gpu_cull && world_mdi && shadow_mdi;

    if (gpu_cull) {
        gpu_cull = world_objects_upload(data, object_count, slot, world_mdi);
    }
    if (gpu_cull) {
        GPU_CULL_UNIFORM uniform;
        yzero_memory(&uniform, sizeof(uniform));
        uniform.object_count = object_count;
        uniform.view_count = gpu_cull_shadows ? 1u + drawn_cascade_count : 1u;
        uniform.command_stride = RENDER_OBJECT_MAX_COUNT;
        uniform.pack_commands = world_mdi ? 1u : 0u;
        gpu_driven_lists_set(&uniform, data->camera_list_counts, data->camera_group_count, data->shadow_list_counts, data->shadow_group_count);
        if (gfx.hiz_occlusion_enabled && data->hiz_ready && hiz_history->valid) {
            uniform.hiz_enabled = 1u;
            uniform.hiz_slot_offset_floats = hiz_history->last_slot * WORLD_HIZ_SLOT_FLOATS;
            uniform.hiz_width = GPU_HIZ_BASE_WIDTH;
            uniform.hiz_height = GPU_HIZ_BASE_HEIGHT;
            uniform.prev_view_proj = hiz_history->view_projections[0];
            uniform.prev_view_proj_right = hiz_history->view_projections[1];
        }
        ycopy_memory(uniform.planes, view_planes, sizeof(view_planes));
        if (gpu_cull_shadows) {
            ycopy_memory(&uniform.planes[6], cascade_planes, drawn_cascade_count * sizeof(cascade_planes[0]));
        }
        u64 uniform_offset = (u64)slot * WORLD_CULL_UNIFORM_STRIDE;
        gpu_cull = renderer_renderbuffer_load_range(&data->cull_uniform_buf, uniform_offset, sizeof(uniform), &uniform) &&
                   gpu_driven_culler_dispatch(
                       &data->gpu_culler,
                       &data->cull_uniform_buf, uniform_offset,
                       &data->cull_objects_ssbo, slot * WORLD_OBJECT_SLOT_SIZE, WORLD_OBJECT_SLOT_SIZE,
                       &data->commands_buf, commands_offset, WORLD_COMMAND_SLOT_SIZE,
                       &data->visibility_buf, visibility_offset,
                       data->hiz_ready ? &data->hiz_pyramid_ssbo : &data->cull_objects_ssbo,
                       object_count,
                       world_mdi);
    }
    gpu_cull_shadows = gpu_cull_shadows && gpu_cull;

    // Where the commands for the camera are. Pipelines that nothing needs get no draw call.
    RHI_MDI_DRAW_RANGE world_ranges[2 * GPU_CULL_CAMERA_LISTS];
    u32 world_range_count = 0;
    if (world_mdi) {
        u32 cpu_counts[GPU_CULL_CAMERA_LISTS];
        const u32* list_counts = data->camera_list_counts;
        if (!gpu_cull && packet->opaque_indices) {
            // These replace the solo commands in this slot, so it needs all of them again if those come back.
            data->slot_commands_revision[slot] = 0;
            world_mdi = world_commands_upload(data, commands_offset, packet->opaque_indices, packet->opaque_count, 0, cpu_counts);
            list_counts = cpu_counts;
        } else if (!gpu_cull) {
            world_mdi = false;
        }
        // Those with holes come later, when more of what they cover is drawn already, and the outlines last.
        for (u32 pass = 0; pass < 3 && world_mdi; ++pass) {
            const b8 is_outline = pass == 2;
            u64 first = 0;
            for (u32 i = 0; i < data->camera_group_count; first += list_counts[i++]) {
                const WORLD_GROUP group = data->camera_groups[i];
                const b8 is_drawn = is_outline ? (group.variant & SHADER_VARIANT_OUTLINE) != 0 : ((group.variant & SHADER_VARIANT_CUTOUT) != 0) == (pass == 1);
                if (list_counts[i] == 0 || !is_drawn) continue;
                world_ranges[world_range_count++] = (RHI_MDI_DRAW_RANGE){
                    .shader = material_shader_get(group.shader)->world_source,
                    .variant = is_outline ? group.variant : group.variant & ~(u32)SHADER_VARIANT_OUTLINE,
                    .draw_count = list_counts[i],
                    .indirect_offset = commands_offset + first * sizeof(RHI_DRAW_INDEXED_INDIRECT_COMMAND),
                    .count_offset = visibility_offset + i * sizeof(u32)};
            }
        }
    }
    //END Bring the GPU's objects up to date and cull them.

    //START Directional shadow passes, one for each cascade that is out of date.
    if (data->shadow_ready && !data->shadow_layout_ready) {
        renderer_texture_transition(&data->shadow_texture, RHI_RESOURCE_STATE_UNDEFINED, RHI_RESOURCE_STATE_SHADER_READ);
        data->shadow_layout_ready = true;
    }
    if (draw_shadows) {
        const f32 shadow_size = (f32)data->shadow_texture.width;
        const Vector4 viewport = {{{0.0f, shadow_size, shadow_size, -shadow_size}}};
        const Vector4 scissor = {{{0.0f, 0.0f, shadow_size, shadow_size}}};

        // Shadow casters per cascade, for whatever the GPU doesn't cull.
        u32* caster_indices = data->shadow_caster_indices;
        // Per cascade: casters that need nothing of their material, and the others for each of their shaders.
        RHI_MDI_SHADOW_CASCADE_BATCH batches[SHADOW_MAP_CASCADE_COUNT][GPU_CULL_SHADOW_LISTS];
        WORLD_GROUP groups[WORLD_SHADOW_GROUPS_MAX];
        const u32 group_count = objects_synced ? data->shadow_group_count : world_shadow_groups_find(list, groups);
        if (objects_synced) ycopy_memory(groups, data->shadow_groups, group_count * sizeof(groups[0]));
        for (u32 d = 0; d < drawn_cascade_count && shadow_mdi; ++d) {
            u32 counts[GPU_CULL_SHADOW_LISTS];
            ycopy_memory(counts, data->shadow_list_counts, sizeof(counts));
            const u64 cascade_offset = commands_offset + (1u + d) * WORLD_COMMAND_RANGE_SIZE;
            if (!gpu_cull_shadows) {
                u32 casters = 0;
                for (u32 i = 0; i < object_count; ++i) {
                    if (gpu_driven_aabb_in_planes(cascade_planes[d], list->objects[i].center, list->objects[i].half_extents)) {
                        caster_indices[casters++] = i;
                    }
                }
                shadow_mdi = world_commands_upload(data, cascade_offset, caster_indices, casters, 1, counts);
            }
            const u32 first_list = gpu_cull_first_list(1u + d, data->camera_group_count, data->shadow_group_count);
            u64 first = 0;
            for (u32 i = 0; i < group_count; first += counts[i++]) {
                batches[d][i] = (RHI_MDI_SHADOW_CASCADE_BATCH){
                    .shader = i > 0 ? material_shader_get(groups[i].shader)->shadow_source : 0,
                    .variant = groups[i].variant,
                    .light_space = cascades.light_spaces[drawn_cascades[d]],
                    .view_position = packet->shadow_position,
                    .time = material_system_time_get(),
                    .viewport = viewport,
                    .scissor = scissor,
                    .indirect_offset = cascade_offset + first * sizeof(RHI_DRAW_INDEXED_INDIRECT_COMMAND),
                    .draw_count = counts[i],
                    .count_offset = visibility_offset + (first_list + i) * sizeof(u32)};
            }
        }

        // This also waits until earlier frames are done sampling. The cascades that aren't drawn keep their content.
        renderer_texture_transition(&data->shadow_texture, RHI_RESOURCE_STATE_SHADER_READ, RHI_RESOURCE_STATE_DEPTH_ATTACHMENT);
        for (u32 d = 0; d < drawn_cascade_count; ++d) {
            const u32 c = drawn_cascades[d];
            const Matrice4* light_space = &cascades.light_spaces[c];
            data->shadow_cache.cascades[c].valid = false;
            if (!renderer_renderpass_begin(&data->shadow_pass, &data->shadow_pass.targets[c])) {
                continue;
            }
            b8 shadows_drawn = true;
            for (u32 i = 0; i < group_count; ++i) {
                // Without a synced list, nobody has counted them.
                if (objects_synced && data->shadow_list_counts[i] == 0) continue;
                // Others than the plain ones need the values and textures of the materials, which only world_mdi has uploaded.
                b8 drawn = shadow_mdi && (i == 0 || materials_uploaded) &&
                           renderer_mdi_shadow_draw(&data->shadow_pass, &data->commands_buf, gpu_cull_shadows ? &data->visibility_buf : 0, &batches[d][i], 1);
                if (!drawn) {
                    drawn = world_shadows_draw(data, list, cascade_planes[d], light_space, viewport, scissor, groups[i], packet->shadow_position, frame_number);
                }
                shadows_drawn = shadows_drawn && drawn;
            }

            renderer_renderpass_end(&data->shadow_pass);
            renderer_shadow_draws_add(1);
            data->shadow_cache.cascades[c] = (SHADOW_CASCADE_CACHE){
                .valid = shadows_drawn,
                .light_direction = cascades.light_direction,
                .light_space = *light_space};
        }
        renderer_gpu_timing_scope_end(RHI_GPU_TIMING_SCOPE_SHADOW);
        renderer_texture_transition(&data->shadow_texture, RHI_RESOURCE_STATE_DEPTH_ATTACHMENT, RHI_RESOURCE_STATE_SHADER_READ);
    }

    if (use_shadows) {
        Matrice4 light_spaces[SHADOW_MAP_CASCADE_COUNT];
        Vector4 windows[SHADOW_MAP_CASCADE_COUNT];
        for (u32 c = 0; c < SHADOW_MAP_CASCADE_COUNT; ++c) {
            light_spaces[c] = data->shadow_cache.cascades[c].light_space;
            windows[c] = shadow_map_window(&light_spaces[c], &cascades.needed_spaces[c]);
        }
        material_system_shadow_state_set(light_spaces, windows, &cascades.split_depths, &data->shadow_map);
    } else if (data->shadow_ready) {
        Vector4 disabled_splits = Vector4_zero();
        material_system_shadow_state_set(0, 0, &disabled_splits, &data->shadow_map);
    }
    //END Directional shadow passes.

    if (first_scope != RHI_GPU_TIMING_SCOPE_WORLD) {
        renderer_gpu_timing_scope_begin(RHI_GPU_TIMING_SCOPE_WORLD);
    }

    //START Lazy 1M-cube stress scene update & culling pass (outside any active renderpass).
    b8 cubes_active = world_cube_stress_ensure(data, gfx.cube_stress_count);
    u64 cube_indirect_offset = 0;
    if (cubes_active && data->world_camera) {
        u32 cube_slot = (slot < data->cube_slot_count) ? slot : 0;
        u64 cube_ubo_offset = (u64)cube_slot * 256u;
        cube_indirect_offset = (u64)cube_slot * 256u;

        GPU_CUBE_CULL_UNIFORM cull_u;
        yzero_memory(&cull_u, sizeof(cull_u));
        ycopy_memory(cull_u.planes, view_planes, sizeof(view_planes));
        cull_u.cube_count = data->cube_allocated_count;
        cull_u.pad0 = 0;
        cull_u.pad1 = 0;
        cull_u.pad2 = 0;
        if (gfx.hiz_occlusion_enabled && data->hiz_ready && hiz_history->valid) {
            cull_u.prev_view_proj = hiz_history->view_projections[0];
            cull_u.prev_view_proj_right = hiz_history->view_projections[1];
            cull_u.hiz_enabled = 1u;
            cull_u.hiz_slot_offset_floats = hiz_history->last_slot * WORLD_HIZ_SLOT_FLOATS;
            cull_u.hiz_width = GPU_HIZ_BASE_WIDTH;
            cull_u.hiz_height = GPU_HIZ_BASE_HEIGHT;
        } else {
            cull_u.prev_view_proj = Matrice4_identity();
            cull_u.hiz_enabled = 0u;
            cull_u.hiz_slot_offset_floats = 0u;
            cull_u.hiz_width = GPU_HIZ_BASE_WIDTH;
            cull_u.hiz_height = GPU_HIZ_BASE_HEIGHT;
        }

        if (gfx.gpu_culling_enabled && data->cube_culler.initialized) {
            RHI_DRAW_INDEXED_INDIRECT_COMMAND reset_cmd = {36u, 0u, 0u, 0, 0u};
            if (renderer_renderbuffer_load_range(&data->cube_cull_ubo, cube_ubo_offset, sizeof(GPU_CUBE_CULL_UNIFORM), &cull_u) &&
                renderer_renderbuffer_load_range(&data->cube_indirect_buf, cube_indirect_offset, sizeof(RHI_DRAW_INDEXED_INDIRECT_COMMAND), &reset_cmd)) {
                RENDER_BUFFER* hiz_buf = data->hiz_ready ? &data->hiz_pyramid_ssbo : &data->cube_visible_indices_ssbo;
                cubes_active = gpu_cube_culler_dispatch_slice(
                    &data->cube_culler,
                    &data->cube_cull_ubo, cube_ubo_offset, 256u,
                    &data->cube_instances_ssbo,
                    &data->cube_indirect_buf, cube_indirect_offset, 256u,
                    &data->cube_visible_indices_ssbo,
                    hiz_buf,
                    data->cube_allocated_count);
            } else {
                cubes_active = false;
            }
        } else {
            u32 visible_count = 0;
            for (u32 i = 0; i < data->cube_allocated_count; ++i) {
                Vector4 ps = data->cube_cpu_pos_scale[i];
                Vector3 c = {{{ps.x, ps.y, ps.z}}};
                Vector3 e = {{{ps.w, ps.w, ps.w}}};
                if (gpu_driven_aabb_in_planes(cull_u.planes, c, e)) {
                    data->cube_cpu_visible_indices[visible_count++] = i;
                }
            }
            u32 first_index = (cube_slot % data->cube_cpu_list_count) * data->cube_allocated_count;
            RHI_DRAW_INDEXED_INDIRECT_COMMAND cmd = {36u, visible_count, 0u, 0, first_index};
            b8 ok = renderer_renderbuffer_load_range(&data->cube_indirect_buf, cube_indirect_offset, sizeof(RHI_DRAW_INDEXED_INDIRECT_COMMAND), &cmd);
            if (ok && visible_count > 0) {
                ok = renderer_renderbuffer_load_range(&data->cube_visible_indices_ssbo, (u64)first_index * sizeof(u32), (u64)visible_count * sizeof(u32), data->cube_cpu_visible_indices);
            }
            cubes_active = ok;
        }
    } else {
        cubes_active = false;
    }
    //END Lazy 1M-cube stress scene update & culling pass.

    data->frame = (WORLD_FRAME){
        .ready = true,
        .gpu_cull = gpu_cull,
        .world_mdi = world_mdi,
        .cubes_active = cubes_active,
        .world_range_count = world_range_count,
        .commands_offset = commands_offset,
        .cube_indirect_offset = cube_indirect_offset};
    ycopy_memory(data->frame.world_ranges, world_ranges, world_range_count * sizeof(world_ranges[0]));
    return true;
}

b8 render_view_world_on_render(const struct RENDER_VIEW* self, const struct RENDER_VIEW_PACKET* packet, u64 frame_number, u64 render_target_index) {
    RENDER_VIEW_WORLD_INTERNAL_DATA* data = self->internal_data;
    // The last one that was in use.
    u32 shader_id = material_shader_get(MATERIAL_SHADER_BUILTIN)->world_shader;
    if (!data->frame.ready) {
        PRINT_ERROR("render_view_world_on_render needs render_view_world_on_prepare first.");
        return false;
    }
    data->frame.ready = false;
    const b8 gpu_cull = data->frame.gpu_cull;
    const b8 world_mdi = data->frame.world_mdi;
    const b8 cubes_active = data->frame.cubes_active;
    const u64 cube_indirect_offset = data->frame.cube_indirect_offset;

    RENDERER_GRAPHICS_SETTINGS gfx = renderer_graphics_settings_get();
    const RENDER_OBJECT_LIST* list = packet->objects;
    u32 object_count = list ? list->count : 0;

    for (u32 p = 0; p < self->renderpass_count; ++p) {
        RENDERPASS* pass = &self->passes[p];
        RENDER_TARGET* target = renderer_pass_target_get(pass, render_target_index);
        if (!target || !renderer_renderpass_begin(pass, target)) {
            renderer_gpu_timing_scope_end(RHI_GPU_TIMING_SCOPE_WORLD);
            PRINT_ERROR("render_view_world_on_render pass index %u failed to start.", p);
            return false;
        }
        renderer_viewport_reset();
        renderer_scissor_reset();

        b8 mdi_drawn = false;
        if (world_mdi && data->frame.world_range_count > 0) {
            RHI_MDI_WORLD_GLOBALS mdi_globals;
            material_system_world_globals_get(
                &packet->eyes,
                &packet->ambient_color,
                data->render_mode,
                &mdi_globals);
            mdi_drawn = renderer_mdi_world_draw(pass, &mdi_globals, &data->commands_buf, gpu_cull ? &data->visibility_buf : 0, data->frame.world_ranges, data->frame.world_range_count);
        } else if (world_mdi) {
            mdi_drawn = true;  // Nothing opaque is in view.
        }

        if ((!mdi_drawn && object_count > 0) || packet->transparent_count > 0) {
            WORLD_BINDINGS bindings = {.shader_id = INVALID_ID, .variant = INVALID_ID};
            b8 are_drawn = true;
            // Opaque objects first (unless they are already drawn), shader by shader so that there is little to switch.
            const u32 opaque_count = mdi_drawn ? 0 : (packet->opaque_indices ? packet->opaque_count : object_count);
            u32 shaders = 0, outline_shaders = 0;
            for (u32 n = 0; n < opaque_count; ++n) {
                const u32 index = packet->opaque_indices ? packet->opaque_indices[n] : n;
                const MATERIAL* m = material_system_drawn_get(list->objects[index].draw.material);
                shaders |= 1u << m->material_shader;
                if (m->has_outline) outline_shaders |= 1u << m->material_shader;
            }
            for (u32 s = 0; s < MATERIAL_SHADERS_MAX && are_drawn; ++s) {
                if (!(shaders & (1u << s))) continue;
                for (u32 n = 0; n < opaque_count && are_drawn; ++n) {
                    const u32 index = packet->opaque_indices ? packet->opaque_indices[n] : n;
                    if (list->objects[index].transparent || material_system_drawn_get(list->objects[index].draw.material)->material_shader != s) continue;
                    // world_mdi: the commands are for a single call, so they can't be used here if that call failed.
                    are_drawn = world_object_draw(data, packet, &bindings, index, false, gpu_cull && !world_mdi, frame_number);
                }
            }
            // Outlines are mostly behind their objects, so they come after all of them.
            for (u32 s = 0; s < MATERIAL_SHADERS_MAX && are_drawn; ++s) {
                if (!(outline_shaders & (1u << s))) continue;
                for (u32 n = 0; n < opaque_count && are_drawn; ++n) {
                    const u32 index = packet->opaque_indices ? packet->opaque_indices[n] : n;
                    const MATERIAL* m = material_system_drawn_get(list->objects[index].draw.material);
                    if (list->objects[index].transparent || !m->has_outline || m->material_shader != s) continue;
                    are_drawn = world_object_draw(data, packet, &bindings, index, true, gpu_cull && !world_mdi, frame_number);
                }
            }
            // Then the transparent ones, in their order.
            for (u32 n = 0; n < packet->transparent_count && are_drawn; ++n) {
                are_drawn = world_object_draw(data, packet, &bindings, packet->transparent_indices[n], false, false, frame_number);
            }
            if (!are_drawn) {
                renderer_renderpass_end(pass);
                renderer_gpu_timing_scope_end(RHI_GPU_TIMING_SCOPE_WORLD);
                return false;
            }
            if (bindings.shader_id != INVALID_ID) shader_id = bindings.shader_id;
        }

        if (cubes_active) {
            DIRECTIONAL_LIGHT* dir_light = light_system_directional_light_get();
            GPU_CUBE_DRAW_UNIFORM cube_draw_u;
            yzero_memory(&cube_draw_u, sizeof(cube_draw_u));
            cube_draw_u.view_proj = Matrice4_multiply(packet->eyes.views[0], packet->eyes.projections[0]);
            cube_draw_u.light_dir = dir_light ? dir_light->data.direction : (Vector4){{{-0.5f, -1.0f, -0.5f, 0.0f}}};
            cube_draw_u.light_color = dir_light ? dir_light->data.color : (Vector4){{{1.0f, 0.96f, 0.90f, 1.0f}}};
            cube_draw_u.ambient_color = (Vector4){{{1.0f, 1.0f, 1.0f, 1.0f}}};
            cube_draw_u.camera_pos_time = packet->eyes.positions[0];
            if (packet->eyes.count > 1) {
                cube_draw_u.view_proj_right = Matrice4_multiply(packet->eyes.views[1], packet->eyes.projections[1]);
                cube_draw_u.camera_pos_right = packet->eyes.positions[1];
            }
            renderer_instanced_cubes_draw(
                pass,
                &cube_draw_u,
                packet->eyes.count > 1 ? sizeof(GPU_CUBE_DRAW_UNIFORM) : GPU_CUBE_DRAW_UNIFORM_ONE_EYE_SIZE,
                &data->cube_instances_ssbo,
                &data->cube_visible_indices_ssbo,
                &data->cube_indirect_buf,
                cube_indirect_offset);
        }

        if (!renderer_renderpass_end(pass)) {
            renderer_gpu_timing_scope_end(RHI_GPU_TIMING_SCOPE_WORLD);
            PRINT_ERROR("render_view_world_on_render pass index %u failed to end.", p);
            return false;
        }

        if (!shader_system_after_renderpass(shader_id)) {
            renderer_gpu_timing_scope_end(RHI_GPU_TIMING_SCOPE_WORLD);
            PRINT_ERROR("shader_system_after_renderpass -> BUILTIN_RENDERPASS_WORLD failed. Render frame failed");
            return false;
        }
    }

    //START Build Hi-Z depth pyramid from this frame's depth buffer for next frame's occlusion culling.
    WORLD_HIZ_HISTORY* hiz_history = &data->hiz_history;
    b8 hiz_built = false;
    if (gfx.hiz_occlusion_enabled && gfx.gpu_culling_enabled && data->hiz_ready && self->renderpass_count > 0) {
        RENDERPASS* last_pass = &self->passes[self->renderpass_count - 1];
        RENDER_TARGET* rt = renderer_pass_target_get(last_pass, render_target_index);
        TEXTURE* depth_tex = 0;
        for (u32 a = 0; rt && a < rt->attachment_count; ++a) {
            if (rt->attachments[a].type == RENDER_TARGET_ATTACHMENT_TYPE_DEPTH && rt->attachments[a].texture) {
                depth_tex = rt->attachments[a].texture;
                break;
            }
        }
        if (depth_tex && (depth_tex->flags & TEXTURE_FLAG_DEPTH) != 0 && depth_tex->width > 0 && depth_tex->height > 0) {
            u32 write_slot = (hiz_history->last_slot + 1u) % WORLD_HIZ_SLOT_COUNT;
            u64 ubo_offset = (u64)write_slot * 256u;
            GPU_HIZ_BUILD_UNIFORM hiz_u;
            hiz_u.src_width = depth_tex->width;
            hiz_u.src_height = depth_tex->height;
            hiz_u.slot_offset_floats = write_slot * WORLD_HIZ_SLOT_FLOATS;
            hiz_u.pad0 = 0;

            renderer_texture_transition(depth_tex, RHI_RESOURCE_STATE_DEPTH_ATTACHMENT, RHI_RESOURCE_STATE_SHADER_READ);
            if (renderer_renderbuffer_load_range(&data->hiz_build_ubo, ubo_offset, sizeof(GPU_HIZ_BUILD_UNIFORM), &hiz_u) &&
                gpu_hiz_builder_dispatch(&data->hiz_builder, &data->hiz_build_ubo, ubo_offset, 256u, depth_tex, packet->eyes.count, &data->hiz_pyramid_ssbo)) {
                hiz_history->last_slot = write_slot;
                for (u32 eye = 0; eye < packet->eyes.count; ++eye) {
                    hiz_history->view_projections[eye] = Matrice4_multiply(packet->eyes.views[eye], packet->eyes.projections[eye]);
                }
                hiz_built = true;
            }
            renderer_texture_transition(depth_tex, RHI_RESOURCE_STATE_SHADER_READ, RHI_RESOURCE_STATE_DEPTH_ATTACHMENT);
        }
    }
    hiz_history->valid = hiz_built;
    //END Build Hi-Z depth pyramid.

    renderer_gpu_timing_scope_end(RHI_GPU_TIMING_SCOPE_WORLD);
    return true;
}

// Quicksort for geometry_distance

static void swap(GEOMETRY_DISTANCE* a, GEOMETRY_DISTANCE* b) {
    GEOMETRY_DISTANCE temp = *a;
    *a = *b;
    *b = temp;
}

static i32 partition(GEOMETRY_DISTANCE arr[], i32 low_index, i32 high_index, b8 ascending) {
    GEOMETRY_DISTANCE pivot = arr[high_index];
    i32 i = (low_index - 1);

    for (i32 j = low_index; j <= high_index - 1; ++j) {
        if (ascending) {
            if (arr[j].distance < pivot.distance) {
                ++i;
                swap(&arr[i], &arr[j]);
            }
        } else {
            if (arr[j].distance > pivot.distance) {
                ++i;
                swap(&arr[i], &arr[j]);
            }
        }
    }
    swap(&arr[i + 1], &arr[high_index]);
    return i + 1;
}

static void quick_sort(GEOMETRY_DISTANCE arr[], i32 low_index, i32 high_index, b8 ascending) {
    if (low_index < high_index) {
        i32 partition_index = partition(arr, low_index, high_index, ascending);

        // Independently sort elements before and after the partition index.
        quick_sort(arr, low_index, partition_index - 1, ascending);
        quick_sort(arr, partition_index + 1, high_index, ascending);
    }
}
