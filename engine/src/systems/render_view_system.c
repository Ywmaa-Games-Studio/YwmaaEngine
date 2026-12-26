#include "render_view_system.h"

#include "data_structures/darray.h"
#include "data_structures/hashtable.h"
#include "core/logger.h"
#include "core/ymemory.h"
#include "core/ystring.h"
#include "renderer/renderer_frontend.h"

// TODO: temporary - make factory and register instead.
#include "renderer/views/render_view_world.h"
#include "renderer/views/render_view_ui.h"
#include "renderer/views/render_view_skybox.h"
#include "renderer/views/render_view_pick.h"
typedef struct RENDER_VIEW_SYSTEM_STATE {
    HASHTABLE lookup;
    void* table_block;
    u32 max_view_count;
    RENDER_VIEW* registered_views;
} RENDER_VIEW_SYSTEM_STATE;

static RENDER_VIEW_SYSTEM_STATE* state_ptr = 0;

b8 render_view_system_init(u64* memory_requirement, void* state, void* config) {
    RENDER_VIEW_SYSTEM_CONFIG* typed_config = (RENDER_VIEW_SYSTEM_CONFIG*)config;
    if (typed_config->max_view_count == 0) {
        PRINT_ERROR("render_view_system_init - config.max_view_count must be > 0.");
        return false;
    }

    // Block of memory will contain state structure, then block for hashtable, then block for array.
    u64 struct_requirement = sizeof(RENDER_VIEW_SYSTEM_STATE);
    u64 hashtable_requirement = sizeof(u16) * typed_config->max_view_count;
    u64 array_requirement = sizeof(RENDER_VIEW) * typed_config->max_view_count;
    *memory_requirement = struct_requirement + hashtable_requirement + array_requirement;

     if (!state) {
        return true;
    }

    state_ptr = state;
    state_ptr->max_view_count = typed_config->max_view_count;

    // The hashtable block is after the state. Already allocated, so just set the pointer.
    u64 addr = (u64)state_ptr;
    state_ptr->table_block = (void*)((u64)addr + struct_requirement);

    // Array block is after hashtable.
    state_ptr->registered_views = (void*)((u64)state_ptr->table_block + hashtable_requirement);

    // Create a hashtable for view lookups.
    hashtable_create(sizeof(u16), state_ptr->max_view_count, state_ptr->table_block, false, &state_ptr->lookup);
    // Fill the hashtable with invalid ids
    u16 invalid_id = INVALID_ID_U16;
    hashtable_fill(&state_ptr->lookup, &invalid_id);

    // Fill the array with invalid entries.
    for (u32 i = 0; i < state_ptr->max_view_count; ++i) {
        state_ptr->registered_views[i].id = INVALID_ID_U16;
    }

    return true;
}

static void view_memory_free(RENDER_VIEW* view) {
    string_free((char*)view->name);
    yfree(view->passes);
    view->name = 0;
    view->passes = 0;
}

void render_view_system_shutdown(void* state) {
    // Destroy all views in the system.
    for (u32 i = 0; i < state_ptr->max_view_count; ++i) {
        RENDER_VIEW* view = &state_ptr->registered_views[i];
        if (view->id != INVALID_ID_U16) {
            // Call its destroy routine first.
            view->on_destroy(view);

            // Destroy its renderpasses.
            for (u32 p = 0; p < view->renderpass_count; ++p) {
                renderer_renderpass_destroy(&view->passes[p]);
            }
            view_memory_free(view);

            view->id = INVALID_ID_U16;
        }
    }
    state_ptr = 0;
}

b8 render_view_system_create(const RENDER_VIEW_CONFIG* config) {
    if (!config) {
        PRINT_ERROR("render_view_system_create requires a pointer to a valid config.");
        return false;
    }

    if(!config->name || string_length(config->name) < 1) {
        PRINT_ERROR("render_view_system_create: name is required");
        return false;
    }

    if (config->pass_count < 1) {
        PRINT_ERROR("render_view_system_create - Config must have at least one renderpass.");
        return false;
    }

    u16 id = INVALID_ID_U16;
    // Make sure there is not already an entry with this name already registered.
    hashtable_get(&state_ptr->lookup, config->name, &id);
    if (id != INVALID_ID_U16) {
        PRINT_ERROR("render_view_system_create - A view named '%s' already exists. A new one will not be created.", config->name);
        return false;
    }

    // Find a new id.
    for (u32 i = 0; i < state_ptr->max_view_count; ++i) {
        if (state_ptr->registered_views[i].id == INVALID_ID_U16) {
            id = i;
            break;
        }
    }

    // Make sure a valid entry was found.
    if (id == INVALID_ID_U16) {
        PRINT_ERROR("render_view_system_create - No available space for a new view. Change system config to account for more.");
        return false;
    }

    RENDER_VIEW* view = &state_ptr->registered_views[id];
    view->id = id;
    view->type = config->type;
    view->name = string_duplicate(config->name);
    view->custom_shader_name = config->custom_shader_name;
    view->renderpass_count = config->pass_count;
    view->passes = yallocate_aligned(sizeof(RENDERPASS) * view->renderpass_count, 8, MEMORY_TAG_ARRAY);

    // Create the renderpasses according to configuration.
    for (u32 i = 0; i < view->renderpass_count; ++i) {
        if (!renderer_renderpass_create(&config->passes[i], &view->passes[i])) {
            PRINT_ERROR("render_view_system_create - Failed to create renderpass '%s'", config->passes[i].name);

            return false;
        }
    }

    // TODO: Assign these function pointers to known functions based on the view type.
    // TODO: Factory pattern (with register, etc. for each type)?
    view->on_prepare = 0;
    if (config->type == RENDERER_VIEW_KNOWN_TYPE_WORLD) {
        view->on_packet_build = render_view_world_on_packet_build;      // For building the packet
        view->on_packet_destroy = render_view_world_on_packet_destroy;  // For destroying the packet.
        view->on_prepare = render_view_world_on_prepare;                // For work before the renderpass
        view->on_render = render_view_world_on_render;                  // For rendering the packet
        view->on_create = render_view_world_on_create;
        view->on_destroy = render_view_world_on_destroy;
        view->on_resize = render_view_world_on_resize;
        view->attachment_target_regenerate = 0;
    } else if (config->type == RENDERER_VIEW_KNOWN_TYPE_UI) {
        view->on_packet_build = render_view_ui_on_packet_build;      // For building the packet
        view->on_packet_destroy = render_view_ui_on_packet_destroy;  // For destroying the packet.
        view->on_prepare = render_view_ui_on_prepare;                // For work before the renderpass
        view->on_render = render_view_ui_on_render;                  // For rendering the packet
        view->on_create = render_view_ui_on_create;
        view->on_destroy = render_view_ui_on_destroy;
        view->on_resize = render_view_ui_on_resize;
        view->attachment_target_regenerate = 0;
    } else if (config->type == RENDERER_VIEW_KNOWN_TYPE_SKYBOX) {
        view->on_packet_build = render_view_skybox_on_packet_build;      // For building the packet
        view->on_packet_destroy = render_view_skybox_on_packet_destroy;  // For destroying the packet.
        view->on_render = render_view_skybox_on_render;                  // For rendering the packet
        view->on_create = render_view_skybox_on_create;
        view->on_destroy = render_view_skybox_on_destroy;
        view->on_resize = render_view_skybox_on_resize;
        view->attachment_target_regenerate = 0;
    } else if (config->type == RENDERER_VIEW_KNOWN_TYPE_PICK) {
        view->on_packet_build = render_view_pick_on_packet_build;      // For building the packet
        view->on_packet_destroy = render_view_pick_on_packet_destroy;  // For destroying the packet.
        view->on_render = render_view_pick_on_render;                  // For rendering the packet
        view->on_create = render_view_pick_on_create;
        view->on_destroy = render_view_pick_on_destroy;
        view->on_resize = render_view_pick_on_resize;
        view->attachment_target_regenerate = render_view_pick_attachment_target_regenerate;
    }

    // Call the on create
    if (!view->on_create(view)) {
        PRINT_ERROR("Failed to create view.");
        view_memory_free(view);
        yzero_memory(&state_ptr->registered_views[id], sizeof(RENDER_VIEW));
        return false;
    }

    render_view_system_render_targets_regenerate(view);

    // Update the hashtable entry.
    hashtable_set(&state_ptr->lookup, config->name, &id);

    return true;
}

void render_view_system_on_window_resize(u32 width, u32 height) {
    // Send to all views
    for (u32 i = 0; i < state_ptr->max_view_count; ++i) {
        if (state_ptr->registered_views[i].id != INVALID_ID_U16) {
            state_ptr->registered_views[i].on_resize(&state_ptr->registered_views[i], width, height);
        }
    }
}

RENDER_VIEW* render_view_system_get(const char* name) {
    if (state_ptr) {
        u16 id = INVALID_ID_U16;
        hashtable_get(&state_ptr->lookup, name, &id);
        if (id != INVALID_ID_U16) {
            return &state_ptr->registered_views[id];
        }
    }
    return 0;
}

b8 render_view_system_packet_build(const RENDER_VIEW* view, struct LINEAR_ALLOCATOR* frame_allocator, void* data, struct RENDER_VIEW_PACKET* out_packet){
    if (view && out_packet) {
        return view->on_packet_build(view, frame_allocator, data, out_packet);
    }

    PRINT_ERROR("render_view_system_packet_build requires valid pointers to a view and a packet.");
    return false;
}

b8 render_view_system_on_prepare(const RENDER_VIEW* view, const RENDER_VIEW_PACKET* packet, u64 frame_number, u64 render_target_index) {
    if (view && packet) {
        return !view->on_prepare || view->on_prepare(view, packet, frame_number, render_target_index);
    }

    PRINT_ERROR("render_view_system_on_prepare requires valid pointers to a view and a packet.");
    return false;
}

b8 render_view_system_on_render(const RENDER_VIEW* view, const RENDER_VIEW_PACKET* packet, u64 frame_number, u64 render_target_index) {
    if (view && packet) {
        return view->on_render(view, packet, frame_number, render_target_index);
    }

    PRINT_ERROR("render_view_system_on_render requires a valid pointer to a data.");
    return false;
}

void render_view_system_render_targets_regenerate(RENDER_VIEW* view) {
    // Create render targets for each. TODO: Should be configurable.

    for (u64 r = 0; r < view->renderpass_count; ++r) {
        RENDERPASS* pass = &view->passes[r];

        // If this pass references default swapchain attachments, resize pass->targets
        // when the backend changes swapchain image count across a recreate.
        b8 uses_default_attachment = false;
        if (pass->render_target_count > 0 && pass->targets && pass->targets[0].attachment_count > 0) {
            for (u32 a = 0; a < pass->targets[0].attachment_count; ++a) {
                if (pass->targets[0].attachments[a].source == RENDER_TARGET_ATTACHMENT_SOURCE_DEFAULT) {
                    uses_default_attachment = true;
                    break;
                }
            }
        }
        if (uses_default_attachment) {
            u8 new_count = renderer_window_attachment_count_get();
            if (new_count > 0 && new_count != pass->render_target_count) {
                u32 att_count = pass->targets[0].attachment_count;
                RENDER_TARGET_ATTACHMENT* template_atts = (RENDER_TARGET_ATTACHMENT*)yallocate_aligned(
                    sizeof(RENDER_TARGET_ATTACHMENT) * att_count, 8, MEMORY_TAG_ARRAY);
                ycopy_memory(template_atts, pass->targets[0].attachments, sizeof(RENDER_TARGET_ATTACHMENT) * att_count);

                for (u8 i = 0; i < pass->render_target_count; ++i) {
                    renderer_render_target_destroy(&pass->targets[i], true);
                }
                yfree(pass->targets);

                pass->render_target_count = new_count;
                pass->targets = (RENDER_TARGET*)yallocate_aligned(
                    sizeof(RENDER_TARGET) * new_count, 8, MEMORY_TAG_ARRAY);
                yzero_memory(pass->targets, sizeof(RENDER_TARGET) * new_count);
                for (u8 i = 0; i < new_count; ++i) {
                    RENDER_TARGET* t = &pass->targets[i];
                    t->attachment_count = att_count;
                    t->attachments = (RENDER_TARGET_ATTACHMENT*)yallocate_aligned(
                        sizeof(RENDER_TARGET_ATTACHMENT) * att_count, 8, MEMORY_TAG_ARRAY);
                    ycopy_memory(t->attachments, template_atts, sizeof(RENDER_TARGET_ATTACHMENT) * att_count);
                    for (u32 a = 0; a < att_count; ++a) {
                        t->attachments[a].texture = 0;
                    }
                }
                yfree(template_atts);
            }
        }

        for (u8 i = 0; i < pass->render_target_count; ++i) {
            RENDER_TARGET* target = &pass->targets[i];
            // Destroy the old first if it exists.
            // TODO: check if a resize is actually needed for this target.
            renderer_render_target_destroy(target, false);

            for (u32 a = 0; a < target->attachment_count; ++a) {
                RENDER_TARGET_ATTACHMENT* attachment = &target->attachments[a];
                if (attachment->source == RENDER_TARGET_ATTACHMENT_SOURCE_DEFAULT) {
                    if (attachment->type == RENDER_TARGET_ATTACHMENT_TYPE_COLOR) {
                        attachment->texture = attachment->is_hdr ? renderer_hdr_attachment_get(i) : renderer_window_attachment_get(i);
                    } else if (attachment->type == RENDER_TARGET_ATTACHMENT_TYPE_DEPTH) {
                        attachment->texture = renderer_depth_attachment_get(i);
                    } else {
                        PRINT_ERROR("Unsupported attachment type: 0x%x", attachment->type);
                        continue;
                    }
                } else if (attachment->source == RENDER_TARGET_ATTACHMENT_SOURCE_VIEW) {
                    if (!view->attachment_target_regenerate) {
                        PRINT_ERROR("RENDER_TARGET_ATTACHMENT_SOURCE_VIEW configured for an attachment whose view does not support this operation.");
                        continue;
                    } else {
                        if (!view->attachment_target_regenerate(view, r, attachment)) {
                            PRINT_ERROR("View failed to regenerate attachment target for attachment type: 0x%x", attachment->type);
                        }
                    }
                }
            }

            // Create the render target.
            renderer_render_target_create(
                target->attachment_count,
                target->attachments,
                pass,
                // NOTE: just going off the first attachment size here, but should be enough for most cases.
                target->attachments[0].texture->width,
                target->attachments[0].texture->height,
                &pass->targets[i]);
        }
    }
}

b8 render_view_system_default_views_configure(u32 width, u32 height, RENDER_VIEW_CONFIG** out_views_darray) {
    if (!out_views_darray) {
        return false;
    }

    RENDER_VIEW_CONFIG* views = darray_create(RENDER_VIEW_CONFIG);
    u8 target_count = renderer_window_attachment_count_get();

    // Skybox view.
    RENDER_VIEW_CONFIG skybox_config = {0};
    skybox_config.type = RENDERER_VIEW_KNOWN_TYPE_SKYBOX;
    skybox_config.name = "skybox";
    skybox_config.view_matrix_source = RENDER_VIEW_VIEW_MATRIX_SOURCE_SCENE_CAMERA;
    skybox_config.passes = darray_create(RENDERPASS_CONFIG);

    RENDERPASS_CONFIG skybox_pass = {0};
    skybox_pass.name = "renderpass.builtin.skybox";
    skybox_pass.render_area = (Vector4){{{0, 0, (f32)width, (f32)height}}};
    skybox_pass.clear_color = (Vector4){{{0.0f, 0.0f, 0.2f, 1.0f}}};
    // The world is drawn in the same pass, so its depth buffer is cleared here too.
    skybox_pass.clear_flags = RENDERPASS_CLEAR_COLOR_BUFFER_FLAG | RENDERPASS_CLEAR_DEPTH_BUFFER_FLAG | RENDERPASS_CLEAR_STENCIL_BUFFER_FLAG;
    skybox_pass.depth = 1.0f;
    skybox_pass.stencil = 0;
    skybox_pass.target.attachments = darray_create(RENDER_TARGET_ATTACHMENT_CONFIG);

    RENDER_TARGET_ATTACHMENT_CONFIG skybox_target_color = {0};
    skybox_target_color.type = RENDER_TARGET_ATTACHMENT_TYPE_COLOR;
    skybox_target_color.source = RENDER_TARGET_ATTACHMENT_SOURCE_DEFAULT;
    skybox_target_color.load_operation = RENDER_TARGET_ATTACHMENT_LOAD_OPERATION_DONT_CARE;
    skybox_target_color.store_operation = RENDER_TARGET_ATTACHMENT_STORE_OPERATION_STORE;
    skybox_target_color.present_after = false;
    skybox_target_color.is_hdr = true;
    darray_push(skybox_pass.target.attachments, skybox_target_color);

    RENDER_TARGET_ATTACHMENT_CONFIG skybox_target_depth = {0};
    skybox_target_depth.type = RENDER_TARGET_ATTACHMENT_TYPE_DEPTH;
    skybox_target_depth.source = RENDER_TARGET_ATTACHMENT_SOURCE_DEFAULT;
    skybox_target_depth.load_operation = RENDER_TARGET_ATTACHMENT_LOAD_OPERATION_DONT_CARE;
    skybox_target_depth.store_operation = RENDER_TARGET_ATTACHMENT_STORE_OPERATION_STORE;
    skybox_target_depth.present_after = false;
    darray_push(skybox_pass.target.attachments, skybox_target_depth);
    skybox_pass.target.attachment_count = darray_length(skybox_pass.target.attachments);
    skybox_pass.render_target_count = target_count;

    darray_push(skybox_config.passes, skybox_pass);
    skybox_config.pass_count = darray_length(skybox_config.passes);
    darray_push(views, skybox_config);

    // World view.
    RENDER_VIEW_CONFIG world_config = {0};
    world_config.type = RENDERER_VIEW_KNOWN_TYPE_WORLD;
    world_config.name = "world";
    world_config.view_matrix_source = RENDER_VIEW_VIEW_MATRIX_SOURCE_SCENE_CAMERA;
    world_config.passes = darray_create(RENDERPASS_CONFIG);

    RENDERPASS_CONFIG world_pass = {0};
    world_pass.name = "renderpass.builtin.world";
    world_pass.render_area = (Vector4){{{0, 0, (f32)width, (f32)height}}};
    world_pass.clear_color = (Vector4){{{0.0f, 0.0f, 0.2f, 1.0f}}};
    world_pass.clear_flags = RENDERPASS_CLEAR_DEPTH_BUFFER_FLAG | RENDERPASS_CLEAR_STENCIL_BUFFER_FLAG;
    world_pass.depth = 1.0f;
    world_pass.stencil = 0;
    world_pass.target.attachments = darray_create(RENDER_TARGET_ATTACHMENT_CONFIG);

    RENDER_TARGET_ATTACHMENT_CONFIG world_target_color = {0};
    world_target_color.type = RENDER_TARGET_ATTACHMENT_TYPE_COLOR;
    world_target_color.source = RENDER_TARGET_ATTACHMENT_SOURCE_DEFAULT;
    world_target_color.load_operation = RENDER_TARGET_ATTACHMENT_LOAD_OPERATION_LOAD;
    world_target_color.store_operation = RENDER_TARGET_ATTACHMENT_STORE_OPERATION_STORE;
    world_target_color.present_after = false;
    world_target_color.is_hdr = true;
    darray_push(world_pass.target.attachments, world_target_color);

    RENDER_TARGET_ATTACHMENT_CONFIG world_target_depth = {0};
    world_target_depth.type = RENDER_TARGET_ATTACHMENT_TYPE_DEPTH;
    world_target_depth.source = RENDER_TARGET_ATTACHMENT_SOURCE_DEFAULT;
    world_target_depth.load_operation = RENDER_TARGET_ATTACHMENT_LOAD_OPERATION_DONT_CARE;
    world_target_depth.store_operation = RENDER_TARGET_ATTACHMENT_STORE_OPERATION_STORE;
    world_target_depth.present_after = false;
    darray_push(world_pass.target.attachments, world_target_depth);
    world_pass.target.attachment_count = darray_length(world_pass.target.attachments);
    world_pass.render_target_count = target_count;

    darray_push(world_config.passes, world_pass);
    world_config.pass_count = darray_length(world_config.passes);
    darray_push(views, world_config);

    // UI view.
    RENDER_VIEW_CONFIG ui_view_config = {0};
    ui_view_config.type = RENDERER_VIEW_KNOWN_TYPE_UI;
    ui_view_config.name = "ui";
    ui_view_config.view_matrix_source = RENDER_VIEW_VIEW_MATRIX_SOURCE_SCENE_CAMERA;
    ui_view_config.passes = darray_create(RENDERPASS_CONFIG);

    RENDERPASS_CONFIG ui_pass = {0};
    ui_pass.name = "renderpass.builtin.ui";
    ui_pass.render_area = (Vector4){{{0, 0, (f32)width, (f32)height}}};
    ui_pass.clear_color = (Vector4){{{0.0f, 0.0f, 0.2f, 1.0f}}};
    ui_pass.clear_flags = RENDERPASS_CLEAR_NONE_FLAG;
    ui_pass.depth = 1.0f;
    ui_pass.stencil = 0;
    ui_pass.target.attachments = darray_create(RENDER_TARGET_ATTACHMENT_CONFIG);

    RENDER_TARGET_ATTACHMENT_CONFIG ui_target_attachment = {0};
    ui_target_attachment.type = RENDER_TARGET_ATTACHMENT_TYPE_COLOR;
    ui_target_attachment.source = RENDER_TARGET_ATTACHMENT_SOURCE_DEFAULT;
    ui_target_attachment.load_operation = RENDER_TARGET_ATTACHMENT_LOAD_OPERATION_LOAD;
    ui_target_attachment.store_operation = RENDER_TARGET_ATTACHMENT_STORE_OPERATION_STORE;
    ui_target_attachment.present_after = true;
    darray_push(ui_pass.target.attachments, ui_target_attachment);
    ui_pass.target.attachment_count = darray_length(ui_pass.target.attachments);
    ui_pass.render_target_count = target_count;

    darray_push(ui_view_config.passes, ui_pass);
    ui_view_config.pass_count = darray_length(ui_view_config.passes);
    darray_push(views, ui_view_config);

    // Pick view (world + UI offscreen pick passes).
    RENDER_VIEW_CONFIG pick_view_config = {0};
    pick_view_config.type = RENDERER_VIEW_KNOWN_TYPE_PICK;
    pick_view_config.name = "pick";
    pick_view_config.view_matrix_source = RENDER_VIEW_VIEW_MATRIX_SOURCE_SCENE_CAMERA;
    pick_view_config.passes = darray_create(RENDERPASS_CONFIG);

    RENDERPASS_CONFIG world_pick_pass = {0};
    world_pick_pass.name = "renderpass.builtin.worldpick";
    world_pick_pass.render_area = (Vector4){{{0, 0, (f32)width, (f32)height}}};
    world_pick_pass.clear_color = (Vector4){{{1.0f, 1.0f, 1.0f, 1.0f}}};
    world_pick_pass.clear_flags = RENDERPASS_CLEAR_COLOR_BUFFER_FLAG | RENDERPASS_CLEAR_DEPTH_BUFFER_FLAG;
    world_pick_pass.depth = 1.0f;
    world_pick_pass.stencil = 0;
    world_pick_pass.target.attachments = darray_create(RENDER_TARGET_ATTACHMENT_CONFIG);

    RENDER_TARGET_ATTACHMENT_CONFIG world_pick_color = {0};
    world_pick_color.type = RENDER_TARGET_ATTACHMENT_TYPE_COLOR;
    world_pick_color.source = RENDER_TARGET_ATTACHMENT_SOURCE_VIEW;
    world_pick_color.load_operation = RENDER_TARGET_ATTACHMENT_LOAD_OPERATION_DONT_CARE;
    world_pick_color.store_operation = RENDER_TARGET_ATTACHMENT_STORE_OPERATION_STORE;
    world_pick_color.present_after = false;
    darray_push(world_pick_pass.target.attachments, world_pick_color);

    RENDER_TARGET_ATTACHMENT_CONFIG world_pick_depth = {0};
    world_pick_depth.type = RENDER_TARGET_ATTACHMENT_TYPE_DEPTH;
    world_pick_depth.source = RENDER_TARGET_ATTACHMENT_SOURCE_VIEW;
    world_pick_depth.load_operation = RENDER_TARGET_ATTACHMENT_LOAD_OPERATION_DONT_CARE;
    world_pick_depth.store_operation = RENDER_TARGET_ATTACHMENT_STORE_OPERATION_STORE;
    world_pick_depth.present_after = false;
    darray_push(world_pick_pass.target.attachments, world_pick_depth);
    world_pick_pass.target.attachment_count = darray_length(world_pick_pass.target.attachments);
    world_pick_pass.render_target_count = 1;
    darray_push(pick_view_config.passes, world_pick_pass);

    RENDERPASS_CONFIG ui_pick_pass = {0};
    ui_pick_pass.name = "renderpass.builtin.uipick";
    ui_pick_pass.render_area = (Vector4){{{0, 0, (f32)width, (f32)height}}};
    ui_pick_pass.clear_color = (Vector4){{{1.0f, 1.0f, 1.0f, 1.0f}}};
    ui_pick_pass.clear_flags = RENDERPASS_CLEAR_NONE_FLAG;
    ui_pick_pass.depth = 1.0f;
    ui_pick_pass.stencil = 0;
    ui_pick_pass.target.attachments = darray_create(RENDER_TARGET_ATTACHMENT_CONFIG);

    RENDER_TARGET_ATTACHMENT_CONFIG ui_pick_color = {0};
    ui_pick_color.type = RENDER_TARGET_ATTACHMENT_TYPE_COLOR;
    ui_pick_color.source = RENDER_TARGET_ATTACHMENT_SOURCE_VIEW;
    ui_pick_color.load_operation = RENDER_TARGET_ATTACHMENT_LOAD_OPERATION_LOAD;
    ui_pick_color.store_operation = RENDER_TARGET_ATTACHMENT_STORE_OPERATION_STORE;
    ui_pick_color.present_after = false;
    darray_push(ui_pick_pass.target.attachments, ui_pick_color);
    ui_pick_pass.target.attachment_count = darray_length(ui_pick_pass.target.attachments);
    ui_pick_pass.render_target_count = 1;
    darray_push(pick_view_config.passes, ui_pick_pass);

    pick_view_config.pass_count = darray_length(pick_view_config.passes);
    darray_push(views, pick_view_config);

    *out_views_darray = views;
    return true;
}

void render_view_system_configs_destroy(RENDER_VIEW_CONFIG* views_darray) {
    if (!views_darray) {
        return;
    }
    u32 view_count = darray_length(views_darray);
    for (u32 v = 0; v < view_count; ++v) {
        RENDER_VIEW_CONFIG* view = &views_darray[v];
        if (view->passes) {
            u32 pass_count = darray_length(view->passes);
            for (u32 p = 0; p < pass_count; ++p) {
                if (view->passes[p].target.attachments) {
                    darray_destroy(view->passes[p].target.attachments);
                }
            }
            darray_destroy(view->passes);
        }
    }
    darray_destroy(views_darray);
}
