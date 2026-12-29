#include "yaudio_tests.h"

#include "../expect.h"
#include "../test_manager.h"

#include <audio/yaudio_bus.h>
#include <audio/yaudio_graph.h>
#include <core/ymemory.h>
#include <core/ythread.h>

#include <math.h>
#include <stdatomic.h>
#include <stdint.h>
#include <string.h>

#define RATE 48000U
#define SWAP_TEST_FRAMES (1000U * YAUDIO_BLOCK_FRAMES)

static f32 g_buf[SWAP_TEST_FRAMES * 2];

static f32 graph_loudest(const f32* values, u32 count) {
    f32 result = 0.0f;
    for (u32 i = 0; i < count; ++i) {
        const f32 a = fabsf(values[i]);
        if (a > result) result = a;
    }
    return result;
}

static f32 graph_largest_step(const f32* values, u32 count) {
    f32 result = 0.0f;
    for (u32 i = 1; i < count; ++i) {
        const f32 d = fabsf(values[i] - values[i - 1]);
        if (d > result) result = d;
    }
    return result;
}

static YAUDIO_CONTEXT* mono_ctx(void) {
    return yaudio_create(&(YAUDIO_CONFIG){.sample_rate = RATE, .channel_count = 1});
}

// 1. Default named buses, multi-bus summing, handle & name routing, dynamic rerouting.
static u8 default_buses_and_routing(void) {
    YAUDIO_CONTEXT* audio = mono_ctx();
    expect_to_be_true(audio != 0);

    const YAUDIO_BUS_HANDLE master = yaudio_bus_master(audio);
    const YAUDIO_BUS_HANDLE music = yaudio_bus_find(audio, YAUDIO_BUS_MUSIC);
    const YAUDIO_BUS_HANDLE sfx = yaudio_bus_find(audio, YAUDIO_BUS_SFX);
    const YAUDIO_BUS_HANDLE voice = yaudio_bus_find(audio, YAUDIO_BUS_VOICE);
    const YAUDIO_BUS_HANDLE ui = yaudio_bus_find(audio, YAUDIO_BUS_UI);
    expect_to_be_true(yaudio_bus_is_valid(audio, master));
    expect_to_be_true(yaudio_bus_is_valid(audio, music));
    expect_to_be_true(yaudio_bus_is_valid(audio, sfx));
    expect_to_be_true(yaudio_bus_is_valid(audio, voice));
    expect_to_be_true(yaudio_bus_is_valid(audio, ui));
    expect_should_be(5, yaudio_bus_count(audio));
    expect_should_be(0, strcmp(yaudio_bus_name(audio, music), "Music"));
    expect_to_be_false(yaudio_bus_is_valid(audio, yaudio_bus_find(audio, "NoSuchBus")));

    // Invalid bus handle / name rejected.
    expect_to_be_false(yaudio_voice_play(audio, &(YAUDIO_VOICE_DESC){.frequency = 440.0f, .gain = 0.2f, .bus = {9, 99}}, 0));
    expect_to_be_false(yaudio_voice_play(audio, &(YAUDIO_VOICE_DESC){.frequency = 440.0f, .gain = 0.2f, .bus_name = "Ghost"}, 0));

    YAUDIO_VOICE_HANDLE v_music, v_sfx;
    expect_to_be_true(yaudio_voice_play(audio, &(YAUDIO_VOICE_DESC){.frequency = 440.0f, .gain = 0.3f, .bus = music}, &v_music));
    expect_to_be_true(yaudio_voice_play(audio, &(YAUDIO_VOICE_DESC){.frequency = 660.0f, .gain = 0.2f, .bus_name = "SFX"}, &v_sfx));
    expect_to_be_true(yaudio_render_frames(audio, g_buf, 1024));
    expect_to_be_true(graph_loudest(g_buf + 512, 512) > 0.45f);

    // Lower Music gain smoothly.
    expect_to_be_true(yaudio_bus_gain_set(audio, music, 0.5f));
    expect_to_be_true(fabsf(yaudio_bus_gain_get(audio, music) - 0.5f) < 0.0001f);
    expect_to_be_true(yaudio_render_frames(audio, g_buf + 1024, 1024));
    expect_to_be_true(graph_largest_step(g_buf + 512, 1536) < 0.07f);
    // Peak should be around 0.15 (Music) + 0.20 (SFX) = 0.35.
    const f32 after_peak = graph_loudest(g_buf + 1536, 512);
    expect_to_be_true(after_peak > 0.30f && after_peak < 0.36f);

    // Reroute SFX voice onto Music bus (gain 0.5).
    expect_to_be_true(yaudio_voice_bus_set(audio, v_sfx, music));
    expect_to_be_true(yaudio_render_frames(audio, g_buf + 2048, 1024));
    const f32 rerouted_peak = graph_loudest(g_buf + 2560, 512);
    expect_to_be_true(rerouted_peak > 0.20f && rerouted_peak < 0.26f);

    // Master gain scales sum.
    expect_to_be_true(yaudio_master_gain_set(audio, 0.5f));
    expect_to_be_true(yaudio_render_frames(audio, g_buf + 3072, 1024));
    const f32 master_peak = graph_loudest(g_buf + 3584, 512);
    expect_to_be_true(master_peak > 0.10f && master_peak < 0.135f);

    // Built-ins cannot be destroyed.
    expect_to_be_false(yaudio_bus_destroy(audio, master));
    expect_to_be_false(yaudio_bus_destroy(audio, music));
    expect_to_be_false(yaudio_bus_gain_set(audio, music, NAN));
    expect_to_be_false(yaudio_bus_gain_set(audio, music, -1.0f));

    yaudio_destroy(audio);
    expect_should_be(0ULL, ymemory_get_tag_usage(MEMORY_TAG_AUDIO));
    return true;
}

// 2. Custom bus hierarchy, cascaded gain, and safe destroy while a voice plays.
static u8 custom_bus_hierarchy_and_destroy(void) {
    YAUDIO_CONTEXT* audio = mono_ctx();
    const YAUDIO_BUS_HANDLE sfx = yaudio_bus_find(audio, YAUDIO_BUS_SFX);
    YAUDIO_BUS_HANDLE gunshots = YAUDIO_INVALID_BUS;
    expect_to_be_true(yaudio_bus_create(audio, "Gunshots", sfx, &gunshots));
    expect_to_be_true(yaudio_bus_is_valid(audio, gunshots));
    expect_should_be(6, yaudio_bus_count(audio));
    // Duplicate name rejected.
    expect_to_be_false(yaudio_bus_create(audio, "Gunshots", sfx, 0));

    expect_to_be_true(yaudio_bus_gain_set(audio, sfx, 0.5f));
    expect_to_be_true(yaudio_bus_gain_set(audio, gunshots, 0.5f));
    expect_to_be_true(yaudio_voice_play(audio, &(YAUDIO_VOICE_DESC){.frequency = 440.0f, .gain = 0.8f, .bus = gunshots}, 0));
    expect_to_be_true(yaudio_render_frames(audio, g_buf, 1024));
    yaudio_update(audio);
    // Cascaded gain: 0.8 * 0.5 (Gunshots) * 0.5 (SFX) = 0.2.
    const f32 peak_hier = graph_loudest(g_buf + 512, 512);
    expect_to_be_true(peak_hier > 0.18f && peak_hier < 0.21f);

    // Destroy Gunshots while playing: voice safely falls back to Master (gain 1.0 -> 0.8).
    expect_to_be_true(yaudio_bus_destroy(audio, gunshots));
    expect_to_be_false(yaudio_bus_is_valid(audio, gunshots));
    expect_to_be_false(yaudio_bus_gain_set(audio, gunshots, 0.2f));
    expect_should_be(5, yaudio_bus_count(audio));
    expect_to_be_true(yaudio_render_frames(audio, g_buf + 1024, 1024));
    yaudio_update(audio);
    const f32 peak_after = graph_loudest(g_buf + 1536, 512);
    expect_to_be_true(peak_after > 0.75f && peak_after < 0.82f);

    yaudio_destroy(audio);
    expect_should_be(0ULL, ymemory_get_tag_usage(MEMORY_TAG_AUDIO));
    return true;
}

// 3. Mute & Solo hierarchy semantics without clicks.
static u8 mute_and_solo_semantics(void) {
    YAUDIO_CONTEXT* audio = mono_ctx();
    const YAUDIO_BUS_HANDLE master = yaudio_bus_master(audio);
    const YAUDIO_BUS_HANDLE music = yaudio_bus_find(audio, YAUDIO_BUS_MUSIC);
    const YAUDIO_BUS_HANDLE sfx = yaudio_bus_find(audio, YAUDIO_BUS_SFX);
    YAUDIO_BUS_HANDLE sub = YAUDIO_INVALID_BUS;
    expect_to_be_true(yaudio_bus_create(audio, "SubMusic", music, &sub));

    expect_to_be_true(yaudio_voice_play(audio, &(YAUDIO_VOICE_DESC){.frequency = 220.0f, .gain = 0.25f, .bus = master}, 0));
    expect_to_be_true(yaudio_voice_play(audio, &(YAUDIO_VOICE_DESC){.frequency = 440.0f, .gain = 0.25f, .bus = sfx}, 0));
    expect_to_be_true(yaudio_voice_play(audio, &(YAUDIO_VOICE_DESC){.frequency = 660.0f, .gain = 0.25f, .bus = sub}, 0));
    expect_to_be_true(yaudio_render_frames(audio, g_buf, 1024));
    // max(0.25 * (sin(x) + sin(2x) + sin(3x))) is ~0.625.
    const f32 all_peak = graph_loudest(g_buf + 512, 512);
    expect_to_be_true(all_peak > 0.60f && all_peak < 0.65f);

    // Mute SFX -> Master (220 Hz, 0.25) + SubMusic (660 Hz, 0.25); max is ~0.383.
    expect_to_be_true(yaudio_bus_mute_set(audio, sfx, true));
    expect_to_be_true(yaudio_bus_mute_get(audio, sfx));
    expect_to_be_true(yaudio_render_frames(audio, g_buf + 1024, 1024));
    const f32 muted_peak = graph_loudest(g_buf + 1536, 512);
    expect_to_be_true(muted_peak > 0.35f && muted_peak < 0.42f);
    expect_to_be_true(yaudio_bus_mute_set(audio, sfx, false));

    // Solo Music -> direct Master and SFX are silenced; SubMusic (descendant of Music) stays audible through Master!
    expect_to_be_true(yaudio_bus_solo_set(audio, music, true));
    expect_to_be_true(yaudio_bus_solo_get(audio, music));
    expect_to_be_true(yaudio_render_frames(audio, g_buf + 2048, 1024));
    const f32 solo_peak = graph_loudest(g_buf + 2560, 512);
    expect_to_be_true(solo_peak > 0.23f && solo_peak < 0.26f);

    // Mute beats solo on the same bus -> total silence.
    expect_to_be_true(yaudio_bus_mute_set(audio, music, true));
    expect_to_be_true(yaudio_render_frames(audio, g_buf + 3072, 1024));
    expect_to_be_true(graph_loudest(g_buf + 3584, 512) == 0.0f);

    // Unmute & unsolo -> restores all smoothly without clicks.
    expect_to_be_true(yaudio_bus_mute_set(audio, music, false));
    expect_to_be_true(yaudio_bus_solo_set(audio, music, false));
    expect_to_be_true(yaudio_render_frames(audio, g_buf + 4096, 1024));
    const f32 restored_peak = graph_loudest(g_buf + 4608, 512);
    expect_to_be_true(restored_peak > 0.60f && restored_peak < 0.65f);
    expect_to_be_true(graph_largest_step(g_buf + 512, 4608) < 0.07f);

    yaudio_update(audio);
    yaudio_destroy(audio);
    expect_should_be(0ULL, ymemory_get_tag_usage(MEMORY_TAG_AUDIO));
    return true;
}

// 4. Peak/RMS meter telemetry, stereo independence, clipping counter, and odd chunk sizes.
static u8 bus_meter_telemetry(void) {
    YAUDIO_CONTEXT* audio = yaudio_create(&(YAUDIO_CONFIG){.sample_rate = RATE, .channel_count = 2});
    const YAUDIO_BUS_HANDLE music = yaudio_bus_find(audio, YAUDIO_BUS_MUSIC);
    const YAUDIO_BUS_HANDLE sfx = yaudio_bus_find(audio, YAUDIO_BUS_SFX);

    // Left-only 0.8 sine on Music.
    YAUDIO_VOICE_HANDLE voice;
    expect_to_be_true(yaudio_voice_play(audio, &(YAUDIO_VOICE_DESC){.frequency = 440.0f, .gain = 0.8f, .pan = -1.0f, .bus = music}, &voice));
    expect_to_be_true(yaudio_render_frames(audio, g_buf, 1024));
    YAUDIO_BUS_METER m_music, m_sfx;
    expect_to_be_true(yaudio_bus_meter(audio, music, &m_music));
    expect_to_be_true(yaudio_bus_meter(audio, sfx, &m_sfx));
    expect_to_be_true(m_music.peak[0] > 0.78f && m_music.peak[0] < 0.81f);
    expect_to_be_true(m_music.peak[1] < 0.0001f);
    const f32 expected_rms = 0.8f * 0.70710678f;
    expect_to_be_true(fabsf(m_music.rms[0] - expected_rms) < 0.08f);
    expect_should_be(0U, m_music.clip_count);
    expect_to_be_true(m_sfx.peak[0] == 0.0f && m_sfx.peak[1] == 0.0f);

    // Odd chunk size (129 frames) must not clobber the full 128-frame window with a 1-frame tail.
    expect_to_be_true(yaudio_render_frames(audio, g_buf, 129));
    expect_to_be_true(yaudio_bus_meter(audio, music, &m_music));
    expect_to_be_true(m_music.peak[0] > 0.70f);

    // Drive SFX past 1.0 before Master clamp -> clip_count > 0.
    expect_to_be_true(yaudio_voice_play(audio, &(YAUDIO_VOICE_DESC){.frequency = 440.0f, .gain = 1.5f, .pan = 1.0f, .bus = sfx}, 0));
    expect_to_be_true(yaudio_render_frames(audio, g_buf, 1024));
    expect_to_be_true(yaudio_bus_meter(audio, sfx, &m_sfx));
    expect_to_be_true(m_sfx.peak[1] > 1.45f && m_sfx.clip_count > 0);

    // Stop voice -> Music meter returns to 0.
    expect_to_be_true(yaudio_voice_stop(audio, voice));
    expect_to_be_true(yaudio_render_frames(audio, g_buf, 1024));
    expect_to_be_true(yaudio_bus_meter(audio, music, &m_music));
    expect_to_be_true(m_music.peak[0] == 0.0f && m_music.rms[0] == 0.0f);

    yaudio_destroy(audio);
    expect_should_be(0ULL, ymemory_get_tag_usage(MEMORY_TAG_AUDIO));
    return true;
}

// 5. Kahn compiler diagnostics & cycle rejection.
static u8 graph_compile_diagnostics(void) {
    YAUDIO_CONTEXT* audio = mono_ctx();
    YAUDIO_GRAPH_DIAG diag;

    // Empty graph.
    YAUDIO_GRAPH_BUILDER* b = yaudio_graph_builder_create(audio);
    expect_to_be_true(yaudio_graph_compile(audio, b, &diag) == 0);
    expect_should_be(YAUDIO_GRAPH_ERR_EMPTY, diag.error);
    expect_to_be_true(diag.message[0] != '\0');
    yaudio_graph_builder_destroy(b);

    // Unknown node type.
    b = yaudio_graph_builder_create(audio);
    expect_should_be(0U, yaudio_graph_builder_add_node(b, "does_not_exist", 0));
    yaudio_graph_builder_destroy(b);

    // Missing output.
    b = yaudio_graph_builder_create(audio);
    u32 g1 = yaudio_graph_builder_add_node(b, "gain", "g1");
    expect_to_be_true(g1 != 0);
    expect_to_be_true(yaudio_graph_compile(audio, b, &diag) == 0);
    expect_should_be(YAUDIO_GRAPH_ERR_NO_OUTPUT, diag.error);
    yaudio_graph_builder_destroy(b);

    // Bad edge / out-of-range ports.
    b = yaudio_graph_builder_create(audio);
    g1 = yaudio_graph_builder_add_node(b, "gain", "g1");
    expect_to_be_false(yaudio_graph_builder_connect(b, g1, 1, g1, 0));
    expect_to_be_false(yaudio_graph_builder_connect(b, g1, 0, 99, 0));
    yaudio_graph_builder_destroy(b);

    // Duplicate bus node.
    b = yaudio_graph_builder_create(audio);
    const u32 m1 = yaudio_graph_builder_add_bus(b, yaudio_bus_master(audio));
    const u32 m2 = yaudio_graph_builder_add_bus(b, yaudio_bus_master(audio));
    yaudio_graph_builder_set_output(b, m1, 0);
    expect_to_be_true(yaudio_graph_compile(audio, b, &diag) == 0);
    expect_should_be(YAUDIO_GRAPH_ERR_DUPLICATE_BUS, diag.error);
    expect_to_be_true(diag.node_a == m1 && diag.node_b == m2);
    yaudio_graph_builder_destroy(b);

    // Self-loop (A -> A).
    b = yaudio_graph_builder_create(audio);
    g1 = yaudio_graph_builder_add_node(b, "gain", "self");
    expect_to_be_true(yaudio_graph_builder_connect(b, g1, 0, g1, 0));
    yaudio_graph_builder_set_output(b, g1, 0);
    expect_to_be_true(yaudio_graph_compile(audio, b, &diag) == 0);
    expect_should_be(YAUDIO_GRAPH_ERR_CYCLE, diag.error);
    expect_to_be_true(diag.node_a == g1 && diag.node_b == g1 && diag.message[0] != '\0');
    yaudio_graph_builder_destroy(b);

    // 2-node cycle (A -> B -> A).
    b = yaudio_graph_builder_create(audio);
    const u32 a = yaudio_graph_builder_add_node(b, "gain", "a");
    const u32 bn = yaudio_graph_builder_add_node(b, "gain", "b");
    expect_to_be_true(yaudio_graph_builder_connect(b, a, 0, bn, 0));
    expect_to_be_true(yaudio_graph_builder_connect(b, bn, 0, a, 0));
    yaudio_graph_builder_set_output(b, bn, 0);
    expect_to_be_true(yaudio_graph_compile(audio, b, &diag) == 0);
    expect_should_be(YAUDIO_GRAPH_ERR_CYCLE, diag.error);
    expect_to_be_true(diag.message[0] != '\0');
    yaudio_graph_builder_destroy(b);

    // 3-node cycle (A -> B -> C -> A).
    b = yaudio_graph_builder_create(audio);
    const u32 n1 = yaudio_graph_builder_add_node(b, "gain", "n1");
    const u32 n2 = yaudio_graph_builder_add_node(b, "gain", "n2");
    const u32 n3 = yaudio_graph_builder_add_node(b, "gain", "n3");
    expect_to_be_true(yaudio_graph_builder_connect(b, n1, 0, n2, 0));
    expect_to_be_true(yaudio_graph_builder_connect(b, n2, 0, n3, 0));
    expect_to_be_true(yaudio_graph_builder_connect(b, n3, 0, n1, 0));
    yaudio_graph_builder_set_output(b, n3, 0);
    expect_to_be_true(yaudio_graph_compile(audio, b, &diag) == 0);
    expect_should_be(YAUDIO_GRAPH_ERR_CYCLE, diag.error);
    yaudio_graph_builder_destroy(b);

    yaudio_destroy(audio);
    expect_should_be(0ULL, ymemory_get_tag_usage(MEMORY_TAG_AUDIO));
    return true;
}

// 6. Custom DSP node alignment, lifecycle, fan-in summing, param_set, and NaN sanitization.
typedef struct ALIGN_TEST_STATE {
    u32 init_called;
    u32 process_called;
    b8 aligned_ok;
} ALIGN_TEST_STATE;

static _Atomic u32 g_custom_destroy_count;

static void custom_init_fn(void* state, u32 sr, u32 ch, const f32* params, u32 param_count, void* user_data) {
    (void)sr;
    (void)ch;
    (void)params;
    (void)param_count;
    (void)user_data;
    ALIGN_TEST_STATE* s = state;
    s->init_called = 1;
    s->aligned_ok = (((uintptr_t)state) % 16U) == 0;
}

static void custom_process_fn(const YAUDIO_NODE_PROCESS_CTX* ctx) {
    ALIGN_TEST_STATE* s = ctx->state;
    s->process_called++;
    for (u32 p = 0; p < ctx->input_count; ++p) {
        if ((((uintptr_t)ctx->inputs[p]) % 16U) != 0) s->aligned_ok = false;
    }
    for (u32 p = 0; p < ctx->output_count; ++p) {
        if ((((uintptr_t)ctx->outputs[p]) % 16U) != 0) s->aligned_ok = false;
    }
    if ((((uintptr_t)ctx->state) % 16U) != 0) s->aligned_ok = false;

    const b8 emit_nan = ctx->user_data && (*(b8*)ctx->user_data);
    const u32 count = ctx->frame_count * ctx->channel_count;
    for (u32 i = 0; i < count; ++i) {
        ctx->outputs[0][i] = emit_nan ? (f32)NAN : ctx->inputs[0][i] * 0.5f;
    }
}

static void custom_destroy_fn(void* state, void* user_data) {
    (void)user_data;
    ALIGN_TEST_STATE* s = state;
    if (s && s->init_called && s->aligned_ok) {
        atomic_fetch_add(&g_custom_destroy_count, 1);
    }
}

static void custom_pass_process(const YAUDIO_NODE_PROCESS_CTX* ctx) {
    const u32 count = ctx->frame_count * ctx->channel_count;
    memcpy(ctx->outputs[0], ctx->inputs[0], (size_t)count * sizeof(f32));
}

static u8 custom_dsp_alignment_and_fanin(void) {
    atomic_store(&g_custom_destroy_count, 0);
    YAUDIO_CONTEXT* audio = mono_ctx();
    expect_to_be_true(yaudio_graph_node_type_exists(audio, "bus"));
    expect_to_be_true(yaudio_graph_node_type_exists(audio, "gain"));
    expect_to_be_true(yaudio_graph_node_type_exists(audio, "mix"));
    expect_to_be_true(yaudio_graph_node_type_register(audio, &(YAUDIO_NODE_TYPE_DESC){
        .name = "test_pass",
        .input_count = 1,
        .output_count = 1,
        .process = custom_pass_process,
    }));
    expect_to_be_true(yaudio_graph_node_type_exists(audio, "test_pass"));

    b8 emit_nan = false;
    YAUDIO_GRAPH_BUILDER* b = yaudio_graph_builder_create(audio);
    const u32 m = yaudio_graph_builder_add_bus(b, yaudio_bus_master(audio));
    const u32 sfx = yaudio_graph_builder_add_bus(b, yaudio_bus_find(audio, YAUDIO_BUS_SFX));
    const u32 pass = yaudio_graph_builder_add_node(b, "test_pass", "pass");
    const u32 gain_node = yaudio_graph_builder_add_node(b, "gain", "trim");
    const u32 mix_node = yaudio_graph_builder_add_node(b, "mix", "sum");
    const u32 custom = yaudio_graph_builder_add_custom(b, "half_align", custom_process_fn, &emit_nan, 1, 1);
    expect_to_be_true(yaudio_graph_builder_set_custom_hooks(b, custom, custom_init_fn, 0, custom_destroy_fn, sizeof(ALIGN_TEST_STATE)));
    expect_to_be_true(yaudio_graph_builder_set_param(b, gain_node, 0, 1.0f));
    expect_to_be_true(yaudio_graph_builder_set_param(b, mix_node, 0, 1.0f));
    expect_to_be_true(yaudio_graph_builder_set_param(b, mix_node, 1, 1.0f));
    // Fan-in into Master from both pass(sfx) and custom(sfx), then mix -> gain -> output.
    expect_to_be_true(yaudio_graph_builder_connect(b, sfx, 0, pass, 0));
    expect_to_be_true(yaudio_graph_builder_connect(b, sfx, 0, custom, 0));
    expect_to_be_true(yaudio_graph_builder_connect(b, pass, 0, m, 0));
    expect_to_be_true(yaudio_graph_builder_connect(b, custom, 0, m, 0));
    expect_to_be_true(yaudio_graph_builder_connect(b, m, 0, mix_node, 0));
    expect_to_be_true(yaudio_graph_builder_connect(b, mix_node, 0, gain_node, 0));
    expect_to_be_true(yaudio_graph_builder_set_output(b, gain_node, 0));

    YAUDIO_GRAPH_DIAG diag;
    YAUDIO_GRAPH* g = yaudio_graph_compile(audio, b, &diag);
    expect_to_be_true(g != 0 && diag.error == YAUDIO_GRAPH_OK);
    yaudio_graph_builder_destroy(b);
    expect_to_be_true(yaudio_graph_swap(audio, g));

    expect_to_be_true(yaudio_voice_play(audio, &(YAUDIO_VOICE_DESC){.frequency = 440.0f, .gain = 0.4f, .bus_name = "SFX"}, 0));
    expect_to_be_true(yaudio_render_frames(audio, g_buf, 1024));
    // Expected: 0.4 * (1.0 pass + 0.5 custom) = 0.6.
    const f32 p1 = graph_loudest(g_buf + 512, 512);
    expect_to_be_true(p1 > 0.57f && p1 < 0.62f);

    // Runtime param change on gain node: 0.5 -> ~0.3 smoothly without clicks.
    expect_to_be_true(yaudio_graph_param_set(audio, gain_node, 0, 0.5f));
    expect_to_be_true(yaudio_render_frames(audio, g_buf + 1024, 1024));
    const f32 p2 = graph_loudest(g_buf + 1536, 512);
    expect_to_be_true(p2 > 0.28f && p2 < 0.315f);
    expect_to_be_true(graph_largest_step(g_buf + 512, 1536) < 0.07f);

    // NaN from custom DSP must be sanitized to 0.0f.
    emit_nan = true;
    expect_to_be_true(yaudio_render_frames(audio, g_buf + 2048, 256));
    for (u32 i = 0; i < 256; ++i) expect_to_be_true(isfinite(g_buf[2048 + i]) && g_buf[2048 + i] == 0.0f);

    expect_to_be_true(yaudio_graph_reset_default(audio));
    expect_to_be_true(yaudio_render_frames(audio, g_buf, 512));
    yaudio_update(audio);
    expect_should_be(1U, atomic_load(&g_custom_destroy_count));

    yaudio_destroy(audio);
    expect_should_be(0ULL, ymemory_get_tag_usage(MEMORY_TAG_AUDIO));
    return true;
}

// 7. Live hot-swap across 1,000 blocks: zero clicks, zero allocs, zero leaks.
static void passthrough_custom_init(void* state, u32 sr, u32 ch, const f32* params, u32 param_count, void* user_data) {
    (void)state;
    (void)sr;
    (void)ch;
    (void)params;
    (void)param_count;
    (void)user_data;
}

static void passthrough_custom_destroy(void* state, void* user_data) {
    (void)state;
    (void)user_data;
    atomic_fetch_add(&g_custom_destroy_count, 1);
}

static YAUDIO_GRAPH* make_swap_graph(YAUDIO_CONTEXT* audio) {
    YAUDIO_GRAPH_BUILDER* b = yaudio_graph_builder_create(audio);
    const u32 m = yaudio_graph_builder_add_bus(b, yaudio_bus_master(audio));
    const u32 c = yaudio_graph_builder_add_custom(b, "swap_node", custom_pass_process, 0, 1, 1);
    yaudio_graph_builder_set_custom_hooks(b, c, passthrough_custom_init, 0, passthrough_custom_destroy, 32);
    yaudio_graph_builder_connect(b, m, 0, c, 0);
    yaudio_graph_builder_set_output(b, c, 0);
    YAUDIO_GRAPH* g = yaudio_graph_compile(audio, b, 0);
    yaudio_graph_builder_destroy(b);
    return g;
}

static u8 graph_hot_swap_1000_blocks(void) {
    atomic_store(&g_custom_destroy_count, 0);
    YAUDIO_CONTEXT* audio = mono_ctx();
    expect_to_be_true(yaudio_voice_play(audio, &(YAUDIO_VOICE_DESC){.frequency = 440.0f, .gain = 0.8f}, 0));

    // Pre-compile 100 graphs before locking heap around rendering.
    YAUDIO_GRAPH* graphs[100];
    for (u32 i = 0; i < 100; ++i) {
        graphs[i] = make_swap_graph(audio);
        expect_to_be_true(graphs[i] != 0);
    }

    MEMORY_HEAP_STATS before, after;
    ymemory_heap_stats(&before);
    u32 swapped = 0;
    for (u32 block = 0; block < 1000; ++block) {
        if (block > 0 && block % 10 == 0 && swapped < 100) {
            expect_to_be_true(yaudio_graph_swap(audio, graphs[swapped++]));
            // Exercise rapid back-to-back swap on one block.
            if (block == 50 && swapped < 100) {
                expect_to_be_true(yaudio_graph_swap(audio, graphs[swapped++]));
            }
        }
        memory_system_lock(true);
        const b8 ok = yaudio_render_frames(audio, g_buf + block * YAUDIO_BLOCK_FRAMES, YAUDIO_BLOCK_FRAMES);
        memory_system_lock(false);
        expect_to_be_true(ok);
        yaudio_update(audio);
    }
    ymemory_heap_stats(&after);
    expect_should_be(before.total_allocations, after.total_allocations);
    expect_should_be(before.failed_count, after.failed_count);
    expect_should_be(100U, swapped);
    expect_to_be_true(graph_largest_step(g_buf, SWAP_TEST_FRAMES) < 0.07f);

    // Every previous swapped graph except the currently active one must have been destroyed on owner thread.
    expect_should_be(99U, atomic_load(&g_custom_destroy_count));

    // Queue one more swap and destroy without rendering: must NOT leak.
    YAUDIO_GRAPH* unrendered = make_swap_graph(audio);
    expect_to_be_true(unrendered != 0 && yaudio_graph_swap(audio, unrendered));
    yaudio_destroy(audio);
    expect_should_be(101U, atomic_load(&g_custom_destroy_count));
    expect_should_be(0ULL, ymemory_get_tag_usage(MEMORY_TAG_AUDIO));
    return true;
}

// 8. Two-thread concurrent hot-swap + bus/param/meter stress (TSan target).
typedef struct SWAP_MIX_THREAD {
    YAUDIO_CONTEXT* audio;
    _Atomic u32 should_end;
    _Atomic b8 all_finite_in_range;
} SWAP_MIX_THREAD;

static u32 swap_mix_thread_fn(void* data) {
    SWAP_MIX_THREAD* s = data;
    f32 block[128 * 2];
    while (!atomic_load(&s->should_end)) {
        yaudio_render_frames(s->audio, block, 128);
        for (u32 i = 0; i < 256; ++i) {
            if (!isfinite(block[i]) || block[i] < -1.0f || block[i] > 1.0f) {
                atomic_store(&s->all_finite_in_range, false);
            }
        }
    }
    return 0;
}

static u8 two_thread_graph_swap_stress(void) {
    YAUDIO_CONTEXT* audio = yaudio_create(&(YAUDIO_CONFIG){.sample_rate = RATE, .channel_count = 2});
    const YAUDIO_BUS_HANDLE music = yaudio_bus_find(audio, YAUDIO_BUS_MUSIC);
    const YAUDIO_BUS_HANDLE sfx = yaudio_bus_find(audio, YAUDIO_BUS_SFX);
    expect_to_be_true(yaudio_voice_play(audio, &(YAUDIO_VOICE_DESC){.frequency = 330.0f, .gain = 0.4f, .bus = music}, 0));
    expect_to_be_true(yaudio_voice_play(audio, &(YAUDIO_VOICE_DESC){.frequency = 550.0f, .gain = 0.3f, .bus = sfx}, 0));

    SWAP_MIX_THREAD state = {.audio = audio};
    atomic_init(&state.should_end, 0);
    atomic_init(&state.all_finite_in_range, true);
    YTHREAD thread = {0};
    expect_to_be_true(ythread_create(swap_mix_thread_fn, &state, false, &thread));

    for (u32 i = 0; i < 200; ++i) {
        YAUDIO_GRAPH* g = make_swap_graph(audio);
        if (g && !yaudio_graph_swap(audio, g)) yaudio_graph_destroy(g);
        yaudio_bus_gain_set(audio, music, (f32)(i % 10) * 0.1f);
        yaudio_bus_mute_set(audio, sfx, (i % 7) == 0);
        yaudio_bus_solo_set(audio, music, (i % 11) == 0);
        yaudio_graph_param_set(audio, 1, 0, 0.5f);
        YAUDIO_BUS_METER meter;
        yaudio_bus_meter(audio, music, &meter);
        yaudio_update(audio);
    }

    atomic_store(&state.should_end, 1);
    ythread_join(&thread);
    yaudio_update(audio);
    yaudio_destroy(audio);
    expect_to_be_true(atomic_load(&state.all_finite_in_range));
    expect_should_be(0ULL, ymemory_get_tag_usage(MEMORY_TAG_AUDIO));
    return true;
}

void yaudio_graph_register_tests(void) {
    test_manager_register_test(default_buses_and_routing, "Audio graph: default named buses, summing, and dynamic routing.");
    test_manager_register_test(custom_bus_hierarchy_and_destroy, "Audio graph: custom bus hierarchy and safe destroy.");
    test_manager_register_test(mute_and_solo_semantics, "Audio graph: mute and solo hierarchy without clicks.");
    test_manager_register_test(bus_meter_telemetry, "Audio graph: peak/RMS meters, clipping, and odd chunks.");
    test_manager_register_test(graph_compile_diagnostics, "Audio graph: Kahn compiler diagnostics and cycle rejection.");
    test_manager_register_test(custom_dsp_alignment_and_fanin, "Audio graph: custom DSP alignment, fan-in, params, and NaN safety.");
    test_manager_register_test(graph_hot_swap_1000_blocks, "Audio graph: 1,000-block live hot-swap, zero clicks, allocs, or leaks.");
    test_manager_register_test(two_thread_graph_swap_stress, "Audio graph: two-thread concurrent swap and bus stress.");
}
