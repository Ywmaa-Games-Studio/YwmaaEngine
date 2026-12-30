#include "test_manager.h"

#include "assets/asset_cooker_tests.h"
#include "assets/asset_files_tests.h"
#include "assets/asset_pak_tests.h"
#include "assets/asset_registry_tests.h"
#include "assets/asset_system_tests.h"
#include "audio/yaudio_tests.h"
#include "core/asset_id_tests.h"
#include "core/job_system_tests.h"
#include "core/language_tests.h"
#include "core/game_run_tests.h"
#include "core/plugin_schedule_tests.h"
#include "core/project_tests.h"
#include "core/threading_determinism_tests.h"
#include "core/version_tests.h"
#include "core/yname_tests.h"
#include "core/ystring_tests.h"
#include "core/ytext_tests.h"
#include "core/yreflect_tests.h"
#include "editor/editor_asset_tests.h"
#include "editor/editor_file_tests.h"
#include "editor/edit_context_tests.h"
#include "editor/editor_scene_tests.h"
#include "editor/editor_script_tests.h"
#include "editor/editor_script_graph_tests.h"
#include "editor/editor_viewport_tests.h"
#include "editor/editor_code_tests.h"
#include "editor/editor_settings_tests.h"
#include "editor/editor_help_tests.h"
#include "io/vfs_tests.h"
#include "io/vfs_pak_tests.h"
#include "io/folder_view_tests.h"
#include "io/picked_tests.h"
#include "memory/linear_allocator_tests.h"
#include "net/net_tests.h"
#include "scripting/scripting_tests.h"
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
#include "scene/project_scenes_tests.h"
#include "scene/scene_animation_tests.h"
#include "scene/scene_audio_tests.h"
#include "scene/scene_file_tests.h"
#include "scene/scene_inherit_tests.h"
#include "scene/scene_undo_tests.h"
#include "core/yundo_tests.h"
#include "scene/scene_tree_tests.h"
#include "scene/yworld_jobs_tests.h"
#include "scene/yworld_snapshot_tests.h"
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
#include "renderer/outline_tests.h"
#include "renderer/debug_lines_tests.h"
#include "renderer/render_commands_tests.h"
#include "renderer/shader_cache_tests.h"
#include "renderer/shader_preprocessor_tests.h"
#include "resources/image_mips_tests.h"
#include "resources/texture_compress_tests.h"
#include "resources/animation_tests.h"
#include "animation/yanim_graph_tests.h"
#include "physics/yphysics_tests.h"
#include "physics/yphysics_character_tests.h"
#include "physics/yphysics_snapshot_tests.h"
#include "resources/image_png_tests.h"
#include "resources/text_model_tests.h"
#include "resources/material_tests.h"
#include "tools/apk_sign_tests.h"
#include "tools/project_export_tests.h"

#include <core/logger.h>
#include <core/ymemory.h>

int main(int argument_count, char** arguments) {
    const int first = argument_count > 1 && test_manager_part_set(arguments[1]) ? 2 : 1;
#ifdef YUI_YWMAA
    editor_file_libraries_set(argument_count - first, arguments + first);
#else
    (void)first;
#endif
    // The memory system must be up before anything allocates, test manager included.
    MEMORY_SYSTEM_CONFIG memory_config = {0};
    if (!memory_system_init(memory_config)) {
        PRINT_ERROR("Failed to initialize the memory system.");
        return 1;
    }

    test_manager_init();

    // TODO: add test registrations here.
    test_manager_group(linear_allocator_register_tests);
    test_manager_group(net_register_tests);
    test_manager_group(scripting_register_tests);
    test_manager_group(language_register_tests);
    test_manager_group(asset_id_register_tests);
    test_manager_group(job_system_register_tests);
    test_manager_group(yphysics_register_tests);
    test_manager_group(yphysics_snapshot_register_tests);
    test_manager_group(plugin_schedule_register_tests);
    test_manager_group(game_run_register_tests);
    test_manager_group(threading_determinism_register_tests);
    test_manager_group(yname_register_tests);
    test_manager_group(ystring_register_tests);
    test_manager_group(vfs_register_tests);
    test_manager_group(vfs_pak_register_tests);
    test_manager_group(folder_view_register_tests);
    test_manager_group(picked_register_tests);
    test_manager_group(ytext_register_tests);
    test_manager_group(yreflect_register_tests);
    test_manager_group(property_register_tests);
    test_manager_group(project_scenes_register_tests);
    test_manager_group(asset_registry_register_tests);
    test_manager_group(asset_files_register_tests);
    test_manager_group(asset_pak_register_tests);
    test_manager_group(asset_cooker_register_tests);
    test_manager_group(asset_system_register_tests);
    test_manager_group(project_register_tests);
    test_manager_group(version_register_tests);

    test_manager_group(yaudio_register_tests);
    test_manager_group(scene_animation_register_tests);
    test_manager_group(yanim_graph_register_tests);
    test_manager_group(scene_audio_register_tests);
    test_manager_group(hashtable_register_tests);
    test_manager_group(input_register_tests);
    test_manager_group(input_action_register_tests);
    test_manager_group(input_gamepad_register_tests);
    test_manager_group(input_gesture_register_tests);
    test_manager_group(file_drop_register_tests);
    test_manager_group(text_input_register_tests);
    test_manager_group(pen_register_tests);
    test_manager_group(xr_hand_register_tests);
    test_manager_group(x11_pointer_register_tests);
    test_manager_group(window_register_tests);
    test_manager_group(shell_register_tests);
#ifdef YUI_YWMAA
    test_manager_group(ui_layout_register_tests);
    test_manager_group(ui_browser_page_register_tests);
    test_manager_group(ui_text_layout_register_tests);
    test_manager_group(ui_text_register_tests);
    test_manager_group(ui_html_register_tests);
    test_manager_group(ui_text_edit_register_tests);
    test_manager_group(ui_widget_register_tests);
    test_manager_group(ui_file_picker_register_tests);
    test_manager_group(ui_theme_register_tests);
    test_manager_group(ui_dock_window_register_tests);
    test_manager_group(ui_drag_out_register_tests);
    test_manager_group(ui_inspector_register_tests);
    test_manager_group(ui_access_register_tests);
    test_manager_group(ui_language_register_tests);
    test_manager_group(editor_settings_register_tests);
    test_manager_group(editor_code_register_tests);
    test_manager_group(editor_help_register_tests);
    test_manager_group(editor_script_register_tests);
    test_manager_group(editor_script_graph_register_tests);
    test_manager_group(edit_context_register_tests);
    test_manager_group(editor_scene_register_tests);
    test_manager_group(editor_file_register_tests);
    test_manager_group(editor_asset_register_tests);
    test_manager_group(editor_viewport_register_tests);
#endif
    test_manager_group(ui_host_register_tests);
    test_manager_group(ui_gui_register_tests);
    test_manager_group(ui_nav_register_tests);
    test_manager_group(yworld_register_tests);
    test_manager_group(yworld_jobs_register_tests);
    test_manager_group(yworld_snapshot_register_tests);
    test_manager_group(scene_tree_register_tests);
    test_manager_group(scene_file_register_tests);
    test_manager_group(scene_inherit_register_tests);
    test_manager_group(yundo_register_tests);
    test_manager_group(scene_undo_register_tests);
    test_manager_group(render_graph_register_tests);
    test_manager_group(render_extract_register_tests);
    test_manager_group(shadow_map_register_tests);
    test_manager_group(ibl_baker_register_tests);
    test_manager_group(renderer_boundary_register_tests);
    test_manager_group(render_scene_register_tests);
    test_manager_group(gpu_driven_register_tests);
    test_manager_group(outline_register_tests);
    test_manager_group(light_grid_register_tests);
    test_manager_group(material_buffer_register_tests);
    test_manager_group(material_shader_register_tests);
    test_manager_group(debug_lines_register_tests);
    test_manager_group(render_commands_register_tests);
    test_manager_group(ambient_occlusion_register_tests);
    test_manager_group(shader_cache_register_tests);
    test_manager_group(shader_preprocessor_register_tests);
    test_manager_group(image_mips_register_tests);
    test_manager_group(texture_compress_register_tests);
    test_manager_group(animation_register_tests);
    test_manager_group(skinning_register_tests);
    test_manager_group(image_png_register_tests);
    test_manager_group(text_model_register_tests);
    test_manager_group(material_register_tests);
    test_manager_group(apk_sign_register_tests);
    test_manager_group(project_export_register_tests);


    PRINT_DEBUG("Starting tests...");

    // Execute tests
    u32 failed = test_manager_run_tests();

    return failed ? 1 : 0;
}
