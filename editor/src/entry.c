// The editor as a program: the engine with editor_lib (docs/roadmap-editor.md) as its application.
#include <entry.h>

#include <core/ymemory.h>
#include <core/plugin_loader.h>
#include <renderer/render_scene.h>
#include <renderer/renderer_frontend.h>
#include <systems/ui_host_system.h>
#include <ywmaa_ui_plugin_main.h>

#include <editor.h>

#include "run.h"

typedef struct EDITOR_PROGRAM {
    EDITOR* editor;
    struct RENDER_SCENE* scene;  // what the editor's viewport shows
} EDITOR_PROGRAM;

static const char* program_path = "";

void editor_program_set(const char* path) {
    program_path = path;
}

void ui_configure(APPLICATION* application) {
    static const UI_SYSTEM_CONFIG ui = {.font = "NotoSansArabic", .icon_font = {.name = "Lucide"}, .fallback_fonts = {{.name = "NotoSansCJK", .face_index = 2}}};
    UI_HOST_SYSTEM_CONFIG* config = &application->app_config.ui_config;
    config->plugins[config->plugin_count++] = (UI_PLUGIN_CONFIG){.name = "ywmaa_ui", .config = &ui};
    application->app_config.frame_allocator_size = KIBIBYTES(256);
}

static b8 boot(APPLICATION* application) {
    application->state = yallocate_aligned(sizeof(EDITOR_PROGRAM), 8, MEMORY_TAG_GAME);
    yzero_memory(application->state, sizeof(EDITOR_PROGRAM));
    ui_configure(application);
    return true;
}

static b8 init(APPLICATION* application) {
    EDITOR_PROGRAM* program = application->state;
    program->scene = render_scene_create(true);
    program->editor = editor_create(&(EDITOR_CONFIG){.project = engine_project_get(), .render_scene = program->scene, .program = program_path});
    return program->scene && program->editor;
}

static b8 update(APPLICATION* application, struct FRAME_DATA* frame) {
    (void)frame;
    EDITOR_PROGRAM* program = application->state;
    editor_build(program->editor);
    return true;
}

static b8 render(APPLICATION* application, struct RENDER_PACKET* packet, struct FRAME_DATA* frame) {
    (void)application;
    // The window has only the UI. The scene is in a texture (renderer/camera_texture.h).
    return render_scene_build_packet(0, 0, 1.0f, ui_host_draw_layers_get(), frame, packet);
}

static void on_resize(APPLICATION* application, u32 width, u32 height) {
    (void)application;
    (void)width;
    (void)height;
}

static void shutdown(APPLICATION* application) {
    EDITOR_PROGRAM* program = application->state;
    editor_destroy(program->editor);
    if (program->scene) render_scene_destroy(program->scene);
    yfree(program);
    application->state = 0;
}

b8 create_application(APPLICATION* out_application) {
    out_application->app_config.start_pos_x = 100;
    out_application->app_config.start_pos_y = 100;
    out_application->app_config.start_width = 1280;
    out_application->app_config.start_height = 720;
    if (run_is_wanted()) {
        run_application_set(out_application);
    } else {
        out_application->app_config.name = "Ywmaa Editor";
        out_application->boot = boot;
        out_application->init = init;
        out_application->update = update;
        out_application->render = render;
        out_application->on_resize = on_resize;
        out_application->shutdown = shutdown;
    }

    const char* renderer = renderer_plugin_name_get(out_application->app_config.renderer_backend_api);
    if (!renderer || !plugin_create_interface(renderer, &out_application->render_plugin, sizeof(RENDERER_PLUGIN))) {
        PRINT_ERROR("Failed to create the renderer plugin.");
        return false;
    }
    return true;
}

b8 init_application(APPLICATION* application) {
    (void)application;
    return true;
}
