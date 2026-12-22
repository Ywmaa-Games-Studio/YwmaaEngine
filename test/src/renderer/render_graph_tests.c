#include "render_graph_tests.h"
#include "../test_manager.h"
#include "../expect.h"

#include <defines.h>
#include <core/logger.h>
#include <core/ymemory.h>
#include <renderer/render_graph.h>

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
    yzero_memory(&rec, sizeof(rec));
    TEXTURE dummy_backbuffer = {0};
    RHI_TEXTURE_DESC transient_desc = {0};
    transient_desc.type = TEXTURE_TYPE_2D;
    transient_desc.format = RHI_FORMAT_RGBA8_UNORM;
    transient_desc.width = 1280;
    transient_desc.height = 720;

    render_graph_init(&graph);
    render_graph_set_transition_callback(&graph, rg_test_record_barrier, &rec);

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

void render_graph_register_tests(void) {
    test_manager_register_test(render_graph_should_order_and_barrier_linear_chain, "Render graph orders linear chain and emits barriers");
    test_manager_register_test(render_graph_should_sort_out_of_order_producer_consumer, "Render graph sorts out-of-order producer before consumer");
    test_manager_register_test(render_graph_should_cull_unused_passes, "Render graph culls unused transient passes");
    test_manager_register_test(render_graph_should_detect_cycles, "Render graph detects dependency cycles");
}
