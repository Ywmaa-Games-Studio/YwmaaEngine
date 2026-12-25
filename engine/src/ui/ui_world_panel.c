#include "ui_world_panel.h"

#include "core/logger.h"
#include "core/ymemory.h"
#include "math/ymath.h"

#include <stdint.h>

//START Placement
static Vector3 rotated(Quaternion q, Vector3 v) {
    Vector3 u = {{{q.x, q.y, q.z}}};
    Vector3 t = Vector3_multiply_scalar(Vector3_cross(u, v), 2.0f);
    return Vector3_add(Vector3_add(v, Vector3_multiply_scalar(t, q.w)), Vector3_cross(u, t));
}

static Quaternion orientation_checked(Quaternion q) {
    f32 length = Quaternion_normal(q);
    return length > 0.0001f ? Quaternion_normalize(q) : Quaternion_identity();
}

f32 ui_world_panel_height(const UI_WORLD_PANEL* panel) {
    return panel->config.world_width * (f32)panel->config.height / (f32)panel->config.width;
}

b8 ui_world_panel_ray_point(const UI_WORLD_PANEL* panel, const UI_RAY* ray, Vector2* out_point, f32* out_distance) {
    const UI_WORLD_PANEL_CONFIG* config = &panel->config;
    Vector3 right = rotated(config->orientation, (Vector3){{{1.0f, 0.0f, 0.0f}}});
    Vector3 up = rotated(config->orientation, (Vector3){{{0.0f, 1.0f, 0.0f}}});
    Vector3 front = rotated(config->orientation, (Vector3){{{0.0f, 0.0f, 1.0f}}});
    f32 towards = -Vector3_dot(ray->direction, front);
    if (towards < 0.0001f) return false;  // from behind, or along the panel
    Vector3 from_centre = Vector3_sub(ray->origin, config->position);
    f32 distance = Vector3_dot(from_centre, front) / towards;
    if (distance < 0.0f) return false;
    Vector3 hit = Vector3_add(from_centre, Vector3_multiply_scalar(ray->direction, distance));
    f32 pixels = (f32)config->width / config->world_width;
    *out_point = (Vector2){{{(f32)config->width * 0.5f + Vector3_dot(hit, right) * pixels, (f32)config->height * 0.5f - Vector3_dot(hit, up) * pixels}}};
    if (out_distance) *out_distance = distance;
    return true;
}

Vector3 ui_world_panel_point(const UI_WORLD_PANEL* panel, Vector2 point) {
    const UI_WORLD_PANEL_CONFIG* config = &panel->config;
    f32 unit = config->world_width / (f32)config->width;
    Vector3 local = {{{(point.x - (f32)config->width * 0.5f) * unit, ((f32)config->height * 0.5f - point.y) * unit, 0.0f}}};
    return Vector3_add(config->position, rotated(config->orientation, local));
}

static Vector3 direction_in(Vector3 v, const Matrice4* space) {
    Vector4 turned = Vector4_multiply_Matrice4((Vector4){{{v.x, v.y, v.z, 0.0f}}}, *space);
    return Vector3_normalized((Vector3){{{turned.x, turned.y, turned.z}}});
}

void ui_world_rectangle_pose(Vector3 centre, Vector3 right, Vector3 up, const Matrice4* to_space, Vector3* out_position, Quaternion* out_orientation) {
    Vector4 position = Vector4_multiply_Matrice4((Vector4){{{centre.x, centre.y, centre.z, 1.0f}}}, *to_space);
    *out_position = (Vector3){{{position.x, position.y, position.z}}};
    Vector3 x = direction_in(right, to_space);
    Vector3 z = Vector3_normalized(Vector3_cross(x, direction_in(up, to_space)));
    Vector3 y = Vector3_cross(z, x);
    // From the largest component, so that nothing is divided by almost 0.
    Quaternion q;
    if (x.x + y.y + z.z > 0.0f) {
        q = (Quaternion){{{y.z - z.y, z.x - x.z, x.y - y.x, 1.0f + x.x + y.y + z.z}}};
    } else if (x.x > y.y && x.x > z.z) {
        q = (Quaternion){{{1.0f + x.x - y.y - z.z, y.x + x.y, z.x + x.z, y.z - z.y}}};
    } else if (y.y > z.z) {
        q = (Quaternion){{{y.x + x.y, 1.0f + y.y - x.x - z.z, z.y + y.z, z.x - x.z}}};
    } else {
        q = (Quaternion){{{z.x + x.z, z.y + y.z, 1.0f + z.z - x.x - y.y, x.y - y.x}}};
    }
    *out_orientation = Quaternion_normalize(q);
}

void ui_world_panel_place(UI_WORLD_PANEL* panel, Vector3 position, Quaternion orientation) {
    if (!panel) return;
    panel->config.position = position;
    panel->config.orientation = orientation_checked(orientation);
}
//END Placement

//START Panels of a host
UI_WORLD_PANEL* ui_world_panel_create(const UI_PLUGIN* plugin, const UI_WORLD_PANEL_CONFIG* config, const void* plugin_config) {
    UI_HOST* host = ui_host_get_current();
    if (!host || !config || !config->width || !config->height || config->world_width <= 0.0f || config->scale < 0.0f) {
        PRINT_ERROR("ui_world_panel_create needs a UI host, a size in pixels, and a width in the world.");
        return 0;
    }
    if (!ui_host_plugin_check(plugin)) return 0;
    if (!plugin->draw_data_get || host->panel_count >= UI_HOST_MAX_PANELS) {
        PRINT_ERROR("UI plugin '%s' can't be in a panel: %s.", plugin->name, plugin->draw_data_get ? "there are too many" : "it draws itself");
        return 0;
    }
    UI_WORLD_PANEL* panel = host->api.allocate(sizeof(UI_WORLD_PANEL));
    if (!panel) return 0;
    panel->config = *config;
    if (panel->config.scale == 0.0f) panel->config.scale = 1.0f;
    panel->config.orientation = orientation_checked(config->orientation);
    panel->entry.plugin = *plugin;
    panel->entry.plugin.is_panel = true;
    if (!panel->entry.plugin.init(&panel->entry.plugin, &host->api, plugin_config)) {
        PRINT_ERROR("UI plugin '%s' failed to start in a panel.", plugin->name);
        host->api.free(panel);
        return 0;
    }
    panel->entry.id = host->next_id++;
    host->panels[host->panel_count++] = panel;
    return panel;
}

static void drawing_free(UI_HOST* host, UI_WORLD_PANEL* panel) {
    host->api.free(panel->drawing_memory);
    panel->drawing_memory = 0;
    panel->drawing = (UI_DRAW_DATA){0};
    panel->dirty = false;
}

void ui_world_panel_destroy(UI_WORLD_PANEL* panel) {
    UI_HOST* host = ui_host_get_current();
    if (!host || !panel) return;
    if (panel->building) {
        PRINT_ERROR("ui_world_panel_destroy: the panel is being built.");
        return;
    }
    u32 kept = 0;
    for (u32 i = 0; i < host->panel_count; ++i) {
        if (host->panels[i] != panel) host->panels[kept++] = host->panels[i];
    }
    host->panel_count = kept;
    if (host->keyboard_owner == panel->entry.id) host->keyboard_owner = 0;
    if (host->panel_picture_destroy) host->panel_picture_destroy(panel);
    panel->entry.plugin.shutdown(&panel->entry.plugin);
    drawing_free(host, panel);
    host->api.free(panel);
}

void ui_world_panel_show(UI_WORLD_PANEL* panel, b8 show) {
    if (panel) panel->hidden = !show;
}

void ui_world_panel_xr_layer_set(UI_WORLD_PANEL* panel, b8 xr_layer) {
    if (panel) panel->config.xr_layer = xr_layer;
}

void ui_world_panel_redraw(UI_WORLD_PANEL* panel) {
    if (panel) panel->redraw = true;
}
//END Panels of a host

//START Building
b8 ui_world_panel_begin(UI_WORLD_PANEL* panel) {
    UI_HOST* host = ui_host_get_current();
    if (!host || !panel || panel->hidden || !host->in_frame) return false;
    if (host->building_panel || panel->built) {
        PRINT_ERROR("ui_world_panel_begin: %s.", panel->built ? "a panel can be built once per frame" : "another panel is being built");
        return false;
    }
    UI_FRAME_INPUT input = host->frame;
    input.pointers = panel->pointers;
    input.pointer_count = panel->pointer_count;
    input.events = host->events;
    input.event_count = ui_host_events_for(host, &panel->entry, 0);
    if (panel->entry.id != host->keyboard_owner) input.composition_length = input.composition_cursor = 0;
    input.files = (UI_FILES){0};
    input.width = (f32)panel->config.width;
    input.height = (f32)panel->config.height;
    input.scale = panel->config.scale;
    input.safe_left = input.safe_top = input.safe_right = input.safe_bottom = input.keyboard_inset = 0.0f;
    input.delta_time += panel->waiting_time;
    panel->waiting_time = 0.0f;
    panel->built = panel->building = true;
    host->building_panel = panel;
    // gui_* builds into it.
    panel->outer_gui_target_depth = host->gui_target_depth;
    panel->outer_gui_window_depth = host->gui_window_depth;
    if (host->gui_target_depth < UI_HOST_MAX_GUI_DEPTH) host->gui_targets[host->gui_target_depth] = &panel->entry.plugin;
    host->gui_target_depth++;
    panel->entry.plugin.frame_begin(&panel->entry.plugin, &input);
    return true;
}

static u64 hash_mix(u64 hash, u64 value) {
    hash = (hash ^ value) * 0x9E3779B97F4A7C15ull;
    return hash ^ (hash >> 29);
}

static u64 hash_bytes(u64 hash, const void* data, u64 size) {
    const u8* bytes = data;
    for (; size >= 8; size -= 8, bytes += 8) {
        u64 word;
        ycopy_memory(&word, bytes, 8);
        hash = hash_mix(hash, word);
    }
    u64 rest = 0;
    if (size) ycopy_memory(&rest, bytes, size);
    return hash_mix(hash, rest);
}

static u64 drawing_hash(const UI_DRAW_DATA* data, u64 vertex_size) {
    u64 hash = hash_mix(data->vertex_count, data->command_count);
    hash = hash_bytes(hash, data->vertices, vertex_size * data->vertex_count);
    if (data->indices) hash = hash_bytes(hash, data->indices, sizeof(u32) * (u64)data->index_count);
    for (u32 i = 0; i < data->command_count; ++i) {  // one by one: they have unused bytes
        const UI_DRAW_COMMAND* command = &data->commands[i];
        hash = hash_mix(hash, (u64)(uintptr_t)command->texture);
        hash = hash_bytes(hash, &command->scissor, sizeof(UI_RECT));
        hash = hash_mix(hash, ((u64)command->vertex_offset << 32) | command->first_index);
        hash = hash_mix(hash, command->index_count);
    }
    return hash;
}

// The plugin's arrays are used again by the next panel, so what has to be drawn is copied.
static b8 drawing_copy(UI_HOST* host, UI_WORLD_PANEL* panel, const UI_DRAW_DATA* data, u64 vertex_size) {
    drawing_free(host, panel);
    u64 vertex_bytes = (vertex_size * data->vertex_count + 15) & ~(u64)15;
    u64 index_bytes = data->indices ? (sizeof(u32) * (u64)data->index_count + 15) & ~(u64)15 : 0;
    u8* memory = host->api.allocate(vertex_bytes + index_bytes + sizeof(UI_DRAW_COMMAND) * data->command_count + 16);
    if (!memory) return false;
    panel->drawing_memory = memory;
    panel->drawing = *data;
    if (data->vertex_count) ycopy_memory(memory, data->vertices, vertex_size * data->vertex_count);
    panel->drawing.vertices = memory;
    if (data->indices) {
        ycopy_memory(memory + vertex_bytes, data->indices, sizeof(u32) * (u64)data->index_count);
        panel->drawing.indices = (const u32*)(memory + vertex_bytes);
    }
    if (data->command_count) ycopy_memory(memory + vertex_bytes + index_bytes, data->commands, sizeof(UI_DRAW_COMMAND) * data->command_count);
    panel->drawing.commands = (const UI_DRAW_COMMAND*)(memory + vertex_bytes + index_bytes);
    return true;
}

void ui_world_panel_end(UI_WORLD_PANEL* panel) {
    UI_HOST* host = ui_host_get_current();
    if (!host || !panel || host->building_panel != panel) return;
    if (host->gui_target_depth != panel->outer_gui_target_depth + 1 || host->gui_window_depth != panel->outer_gui_window_depth) {
        PRINT_ERROR("ui_world_panel_end: a gui_target_push without a pop, or a gui_window_begin without an end, in this panel.");
    }
    host->gui_target_depth = panel->outer_gui_target_depth;
    host->gui_window_depth = panel->outer_gui_window_depth;
    UI_PLUGIN* plugin = &panel->entry.plugin;
    plugin->frame_end(plugin);
    panel->building = false;
    host->building_panel = 0;

    static const UI_DRAW_DATA nothing = {0};
    const UI_DRAW_DATA* data = plugin->draw_data_get(plugin);
    if (!data) data = &nothing;
    u64 vertex_size = data->format == UI_VERTEX_FORMAT_BOX ? sizeof(UI_VERTEX) : sizeof(UI_MESH_VERTEX);
    u64 hash = drawing_hash(data, vertex_size);
    if (panel->shown && hash == panel->content_hash && !panel->redraw) return;
    if (!drawing_copy(host, panel, data, vertex_size)) return;
    panel->content_hash = hash;
    panel->dirty = panel->shown = true;
    panel->redraw = false;
}

void ui_world_panel_drawn(UI_WORLD_PANEL* panel) {
    UI_HOST* host = ui_host_get_current();
    if (host && panel) drawing_free(host, panel);
}
//END Building
