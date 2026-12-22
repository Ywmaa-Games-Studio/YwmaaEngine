#include "render_graph_tests.h"
#include "../test_manager.h"
#include "../expect.h"

#include <defines.h>
#include <core/logger.h>
#include <core/ymemory.h>
#include <renderer/render_graph.h>
#include <renderer/shadow_map.h>
#include <math/ymath.h>

typedef struct RG_TEST_EVENT {
    b8 is_barrier;
    u32 pass_index;
    E_RHI_RESOURCE_STATE old_state;
    E_RHI_RESOURCE_STATE new_state;
} RG_TEST_EVENT;

typedef struct RG_TEST_RECORDER {
    RG_TEST_EVENT events[64];
    u32 event_count;
    u32 executed_passes[16];
    u32 executed_count;
    u32 barrier_count;
} RG_TEST_RECORDER;

static void rg_test_record_barrier(TEXTURE* texture, E_RHI_RESOURCE_STATE old_state, E_RHI_RESOURCE_STATE new_state, void* user_data) {
    (void)texture;
    RG_TEST_RECORDER* rec = (RG_TEST_RECORDER*)user_data;
    if (rec->event_count < 64) {
        rec->events[rec->event_count++] = (RG_TEST_EVENT){
            .is_barrier = true,
            .pass_index = INVALID_ID,
            .old_state = old_state,
            .new_state = new_state,
        };
    }
    rec->barrier_count++;
}

static b8 rg_test_record_pass(const RENDER_GRAPH* graph, u32 pass_index, void* user_data) {
    (void)graph;
    RG_TEST_RECORDER* rec = (RG_TEST_RECORDER*)user_data;
    if (rec->event_count < 64) {
        rec->events[rec->event_count++] = (RG_TEST_EVENT){
            .is_barrier = false,
            .pass_index = pass_index,
        };
    }
    if (rec->executed_count < 16) {
        rec->executed_passes[rec->executed_count++] = pass_index;
    }
    return true;
}

typedef struct RG_TEST_POOL_STATS {
    u32 create_count;
    u32 destroy_count;
    u32 next_id;
} RG_TEST_POOL_STATS;

static b8 rg_test_transient_create(const RHI_TEXTURE_DESC* desc, TEXTURE* out_texture, void* user_data) {
    RG_TEST_POOL_STATS* stats = (RG_TEST_POOL_STATS*)user_data;
    yzero_memory(out_texture, sizeof(TEXTURE));
    out_texture->id = ++stats->next_id;
    out_texture->width = desc->width;
    out_texture->height = desc->height;
    stats->create_count++;
    return true;
}

static void rg_test_transient_destroy(TEXTURE* texture, void* user_data) {
    (void)texture;
    RG_TEST_POOL_STATS* stats = (RG_TEST_POOL_STATS*)user_data;
    stats->destroy_count++;
}

static u8 render_graph_should_order_and_barrier_linear_chain(void) {
    RENDER_GRAPH graph;
    RG_TEST_RECORDER rec;
    yzero_memory(&rec, sizeof(rec));
    TEXTURE dummy_backbuffer = {0};

    render_graph_init(&graph);
    render_graph_set_transition_callback(&graph, rg_test_record_barrier, &rec);

    RG_RESOURCE_HANDLE backbuffer = render_graph_import_texture(
        &graph, "backbuffer", &dummy_backbuffer, RHI_RESOURCE_STATE_UNDEFINED, RHI_RESOURCE_STATE_PRESENT);

    u32 skybox = render_graph_add_pass(&graph, "skybox", rg_test_record_pass, &rec, false);
    render_graph_pass_write(&graph, skybox, backbuffer, RHI_RESOURCE_STATE_COLOR_ATTACHMENT);

    u32 world = render_graph_add_pass(&graph, "world", rg_test_record_pass, &rec, false);
    render_graph_pass_read_write(&graph, world, backbuffer, RHI_RESOURCE_STATE_COLOR_ATTACHMENT);

    u32 ui = render_graph_add_pass(&graph, "ui", rg_test_record_pass, &rec, false);
    render_graph_pass_read_write(&graph, ui, backbuffer, RHI_RESOURCE_STATE_COLOR_ATTACHMENT);

    expect_should_be(true, render_graph_compile(&graph));
    expect_should_be(3, graph.execution_count);
    expect_should_be(skybox, graph.execution_order[0]);
    expect_should_be(world, graph.execution_order[1]);
    expect_should_be(ui, graph.execution_order[2]);
    expect_should_be(1, graph.epilogue_barrier_count);

    expect_should_be(true, render_graph_execute(&graph));
    expect_should_be(3, rec.executed_count);
    expect_should_be(skybox, rec.executed_passes[0]);
    expect_should_be(world, rec.executed_passes[1]);
    expect_should_be(ui, rec.executed_passes[2]);

    // Expect initial UNDEFINED -> COLOR_ATTACHMENT before skybox,
    // COLOR_ATTACHMENT -> COLOR_ATTACHMENT write hazards before world & ui,
    // and epilogue COLOR_ATTACHMENT -> PRESENT after ui.
    expect_should_be(4, rec.barrier_count);
    expect_should_be(true, rec.events[0].is_barrier);
    expect_should_be(RHI_RESOURCE_STATE_UNDEFINED, rec.events[0].old_state);
    expect_should_be(RHI_RESOURCE_STATE_COLOR_ATTACHMENT, rec.events[0].new_state);

    expect_should_be(true, rec.events[rec.event_count - 1].is_barrier);
    expect_should_be(RHI_RESOURCE_STATE_COLOR_ATTACHMENT, rec.events[rec.event_count - 1].old_state);
    expect_should_be(RHI_RESOURCE_STATE_PRESENT, rec.events[rec.event_count - 1].new_state);

    return true;
}

static u8 render_graph_should_sort_out_of_order_producer_consumer(void) {
    RENDER_GRAPH graph;
    RG_TEST_RECORDER rec;
    RG_TEST_POOL_STATS pool_stats;
    yzero_memory(&rec, sizeof(rec));
    yzero_memory(&pool_stats, sizeof(pool_stats));
    TEXTURE dummy_backbuffer = {0};
    RHI_TEXTURE_DESC transient_desc = {0};
    transient_desc.type = TEXTURE_TYPE_2D;
    transient_desc.format = RHI_FORMAT_RGBA8_UNORM;
    transient_desc.width = 1280;
    transient_desc.height = 720;

    render_graph_init(&graph);
    render_graph_set_transition_callback(&graph, rg_test_record_barrier, &rec);
    render_graph_set_transient_callbacks(&graph, rg_test_transient_create, rg_test_transient_destroy, &pool_stats);

    RG_RESOURCE_HANDLE backbuffer = render_graph_import_texture(
        &graph, "backbuffer", &dummy_backbuffer, RHI_RESOURCE_STATE_UNDEFINED, RHI_RESOURCE_STATE_PRESENT);
    RG_RESOURCE_HANDLE scene_color = render_graph_create_transient(&graph, "scene_color", &transient_desc);

    // Register consumer before producer.
    u32 composite = render_graph_add_pass(&graph, "composite", rg_test_record_pass, &rec, false);
    render_graph_pass_read(&graph, composite, scene_color, RHI_RESOURCE_STATE_SHADER_READ);
    render_graph_pass_write(&graph, composite, backbuffer, RHI_RESOURCE_STATE_COLOR_ATTACHMENT);

    u32 scene = render_graph_add_pass(&graph, "scene", rg_test_record_pass, &rec, false);
    render_graph_pass_write(&graph, scene, scene_color, RHI_RESOURCE_STATE_COLOR_ATTACHMENT);

    expect_should_be(true, render_graph_compile(&graph));
    expect_should_be(2, graph.execution_count);
    expect_should_be(scene, graph.execution_order[0]);
    expect_should_be(composite, graph.execution_order[1]);

    expect_should_be(true, render_graph_execute(&graph));
    expect_should_be(scene, rec.executed_passes[0]);
    expect_should_be(composite, rec.executed_passes[1]);

    b8 saw_color_to_shader_read = false;
    for (u32 i = 0; i < rec.event_count; ++i) {
        if (rec.events[i].is_barrier &&
            rec.events[i].old_state == RHI_RESOURCE_STATE_COLOR_ATTACHMENT &&
            rec.events[i].new_state == RHI_RESOURCE_STATE_SHADER_READ) {
            saw_color_to_shader_read = true;
            break;
        }
    }
    expect_should_be(true, saw_color_to_shader_read);

    return true;
}

static u8 render_graph_should_cull_unused_passes(void) {
    RENDER_GRAPH graph;
    RG_TEST_RECORDER rec;
    yzero_memory(&rec, sizeof(rec));
    TEXTURE dummy_backbuffer = {0};
    RHI_TEXTURE_DESC transient_desc = {0};
    transient_desc.type = TEXTURE_TYPE_2D;
    transient_desc.format = RHI_FORMAT_RGBA8_UNORM;
    transient_desc.width = 640;
    transient_desc.height = 360;

    render_graph_init(&graph);
    render_graph_set_transition_callback(&graph, rg_test_record_barrier, &rec);

    RG_RESOURCE_HANDLE backbuffer = render_graph_import_texture(
        &graph, "backbuffer", &dummy_backbuffer, RHI_RESOURCE_STATE_UNDEFINED, RHI_RESOURCE_STATE_PRESENT);
    RG_RESOURCE_HANDLE dead_target = render_graph_create_transient(&graph, "dead_target", &transient_desc);

    u32 dead_pass = render_graph_add_pass(&graph, "dead_pass", rg_test_record_pass, &rec, false);
    render_graph_pass_write(&graph, dead_pass, dead_target, RHI_RESOURCE_STATE_COLOR_ATTACHMENT);

    u32 main_pass = render_graph_add_pass(&graph, "main_pass", rg_test_record_pass, &rec, false);
    render_graph_pass_write(&graph, main_pass, backbuffer, RHI_RESOURCE_STATE_COLOR_ATTACHMENT);

    expect_should_be(true, render_graph_compile(&graph));
    expect_should_be(true, graph.passes[dead_pass].culled);
    expect_should_be(false, graph.passes[main_pass].culled);
    expect_should_be(1, graph.execution_count);
    expect_should_be(main_pass, graph.execution_order[0]);

    expect_should_be(true, render_graph_execute(&graph));
    expect_should_be(1, rec.executed_count);
    expect_should_be(main_pass, rec.executed_passes[0]);

    return true;
}

static u8 render_graph_should_detect_cycles(void) {
    RENDER_GRAPH graph;
    RHI_TEXTURE_DESC transient_desc = {0};
    transient_desc.type = TEXTURE_TYPE_2D;
    transient_desc.format = RHI_FORMAT_RGBA8_UNORM;
    transient_desc.width = 256;
    transient_desc.height = 256;

    render_graph_init(&graph);
    RG_RESOURCE_HANDLE r1 = render_graph_create_transient(&graph, "r1", &transient_desc);
    RG_RESOURCE_HANDLE r2 = render_graph_create_transient(&graph, "r2", &transient_desc);

    u32 pass_a = render_graph_add_pass(&graph, "pass_a", 0, 0, true);
    render_graph_pass_read(&graph, pass_a, r1, RHI_RESOURCE_STATE_SHADER_READ);
    render_graph_pass_write(&graph, pass_a, r2, RHI_RESOURCE_STATE_COLOR_ATTACHMENT);

    u32 pass_b = render_graph_add_pass(&graph, "pass_b", 0, 0, true);
    render_graph_pass_read(&graph, pass_b, r2, RHI_RESOURCE_STATE_SHADER_READ);
    render_graph_pass_write(&graph, pass_b, r1, RHI_RESOURCE_STATE_COLOR_ATTACHMENT);

    PRINT_DEBUG("Note: The following error is intentionally caused by this test.");
    expect_should_be(false, render_graph_compile(&graph));

    return true;
}

static u8 render_graph_should_alias_non_overlapping_transients(void) {
    RENDER_GRAPH graph;
    RG_TEST_POOL_STATS pool_stats;
    yzero_memory(&pool_stats, sizeof(pool_stats));
    TEXTURE dummy_backbuffer = {0};
    RHI_TEXTURE_DESC desc = {0};
    desc.type = TEXTURE_TYPE_2D;
    desc.format = RHI_FORMAT_RGBA8_UNORM;
    desc.width = 1280;
    desc.height = 720;

    render_graph_init(&graph);
    render_graph_set_transient_callbacks(&graph, rg_test_transient_create, rg_test_transient_destroy, &pool_stats);

    RG_RESOURCE_HANDLE bb = render_graph_import_texture(&graph, "bb", &dummy_backbuffer, RHI_RESOURCE_STATE_UNDEFINED, RHI_RESOURCE_STATE_PRESENT);
    RG_RESOURCE_HANDLE t1 = render_graph_create_transient(&graph, "t1", &desc);
    RG_RESOURCE_HANDLE t2 = render_graph_create_transient(&graph, "t2", &desc);
    RG_RESOURCE_HANDLE t3 = render_graph_create_transient(&graph, "t3", &desc);

    u32 pa = render_graph_add_pass(&graph, "a", 0, 0, false);
    render_graph_pass_write(&graph, pa, t1, RHI_RESOURCE_STATE_COLOR_ATTACHMENT);

    u32 pb = render_graph_add_pass(&graph, "b", 0, 0, false);
    render_graph_pass_read(&graph, pb, t1, RHI_RESOURCE_STATE_SHADER_READ);
    render_graph_pass_write(&graph, pb, t2, RHI_RESOURCE_STATE_COLOR_ATTACHMENT);

    u32 pc = render_graph_add_pass(&graph, "c", 0, 0, false);
    render_graph_pass_read(&graph, pc, t2, RHI_RESOURCE_STATE_SHADER_READ);
    render_graph_pass_write(&graph, pc, t3, RHI_RESOURCE_STATE_COLOR_ATTACHMENT);

    u32 pd = render_graph_add_pass(&graph, "d", 0, 0, false);
    render_graph_pass_read(&graph, pd, t3, RHI_RESOURCE_STATE_SHADER_READ);
    render_graph_pass_write(&graph, pd, bb, RHI_RESOURCE_STATE_COLOR_ATTACHMENT);

    expect_should_be(true, render_graph_compile(&graph));
    TEXTURE* tex1 = render_graph_resource_texture_get(&graph, t1);
    TEXTURE* tex2 = render_graph_resource_texture_get(&graph, t2);
    TEXTURE* tex3 = render_graph_resource_texture_get(&graph, t3);

    expect_should_not_be(0, tex1);
    expect_should_not_be(0, tex2);
    expect_should_not_be(0, tex3);
    expect_should_be(2, pool_stats.create_count);
    expect_should_be(tex1, tex3);
    expect_should_not_be(tex1, tex2);

    render_graph_shutdown(&graph);
    expect_should_be(2, pool_stats.destroy_count);
    return true;
}

static u8 render_graph_should_not_allocate_culled_transients(void) {
    RENDER_GRAPH graph;
    RG_TEST_POOL_STATS pool_stats;
    yzero_memory(&pool_stats, sizeof(pool_stats));
    TEXTURE dummy_backbuffer = {0};
    RHI_TEXTURE_DESC desc = {0};
    desc.type = TEXTURE_TYPE_2D;
    desc.format = RHI_FORMAT_RGBA8_UNORM;
    desc.width = 512;
    desc.height = 512;

    render_graph_init(&graph);
    render_graph_set_transient_callbacks(&graph, rg_test_transient_create, rg_test_transient_destroy, &pool_stats);

    RG_RESOURCE_HANDLE bb = render_graph_import_texture(&graph, "bb", &dummy_backbuffer, RHI_RESOURCE_STATE_UNDEFINED, RHI_RESOURCE_STATE_PRESENT);
    RG_RESOURCE_HANDLE t_dead = render_graph_create_transient(&graph, "t_dead", &desc);

    u32 dead_pass = render_graph_add_pass(&graph, "dead", 0, 0, false);
    render_graph_pass_write(&graph, dead_pass, t_dead, RHI_RESOURCE_STATE_COLOR_ATTACHMENT);

    u32 live_pass = render_graph_add_pass(&graph, "live", 0, 0, false);
    render_graph_pass_write(&graph, live_pass, bb, RHI_RESOURCE_STATE_COLOR_ATTACHMENT);

    expect_should_be(true, render_graph_compile(&graph));
    expect_should_be(0, pool_stats.create_count);
    expect_should_be(0, render_graph_resource_texture_get(&graph, t_dead));

    render_graph_shutdown(&graph);
    return true;
}

static u8 render_graph_should_evict_stale_transients_after_resize_and_shutdown(void) {
    RENDER_GRAPH graph;
    RG_TEST_POOL_STATS pool_stats;
    yzero_memory(&pool_stats, sizeof(pool_stats));
    TEXTURE dummy_backbuffer = {0};
    RHI_TEXTURE_DESC desc_small = {0};
    desc_small.type = TEXTURE_TYPE_2D;
    desc_small.format = RHI_FORMAT_RGBA8_UNORM;
    desc_small.width = 1280;
    desc_small.height = 720;

    RHI_TEXTURE_DESC desc_large = desc_small;
    desc_large.width = 1920;
    desc_large.height = 1080;

    render_graph_init(&graph);
    render_graph_set_transient_callbacks(&graph, rg_test_transient_create, rg_test_transient_destroy, &pool_stats);

    // Frame 1 uses 1280x720 transient.
    RG_RESOURCE_HANDLE bb = render_graph_import_texture(&graph, "bb", &dummy_backbuffer, RHI_RESOURCE_STATE_UNDEFINED, RHI_RESOURCE_STATE_PRESENT);
    RG_RESOURCE_HANDLE t = render_graph_create_transient(&graph, "t", &desc_small);
    u32 p1 = render_graph_add_pass(&graph, "p1", 0, 0, false);
    render_graph_pass_write(&graph, p1, t, RHI_RESOURCE_STATE_COLOR_ATTACHMENT);
    u32 p2 = render_graph_add_pass(&graph, "p2", 0, 0, false);
    render_graph_pass_read(&graph, p2, t, RHI_RESOURCE_STATE_SHADER_READ);
    render_graph_pass_write(&graph, p2, bb, RHI_RESOURCE_STATE_COLOR_ATTACHMENT);

    expect_should_be(true, render_graph_compile(&graph));
    expect_should_be(1, pool_stats.create_count);
    expect_should_be(0, pool_stats.destroy_count);

    // Subsequent frames use 1920x1080 transient; after TTL frames, 1280x720 is evicted.
    for (u32 f = 0; f < RENDER_GRAPH_TRANSIENT_IDLE_TTL; ++f) {
        render_graph_reset(&graph);
        bb = render_graph_import_texture(&graph, "bb", &dummy_backbuffer, RHI_RESOURCE_STATE_UNDEFINED, RHI_RESOURCE_STATE_PRESENT);
        t = render_graph_create_transient(&graph, "t", &desc_large);
        p1 = render_graph_add_pass(&graph, "p1", 0, 0, false);
        render_graph_pass_write(&graph, p1, t, RHI_RESOURCE_STATE_COLOR_ATTACHMENT);
        p2 = render_graph_add_pass(&graph, "p2", 0, 0, false);
        render_graph_pass_read(&graph, p2, t, RHI_RESOURCE_STATE_SHADER_READ);
        render_graph_pass_write(&graph, p2, bb, RHI_RESOURCE_STATE_COLOR_ATTACHMENT);
        expect_should_be(true, render_graph_compile(&graph));
    }

    expect_should_be(2, pool_stats.create_count);
    expect_should_be(1, pool_stats.destroy_count);

    render_graph_shutdown(&graph);
    expect_should_be(2, pool_stats.destroy_count);
    return true;
}

static u8 shadow_map_should_project_focus_center_to_ndc_origin(void) {
    SHADOW_MAP_CONFIG cfg = shadow_map_config_default();
    Vector3 light_dir = {{{-0.5f, -1.0f, -0.5f}}};
    Vector3 focus = {{{10.0f, 2.0f, -4.0f}}};
    Matrice4 ls = shadow_map_compute_light_space(light_dir, focus, &cfg);

    // Row-vector multiply matching Matrice4_multiply (V * P) == GLSL column-major (P * V * v).
    f32 x = focus.x * ls.data[0] + focus.y * ls.data[4] + focus.z * ls.data[8] + ls.data[12];
    f32 y = focus.x * ls.data[1] + focus.y * ls.data[5] + focus.z * ls.data[9] + ls.data[13];
    f32 z = focus.x * ls.data[2] + focus.y * ls.data[6] + focus.z * ls.data[10] + ls.data[14];
    f32 w = focus.x * ls.data[3] + focus.y * ls.data[7] + focus.z * ls.data[11] + ls.data[15];

    expect_float_to_be(1.0f, w);
    expect_should_be(true, yabs(x / w) < 0.005f);
    expect_should_be(true, yabs(y / w) < 0.005f);
    f32 ndc_z = z / w;
    expect_should_be(true, ndc_z > 0.0f && ndc_z < 1.0f);

    // Sub-texel camera shift along light X axis must produce the exact same snapped matrix.
    Vector3 dir = Vector3_normalized(light_dir);
    Vector3 up = {{{0.0f, 1.0f, 0.0f}}};
    Vector3 x_axis = Vector3_normalized(Vector3_cross(dir, up));
    Vector3 y_axis = Vector3_cross(x_axis, dir);
    f32 texel_size = (2.0f * cfg.ortho_half_extent) / (f32)cfg.resolution;
    Vector3 focus_shifted = Vector3_add(focus, Vector3_multiply_scalar(x_axis, texel_size * 0.1f));
    Matrice4 ls_shifted = shadow_map_compute_light_space(light_dir, focus_shifted, &cfg);
    for (u32 i = 0; i < 16; ++i) {
        expect_float_to_be(ls.data[i], ls_shifted.data[i]);
    }

    // Floor snapping must keep a uniform 1-texel bucket across zero (no truncation jump)
    // and snap along the light Z axis as well.
    Vector3 axes[3] = {x_axis, y_axis, dir};
    for (u32 a = 0; a < 3; ++a) {
        Vector3 neg_hi = Vector3_multiply_scalar(axes[a], -0.1f * texel_size);
        Vector3 neg_lo = Vector3_multiply_scalar(axes[a], -0.9f * texel_size);
        Vector3 pos_lo = Vector3_multiply_scalar(axes[a], 0.1f * texel_size);
        Vector3 pos_hi = Vector3_multiply_scalar(axes[a], 0.9f * texel_size);

        Matrice4 ls_neg_hi = shadow_map_compute_light_space(light_dir, neg_hi, &cfg);
        Matrice4 ls_neg_lo = shadow_map_compute_light_space(light_dir, neg_lo, &cfg);
        Matrice4 ls_pos_lo = shadow_map_compute_light_space(light_dir, pos_lo, &cfg);
        Matrice4 ls_pos_hi = shadow_map_compute_light_space(light_dir, pos_hi, &cfg);

        for (u32 i = 0; i < 16; ++i) {
            expect_float_to_be(ls_neg_hi.data[i], ls_neg_lo.data[i]);
            expect_float_to_be(ls_pos_lo.data[i], ls_pos_hi.data[i]);
        }

        b8 differs = false;
        for (u32 i = 12; i < 15; ++i) {
            if (yabs(ls_neg_hi.data[i] - ls_pos_lo.data[i]) > 1e-6f) {
                differs = true;
                break;
            }
        }
        expect_should_be(true, differs);
    }
    return true;
}

static u8 shadow_map_should_handle_vertical_and_zero_light_directions(void) {
    Vector3 focus = {{{0.0f, 0.0f, 0.0f}}};
    Vector3 vertical = {{{0.0f, -1.0f, 0.0f}}};
    Vector3 zero = {{{0.0f, 0.0f, 0.0f}}};

    Matrice4 ls_vert = shadow_map_compute_light_space(vertical, focus, 0);
    Matrice4 ls_zero = shadow_map_compute_light_space(zero, focus, 0);

    for (u32 i = 0; i < 16; ++i) {
        expect_should_be(true, ls_vert.data[i] == ls_vert.data[i]);
        expect_should_be(true, ls_zero.data[i] == ls_zero.data[i]);
    }
    expect_float_to_be(1.0f, ls_vert.data[15]);
    expect_float_to_be(1.0f, ls_zero.data[15]);
    return true;
}

void render_graph_register_tests(void) {
    test_manager_register_test(render_graph_should_order_and_barrier_linear_chain, "Render graph orders linear chain and emits barriers");
    test_manager_register_test(render_graph_should_sort_out_of_order_producer_consumer, "Render graph sorts out-of-order producer before consumer");
    test_manager_register_test(render_graph_should_cull_unused_passes, "Render graph culls unused transient passes");
    test_manager_register_test(render_graph_should_detect_cycles, "Render graph detects dependency cycles");
    test_manager_register_test(render_graph_should_alias_non_overlapping_transients, "Render graph aliases non-overlapping transient textures");
    test_manager_register_test(render_graph_should_not_allocate_culled_transients, "Render graph skips allocation for culled transients");
    test_manager_register_test(render_graph_should_evict_stale_transients_after_resize_and_shutdown, "Render graph evicts stale transients after TTL and shutdown");
    test_manager_register_test(shadow_map_should_project_focus_center_to_ndc_origin, "Shadow map projects focus center to NDC origin within [0,1] depth");
    test_manager_register_test(shadow_map_should_handle_vertical_and_zero_light_directions, "Shadow map handles vertical and zero light directions");
}
