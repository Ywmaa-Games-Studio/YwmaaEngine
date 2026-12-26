#include "test_manager.h"

#include "assets/asset_cooker_tests.h"
#include "assets/asset_registry_tests.h"
#include "audio/yaudio_tests.h"
#include "core/asset_id_tests.h"
#include "core/job_system_tests.h"
#include "core/language_tests.h"
#include "core/plugin_schedule_tests.h"
#include "core/project_tests.h"
#include "core/threading_determinism_tests.h"
#include "core/yname_tests.h"
#include "core/ystring_tests.h"
#include "core/ytext_tests.h"
#include "core/yreflect_tests.h"
#include "editor/editor_file_tests.h"
#include "editor/editor_scene_tests.h"
#include "editor/editor_viewport_tests.h"
#include "editor/editor_settings_tests.h"
#include "io/vfs_tests.h"
#include "io/folder_view_tests.h"
#include "io/picked_tests.h"
#include "memory/linear_allocator_tests.h"
#include "variants/hashtable_tests.h"
#include "input/input_tests.h"
#include "input/input_action_tests.h"
#include "input/input_gamepad_tests.h"
#include "input/input_gesture_tests.h"
#include "platform/file_drop_tests.h"
#include "platform/pen_tests.h"
#include "platform/text_input_tests.h"
#include "platform/shell_tests.h"
#include "platform/window_tests.h"
#include "platform/x11_pointer_tests.h"
#include "platform/xr_hand_tests.h"
#include "ui/ui_access_tests.h"
#include "ui/ui_language_tests.h"
#include "ui/ui_layout_tests.h"
#include "ui/ui_browser_page_tests.h"
#include "ui/ui_text_layout_tests.h"
#include "ui/ui_text_tests.h"
#include "ui/ui_html_tests.h"
#include "ui/ui_host_tests.h"
#include "ui/ui_gui_tests.h"
#include "ui/ui_nav_tests.h"
#include "ui/ui_text_edit_tests.h"
#include "ui/ui_widget_tests.h"
#include "ui/ui_file_picker_tests.h"
#include "ui/ui_inspector_tests.h"
#include "ui/ui_theme_tests.h"
#include "ui/ui_dock_window_tests.h"
#include "ui/ui_drag_out_tests.h"
#include "scene/property_tests.h"
#include "scene/scene_file_tests.h"
#include "scene/scene_inherit_tests.h"
#include "scene/scene_undo_tests.h"
#include "core/yundo_tests.h"
#include "scene/scene_tree_tests.h"
#include "scene/yworld_jobs_tests.h"
#include "scene/yworld_tests.h"
#include "renderer/render_graph_tests.h"
#include "renderer/render_extract_tests.h"
#include "renderer/shadow_map_tests.h"
#include "renderer/skinning_tests.h"
#include "renderer/ibl_baker_tests.h"
#include "renderer/renderer_boundary_tests.h"
#include "renderer/render_scene_tests.h"
#include "renderer/gpu_driven_tests.h"
#include "renderer/ambient_occlusion_tests.h"
#include "renderer/light_grid_tests.h"
#include "renderer/material_buffer_tests.h"
#include "renderer/material_shader_tests.h"
#include "renderer/debug_lines_tests.h"
#include "renderer/shader_preprocessor_tests.h"
#include "resources/image_mips_tests.h"
#include "resources/texture_compress_tests.h"
#include "resources/animation_tests.h"
#include "physics/yphysics_tests.h"
#include "resources/image_png_tests.h"
#include "resources/material_tests.h"

#include <core/logger.h>
#include <core/ymemory.h>

int main(int argument_count, char** arguments) {
#ifdef YUI_YWMAA
    editor_file_libraries_set(argument_count - 1, arguments + 1);
#else
    (void)argument_count;
    (void)arguments;
#endif
    // The memory system must be up before anything allocates, test manager included.
    MEMORY_SYSTEM_CONFIG memory_config = {0};
    if (!memory_system_init(memory_config)) {
        PRINT_ERROR("Failed to initialize the memory system.");
        return 1;
    }

    test_manager_init();

    // TODO: add test registrations here.
    linear_allocator_register_tests();
    language_register_tests();
    asset_id_register_tests();
    job_system_register_tests();
    yphysics_register_tests();
    plugin_schedule_register_tests();
    threading_determinism_register_tests();
    yname_register_tests();
    ystring_register_tests();
    vfs_register_tests();
    folder_view_register_tests();
    picked_register_tests();
    ytext_register_tests();
    yreflect_register_tests();
    property_register_tests();
    asset_registry_register_tests();
    asset_cooker_register_tests();
    project_register_tests();

    yaudio_register_tests();
    hashtable_register_tests();
    input_register_tests();
    input_action_register_tests();
    input_gamepad_register_tests();
    input_gesture_register_tests();
    file_drop_register_tests();
    text_input_register_tests();
    pen_register_tests();
    xr_hand_register_tests();
    x11_pointer_register_tests();
    window_register_tests();
    shell_register_tests();
#ifdef YUI_YWMAA
    ui_layout_register_tests();
    ui_browser_page_register_tests();
    ui_text_layout_register_tests();
    ui_text_register_tests();
    ui_html_register_tests();
    ui_text_edit_register_tests();
    ui_widget_register_tests();
    ui_file_picker_register_tests();
    ui_theme_register_tests();
    ui_dock_window_register_tests();
    ui_drag_out_register_tests();
    ui_inspector_register_tests();
    ui_access_register_tests();
    ui_language_register_tests();
    editor_settings_register_tests();
    editor_scene_register_tests();
    editor_file_register_tests();
    editor_viewport_register_tests();
#endif
    ui_host_register_tests();
    ui_gui_register_tests();
    ui_nav_register_tests();
    yworld_register_tests();
    yworld_jobs_register_tests();
    scene_tree_register_tests();
    scene_file_register_tests();
    scene_inherit_register_tests();
    yundo_register_tests();
    scene_undo_register_tests();
    render_graph_register_tests();
    render_extract_register_tests();
    shadow_map_register_tests();
    ibl_baker_register_tests();
    renderer_boundary_register_tests();
    render_scene_register_tests();
    gpu_driven_register_tests();
    light_grid_register_tests();
    material_buffer_register_tests();
    material_shader_register_tests();
    debug_lines_register_tests();
    ambient_occlusion_register_tests();
    shader_preprocessor_register_tests();
    image_mips_register_tests();
    texture_compress_register_tests();
    animation_register_tests();
    skinning_register_tests();
    image_png_register_tests();
    material_register_tests();


    PRINT_DEBUG("Starting tests...");

    // Execute tests
    u32 failed = test_manager_run_tests();

    return failed ? 1 : 0;
}
