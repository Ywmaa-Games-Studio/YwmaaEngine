#include "render_extract_tests.h"

#include "../expect.h"
#include "../test_manager.h"

#include <core/logger.h>
#include <core/ymemory.h>
#include <platform/platform.h>
#include <renderer/material_buffer.h>
#include <renderer/render_extract.h>
#include <renderer/render_objects.h>

#if defined(YPLATFORM_LINUX)
#include <time.h>
#endif

static f64 process_cpu_time_ms(void) {
#if defined(YPLATFORM_LINUX)
    struct timespec ts;
    if (clock_gettime(CLOCK_PROCESS_CPUTIME_ID, &ts) == 0) {
        return (f64)ts.tv_sec * 1000.0 + (f64)ts.tv_nsec * 1e-6;
    }
#endif
    return 0.0;
}

static u8 test_mode_resolution(void) {
#if defined(RENDER_EXTRACT_NO_THREADS)
    expect_should_be(RENDER_EXTRACT_MODE_ZERO_LAG, render_extract_resolve_mode(RENDER_THREAD_MODE_AUTO, false, false, 16));
    expect_should_be(RENDER_EXTRACT_MODE_ZERO_LAG, render_extract_resolve_mode(RENDER_THREAD_MODE_ON, false, false, 16));
    expect_should_be(RENDER_EXTRACT_MODE_ZERO_LAG, render_extract_resolve_mode(RENDER_THREAD_MODE_OFF, false, false, 16));
#else
    expect_should_be(RENDER_EXTRACT_MODE_OVERLAPPED, render_extract_resolve_mode(RENDER_THREAD_MODE_AUTO, false, false, 16));
    expect_should_be(RENDER_EXTRACT_MODE_OVERLAPPED, render_extract_resolve_mode(RENDER_THREAD_MODE_AUTO, false, false, 2));
    expect_should_be(RENDER_EXTRACT_MODE_ZERO_LAG, render_extract_resolve_mode(RENDER_THREAD_MODE_AUTO, false, false, 1));
    expect_should_be(RENDER_EXTRACT_MODE_ZERO_LAG, render_extract_resolve_mode(RENDER_THREAD_MODE_AUTO, true, false, 16));
    expect_should_be(RENDER_EXTRACT_MODE_ZERO_LAG, render_extract_resolve_mode(RENDER_THREAD_MODE_AUTO, false, true, 16));
    expect_should_be(RENDER_EXTRACT_MODE_ZERO_LAG, render_extract_resolve_mode(RENDER_THREAD_MODE_ON, true, false, 16));
    expect_should_be(RENDER_EXTRACT_MODE_ZERO_LAG, render_extract_resolve_mode(RENDER_THREAD_MODE_ON, false, true, 16));
    expect_should_be(RENDER_EXTRACT_MODE_OVERLAPPED, render_extract_resolve_mode(RENDER_THREAD_MODE_ON, false, false, 1));
    expect_should_be(RENDER_EXTRACT_MODE_ZERO_LAG, render_extract_resolve_mode(RENDER_THREAD_MODE_OFF, false, false, 16));
#endif
    return true;
}

typedef struct HANDOFF_TEST_CTX {
    u64 executed_count;
    u64 mismatch_count;
    u64 last_seq;
} HANDOFF_TEST_CTX;

static b8 handoff_execute_cb(RENDER_EXTRACT_FRAME* frame, void* raw_ctx) {
    HANDOFF_TEST_CTX* ctx = (HANDOFF_TEST_CTX*)raw_ctx;
    const RENDER_EXTRACT_FRAME* active = render_extract_active_get();
    if (active != frame) {
        ctx->mismatch_count++;
        return false;
    }

    const u64 seq = frame->frame_seq;
    if (seq != ctx->last_seq + 1u) {
        ctx->mismatch_count++;
        return false;
    }
    ctx->last_seq = seq;

    // Verify object list snapshot isolation.
    if (frame->packet.view_count != 4 || !frame->packet.views) {
        ctx->mismatch_count++;
        return false;
    }
    const RENDER_VIEW_PACKET* world = &frame->packet.views[1];
    if (!world->objects || world->objects->count != 2) {
        ctx->mismatch_count++;
        return false;
    }
    if (world->objects->objects[0].draw.unique_id != (u32)(seq * 10u + 1u) ||
        world->objects->objects[1].draw.unique_id != (u32)(seq * 10u + 2u)) {
        ctx->mismatch_count++;
        return false;
    }

    // Verify lights snapshot isolation.
    if (!frame->lights.has_dir_light ||
        frame->lights.dir_light.direction.x != (f32)seq ||
        frame->lights.point_light_count != 1u ||
        frame->lights.point_lights[0].position.y != (f32)seq) {
        ctx->mismatch_count++;
        return false;
    }

    // Verify debug lines snapshot isolation.
    if (frame->debug_lines.line_count != 1u ||
        !frame->debug_lines.vertices ||
        frame->debug_lines.vertices[0].color != (u32)seq) {
        ctx->mismatch_count++;
        return false;
    }

    // Verify material buffer snapshot isolation.
    if (!frame->materials.valid || !frame->materials.buffer ||
        frame->materials.shadow_revision != seq * 3u) {
        ctx->mismatch_count++;
        return false;
    }
    u32 mat_val = 0;
    ycopy_memory(&mat_val, material_buffer_read(frame->materials.buffer, 0), sizeof(u32));
    if (mat_val != (u32)seq) {
        ctx->mismatch_count++;
        return false;
    }

    // Verify skinning snapshot isolation.
    if (!frame->skinning.has_data ||
        frame->skinning.batch != seq ||
        frame->skinning.joint_count != 2u ||
        frame->skinning.joints[0].rows[0].x != (f32)seq) {
        ctx->mismatch_count++;
        return false;
    }

    // Verify pick packet snapshot isolation.
    const PICK_PACKET_DATA* pick = (const PICK_PACKET_DATA*)frame->packet.views[3].extended_data;
    if (!pick || pick->pick_request_seq != seq || pick->mouse_x != (i16)(seq & 0x3FFF)) {
        ctx->mismatch_count++;
        return false;
    }

    // Verify UI layer snapshot isolation.
    const UI_PACKET_DATA* ui = (const UI_PACKET_DATA*)frame->packet.views[2].extended_data;
    if (!ui || !ui->ui_layers || ui->ui_layers->count != 1u ||
        !ui->ui_layers->layers[0] || ui->ui_layers->layers[0]->vertex_count != 4u) {
        ctx->mismatch_count++;
        return false;
    }
    const UI_VERTEX* verts = (const UI_VERTEX*)ui->ui_layers->layers[0]->vertices;
    if (verts[0].position.x != (f32)seq) {
        ctx->mismatch_count++;
        return false;
    }

    ctx->executed_count++;
    return true;
}

static u8 test_double_buffer_handoff_isolation(void) {
    HANDOFF_TEST_CTX ctx = {0};
    RENDER_EXTRACT_PIPELINE pipeline;
    E_RENDER_EXTRACT_MODE mode = render_extract_resolve_mode(RENDER_THREAD_MODE_ON, false, false, 4);
    expect_to_be_true(render_extract_pipeline_init(&pipeline, mode, handoff_execute_cb, &ctx));

    GEOMETRY dummy_geo = {0};
    dummy_geo.extents.min = (Vector3){{{-1.0f, -1.0f, -1.0f}}};
    dummy_geo.extents.max = (Vector3){{{1.0f, 1.0f, 1.0f}}};

    RENDER_OBJECT_LIST src_list = {0};
    RENDER_MATERIAL_BUFFER* src_mat = yallocate_aligned(sizeof(RENDER_MATERIAL_BUFFER), 16, MEMORY_TAG_ENGINE);
    yzero_memory(src_mat, sizeof(*src_mat));
    u32 mat_place = 0;
    expect_to_be_true(material_buffer_acquire(src_mat, 64, &mat_place));
    expect_should_be(0u, mat_place);

    RENDER_VIEW view_objs[4] = {0};
    view_objs[0].type = RENDERER_VIEW_KNOWN_TYPE_SKYBOX;
    view_objs[1].type = RENDERER_VIEW_KNOWN_TYPE_WORLD;
    view_objs[2].type = RENDERER_VIEW_KNOWN_TYPE_UI;
    view_objs[3].type = RENDERER_VIEW_KNOWN_TYPE_PICK;

    const u32 frames = 500;
    for (u64 f = 1; f <= frames; ++f) {
        render_object_list_begin(&src_list, false);
        GEOMETRY_RENDER_DATA d0 = {.geometry = &dummy_geo, .model = Matrice4_identity(), .unique_id = (u32)(f * 10u + 1u)};
        GEOMETRY_RENDER_DATA d1 = {.geometry = &dummy_geo, .model = Matrice4_identity(), .unique_id = (u32)(f * 10u + 2u)};
        render_object_list_push(&src_list, &d0, false);
        render_object_list_push(&src_list, &d1, false);
        render_object_list_end(&src_list);

        u32 mat_val = (u32)f;
        material_buffer_write(src_mat, mat_place, 0, &mat_val, sizeof(u32));

        DEBUG_LINE_VERTEX line_verts[4] = {0};
        for (u32 v = 0; v < 4; ++v) line_verts[v].color = (u32)f;

        SKIN_JOINT_ROWS joints[2] = {0};
        joints[0].rows[0].x = (f32)f;
        SKIN_CHUNK chunk = {.vertex_count = 64};

        UI_VERTEX ui_verts[4] = {0};
        ui_verts[0].position.x = (f32)f;
        UI_DRAW_COMMAND ui_cmd = {.index_count = 6};
        UI_DRAW_DATA ui_data = {
            .format = UI_VERTEX_FORMAT_BOX,
            .vertices = ui_verts,
            .vertex_count = 4,
            .commands = &ui_cmd,
            .command_count = 1,
        };
        UI_DRAW_LAYERS ui_layers = {.layers = {&ui_data}, .count = 1};
        UI_PACKET_DATA ui_pkt = {.ui_layers = &ui_layers};
        PICK_PACKET_DATA pick_pkt = {.objects = &src_list, .mouse_x = (i16)(f & 0x3FFF), .pick_request_seq = f};

        RENDER_VIEW_PACKET view_pkts[4] = {0};
        view_pkts[0].view = &view_objs[0];
        view_pkts[1].view = &view_objs[1];
        view_pkts[1].objects = &src_list;
        view_pkts[2].view = &view_objs[2];
        view_pkts[2].extended_data = &ui_pkt;
        view_pkts[3].view = &view_objs[3];
        view_pkts[3].extended_data = &pick_pkt;

        RENDER_PACKET src_pkt = {.view_count = 4, .views = view_pkts};

        RENDER_EXTRACT_FRAME* slot = render_extract_pipeline_begin_slot(&pipeline);
        expect_to_be_true(slot != 0);
        slot->lights.has_dir_light = true;
        slot->lights.dir_light.direction.x = (f32)f;
        slot->lights.point_light_count = 1;
        slot->lights.point_lights[0].position.y = (f32)f;

        expect_to_be_true(render_extract_copy_debug_lines(slot, 1, true, line_verts));
        expect_to_be_true(render_extract_copy_materials(&slot->materials, src_mat, f * 3u));
        expect_to_be_true(render_extract_copy_skinning(&slot->skinning, joints, 2, &chunk, 1, f));
        expect_to_be_true(render_extract_frame_copy_packet(slot, &src_pkt));

        // Poison source buffers immediately after submit to catch any missing copy / race!
        expect_to_be_true(render_extract_pipeline_submit(&pipeline, slot, false));
        u32 poison = 0xDEADBEEFu;
        material_buffer_write(src_mat, mat_place, 0, &poison, sizeof(u32));
        for (u32 v = 0; v < 4; ++v) line_verts[v].color = 0xFFFFFFFFu;
        joints[0].rows[0].x = -999.0f;
        ui_verts[0].position.x = -999.0f;
        pick_pkt.mouse_x = -1;
        pick_pkt.pick_request_seq = 0xFFFFFFFFULL;
        if (src_list.count >= 2) {
            src_list.objects[0].draw.unique_id = 0xBAD00001u;
            src_list.objects[1].draw.unique_id = 0xBAD00002u;
        }
    }

    render_extract_pipeline_flush(&pipeline);
    expect_should_be(frames, ctx.executed_count);
    expect_should_be(0u, ctx.mismatch_count);
    expect_should_be(frames, render_extract_pipeline_completed_seq(&pipeline));

    render_extract_pipeline_shutdown(&pipeline);
    render_object_list_destroy(&src_list);
    yfree(src_mat);
    return true;
}

static u8 test_source_id_and_incremental_copy(void) {
    GEOMETRY dummy_geo = {0};
    dummy_geo.extents.min = (Vector3){{{-1.0f, -1.0f, -1.0f}}};
    dummy_geo.extents.max = (Vector3){{{1.0f, 1.0f, 1.0f}}};

    RENDER_OBJECT_LIST src = {0};
    render_object_list_begin(&src, false);
    GEOMETRY_RENDER_DATA d0 = {.geometry = &dummy_geo, .model = Matrice4_identity(), .unique_id = 10};
    GEOMETRY_RENDER_DATA d1 = {.geometry = &dummy_geo, .model = Matrice4_identity(), .unique_id = 20};
    render_object_list_push(&src, &d0, false);
    render_object_list_push(&src, &d1, false);
    render_object_list_end(&src);

    expect_should_not_be(0, (i32)src.source_id);

    RENDER_OBJECT_LIST slot0 = {0};
    RENDER_OBJECT_LIST slot1 = {0};
    expect_to_be_true(render_extract_copy_object_list(&slot0, &src));
    expect_to_be_true(render_extract_copy_object_list(&slot1, &src));
    expect_should_be(src.source_id, slot0.source_id);
    expect_should_be(src.source_id, slot1.source_id);
    expect_should_be(src.revision, slot0.revision);
    expect_should_be(src.revision, slot1.revision);

    // Move only object 1 and ensure incremental copy propagates it to both slots.
    Matrice4 moved = Matrice4_translation((Vector3){{{5.0f, 6.0f, 7.0f}}});
    render_object_list_model_set(&src, 1, &moved);
    expect_to_be_true(render_extract_copy_object_list(&slot0, &src));
    expect_float_to_be(5.0f, slot0.objects[1].draw.model.data[12]);
    expect_to_be_true(render_extract_copy_object_list(&slot1, &src));
    expect_float_to_be(5.0f, slot1.objects[1].draw.model.data[12]);
    expect_should_be(src.source_id, slot0.source_id);
    expect_should_be(src.source_id, slot1.source_id);

    render_object_list_destroy(&slot0);
    render_object_list_destroy(&slot1);
    render_object_list_destroy(&src);
    return true;
}

static b8 noop_execute_cb(RENDER_EXTRACT_FRAME* frame, void* ctx) {
    (void)frame;
    if (ctx) {
        u64* count = (u64*)ctx;
        (*count)++;
    }
    return true;
}

static u8 test_zero_steady_state_allocs(void) {
    u64 executed = 0;
    RENDER_EXTRACT_PIPELINE pipeline;
    E_RENDER_EXTRACT_MODE mode = render_extract_resolve_mode(RENDER_THREAD_MODE_ON, false, false, 4);
    expect_to_be_true(render_extract_pipeline_init(&pipeline, mode, noop_execute_cb, &executed));

    GEOMETRY dummy_geo = {0};
    dummy_geo.extents.min = (Vector3){{{-1.0f, -1.0f, -1.0f}}};
    dummy_geo.extents.max = (Vector3){{{1.0f, 1.0f, 1.0f}}};
    RENDER_OBJECT_LIST src_list = {0};
    render_object_list_begin(&src_list, false);
    GEOMETRY_RENDER_DATA d0 = {.geometry = &dummy_geo, .model = Matrice4_identity(), .unique_id = 1};
    render_object_list_push(&src_list, &d0, false);
    render_object_list_end(&src_list);

    RENDER_MATERIAL_BUFFER* src_mat = yallocate_aligned(sizeof(RENDER_MATERIAL_BUFFER), 16, MEMORY_TAG_ENGINE);
    yzero_memory(src_mat, sizeof(*src_mat));
    u32 mat_place = 0;
    expect_to_be_true(material_buffer_acquire(src_mat, 64, &mat_place));

    SKIN_JOINT_ROWS joints[4] = {0};
    SKIN_CHUNK chunk = {.vertex_count = 64};
    DEBUG_LINE_VERTEX lines[4] = {0};
    RENDER_VIEW view_world = {.type = RENDERER_VIEW_KNOWN_TYPE_WORLD};
    RENDER_VIEW_PACKET vpkt = {.view = &view_world, .objects = &src_list};
    RENDER_PACKET pkt = {.view_count = 1, .views = &vpkt};

    // Warm up both slots before locking memory.
    for (u32 i = 0; i < 4; ++i) {
        RENDER_EXTRACT_FRAME* slot = render_extract_pipeline_begin_slot(&pipeline);
        expect_to_be_true(render_extract_copy_debug_lines(slot, 1, false, lines));
        expect_to_be_true(render_extract_copy_materials(&slot->materials, src_mat, 1));
        expect_to_be_true(render_extract_copy_skinning(&slot->skinning, joints, 4, &chunk, 1, i + 1));
        expect_to_be_true(render_extract_frame_copy_packet(slot, &pkt));
        expect_to_be_true(render_extract_pipeline_submit(&pipeline, slot, false));
    }
    render_extract_pipeline_flush(&pipeline);

    MEMORY_HEAP_STATS before, after;
    ymemory_heap_stats(&before);
    memory_system_lock(true);

    const u32 steady_frames = 200;
    for (u32 i = 0; i < steady_frames; ++i) {
        RENDER_EXTRACT_FRAME* slot = render_extract_pipeline_begin_slot(&pipeline);
        expect_to_be_true(slot != 0);
        expect_to_be_true(render_extract_copy_debug_lines(slot, 1, false, lines));
        expect_to_be_true(render_extract_copy_materials(&slot->materials, src_mat, 1));
        expect_to_be_true(render_extract_copy_skinning(&slot->skinning, joints, 4, &chunk, 1, i + 10));
        expect_to_be_true(render_extract_frame_copy_packet(slot, &pkt));
        expect_to_be_true(render_extract_pipeline_submit(&pipeline, slot, false));
    }
    render_extract_pipeline_flush(&pipeline);

    memory_system_lock(false);
    ymemory_heap_stats(&after);

    expect_should_be(before.total_allocations, after.total_allocations);
    expect_should_be((u64)(4 + steady_frames), executed);

    render_extract_pipeline_shutdown(&pipeline);
    render_object_list_destroy(&src_list);
    yfree(src_mat);
    return true;
}

static u64 retire_counter = 0;
static u64 retire_last_id = 0;
static void retire_cb(const void* payload, u32 payload_size) {
    (void)payload_size;
    u64 id = 0;
    ycopy_memory(&id, payload, sizeof(id));
    retire_counter++;
    retire_last_id = id;
}

static u8 test_retire_queue(void) {
    retire_counter = 0;
    retire_last_id = 0;

    RENDER_EXTRACT_PIPELINE pipeline;
    expect_to_be_true(render_extract_pipeline_init(&pipeline, RENDER_EXTRACT_MODE_ZERO_LAG, noop_execute_cb, 0));

    u64 id1 = 1, id2 = 2, id3 = 3;
    expect_to_be_true(render_retire_enqueue(&pipeline, 2, retire_cb, &id1, sizeof(id1)));
    expect_to_be_true(render_retire_enqueue(&pipeline, 3, retire_cb, &id2, sizeof(id2)));
    expect_should_be(0u, retire_counter);

    // Advance completed_seq to 2 via two inline frames.
    RENDER_EXTRACT_FRAME* s1 = render_extract_pipeline_begin_slot(&pipeline);
    expect_to_be_true(render_extract_pipeline_submit(&pipeline, s1, true));
    expect_should_be(0u, retire_counter);

    RENDER_EXTRACT_FRAME* s2 = render_extract_pipeline_begin_slot(&pipeline);
    expect_to_be_true(render_extract_pipeline_submit(&pipeline, s2, true));
    expect_should_be(1u, retire_counter);
    expect_should_be(1u, retire_last_id);

    // Queue already-complete frame executes immediately.
    expect_to_be_true(render_retire_enqueue(&pipeline, 1, retire_cb, &id3, sizeof(id3)));
    expect_should_be(2u, retire_counter);

    // Overflow auto-drains with zero heap allocations.
    for (u64 i = 0; i < RENDER_RETIRE_MAX_ENTRIES + 10u; ++i) {
        u64 val = 100u + i;
        expect_to_be_true(render_retire_enqueue(&pipeline, 9999u, retire_cb, &val, sizeof(val)));
    }
    expect_to_be_true(retire_counter >= 2u + RENDER_RETIRE_MAX_ENTRIES);

    // Shutdown drains remaining entries with force_all.
    render_extract_pipeline_shutdown(&pipeline);
    expect_should_be(2u + 1u + RENDER_RETIRE_MAX_ENTRIES + 10u, retire_counter);
    return true;
}

static u8 test_idle_park_and_restart(void) {
#if !defined(RENDER_EXTRACT_NO_THREADS)
    RENDER_EXTRACT_PIPELINE pipeline;
    expect_to_be_true(render_extract_pipeline_init(&pipeline, RENDER_EXTRACT_MODE_OVERLAPPED, noop_execute_cb, 0));

    // Warm up one frame so the thread is parked cleanly.
    RENDER_EXTRACT_FRAME* slot = render_extract_pipeline_begin_slot(&pipeline);
    expect_to_be_true(render_extract_pipeline_submit(&pipeline, slot, false));
    render_extract_pipeline_flush(&pipeline);

    f64 cpu_before = process_cpu_time_ms();
    platform_sleep(50);
    f64 cpu_after = process_cpu_time_ms();
    f64 cpu_used = cpu_after - cpu_before;
    PRINT_INFO("render_extract idle CPU over 50ms: %.3f ms", cpu_used);
    expect_to_be_true(cpu_used < 5.0);

    render_extract_pipeline_shutdown(&pipeline);

    // Restart stress: 20 clean spawn/submit/join cycles.
    for (u32 cycle = 0; cycle < 20; ++cycle) {
        u64 executed = 0;
        expect_to_be_true(render_extract_pipeline_init(&pipeline, RENDER_EXTRACT_MODE_OVERLAPPED, noop_execute_cb, &executed));
        for (u32 f = 0; f < 5; ++f) {
            RENDER_EXTRACT_FRAME* s = render_extract_pipeline_begin_slot(&pipeline);
            expect_to_be_true(render_extract_pipeline_submit(&pipeline, s, false));
        }
        render_extract_pipeline_flush(&pipeline);
        expect_should_be(5u, executed);
        render_extract_pipeline_shutdown(&pipeline);
    }
#else
    (void)process_cpu_time_ms();
#endif
    return true;
}

static u64 stress_retire_count = 0;
static void stress_retire_cb(const void* payload, u32 payload_size) {
    (void)payload;
    (void)payload_size;
    stress_retire_count++;
}

static u8 test_contention_stress(void) {
    stress_retire_count = 0;
    HANDOFF_TEST_CTX ctx = {0};
    RENDER_EXTRACT_PIPELINE pipeline;
    E_RENDER_EXTRACT_MODE mode = render_extract_resolve_mode(RENDER_THREAD_MODE_ON, false, false, 4);
    expect_to_be_true(render_extract_pipeline_init(&pipeline, mode, noop_execute_cb, &ctx.executed_count));

    for (u64 f = 1; f <= 1000; ++f) {
        RENDER_EXTRACT_FRAME* s = render_extract_pipeline_begin_slot(&pipeline);
        expect_to_be_true(s != 0);
        if ((f % 7u) == 0u) {
            expect_to_be_true(render_retire_enqueue(&pipeline, f, stress_retire_cb, &f, sizeof(f)));
        }
        if ((f % 31u) == 0u) {
            s->sync_after = true;
        }
        expect_to_be_true(render_extract_pipeline_submit(&pipeline, s, (f % 17u) == 0u));
        if ((f % 23u) == 0u) {
            render_extract_pipeline_flush(&pipeline);
        }
    }
    render_extract_pipeline_flush(&pipeline);
    render_extract_pipeline_shutdown(&pipeline);
    expect_should_be(1000u, ctx.executed_count);
    expect_should_be(1000u / 7u, stress_retire_count);
    return true;
}

void render_extract_register_tests(void) {
    test_manager_register_test(test_mode_resolution, "render_extract mode resolution matrix");
    test_manager_register_test(test_double_buffer_handoff_isolation, "render_extract double-buffer handoff & snapshot isolation (500 frames)");
    test_manager_register_test(test_source_id_and_incremental_copy, "render_extract source_id preservation & incremental object copy");
    test_manager_register_test(test_zero_steady_state_allocs, "render_extract zero steady-state heap allocations under lock");
    test_manager_register_test(test_retire_queue, "render_extract frame-fenced RENDER_RETIRE_QUEUE");
    test_manager_register_test(test_idle_park_and_restart, "render_extract zero-spin idle park & 20x restart/join");
    test_manager_register_test(test_contention_stress, "render_extract contention & mixed inline/async flush stress (1000 frames)");
}
