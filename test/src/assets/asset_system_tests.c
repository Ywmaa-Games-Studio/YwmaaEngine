#include "asset_system_tests.h"
#include "../expect.h"
#include "../test_manager.h"

#include <assets/asset_registry.h>
#include <audio/audio_system.h>
#include <audio/yaudio_clip.h>
#include <core/console.h>
#include <core/event.h>
#include <core/ymemory.h>
#include <io/file_watch.h>
#include <io/filesystem.h>
#include <io/vfs.h>
#include <platform/platform.h>
#include <stdio.h>
#include <string.h>
#include <systems/asset_system.h>
#include <systems/job_system.h>
#include <systems/model_system.h>
#include <systems/resource_system.h>

#define TEST_FOLDER ".zig-cache/asset_system_test"

// What a test starts and stops.
static void* job_state;
static void* event_state;
static void* resource_state;
static void* asset_state;

static void* system_start(b8 (*init)(u64*, void*, void*), void* config) {
    u64 size = 0;
    init(&size, 0, config);
    void* state = yallocate_aligned(size ? size : 1, 64, MEMORY_TAG_ENGINE);
    yzero_memory(state, size);
    if (init(&size, state, config)) return state;
    yfree(state);
    return 0;
}

static void remove_entry(const char* name, b8 is_folder, void* user) {
    char path[VFS_PATH_MAX];
    snprintf(path, sizeof(path), "%s/%s", (const char*)user, name);
    if (is_folder) {
        filesystem_list(path, remove_entry, path);
    } else {
        filesystem_remove(path);
    }
}

static b8 write_file(const char* path, const char* text) {
    return filesystem_create_parent_folders(path) && filesystem_write_file(path, text, strlen(text));
}

#define ID_A "11111111-2222-4333-8444-555555555555"
#define ID_B "11111111-2222-4333-8444-666666666666"
static const char* const import_a = "!version = 1\nid = \"" ID_A "\"\n";
static const char* const import_b = "!version = 1\nid = \"" ID_B "\"\n";

static b8 systems_start(void) {
    filesystem_list(TEST_FOLDER, remove_entry, TEST_FOLDER);
    if (!write_file(TEST_FOLDER "/textures/a.png", "one") || !write_file(TEST_FOLDER "/textures/a.png.import", import_a)) return false;
    if (!write_file(TEST_FOLDER "/textures/b.png", "two") || !write_file(TEST_FOLDER "/textures/b.png.import", import_b)) return false;
    if (!write_file(TEST_FOLDER "/textures/plain.png", "three")) return false;
    if (!vfs_mount("cache", TEST_FOLDER "/cache", false)) return false;
    event_state = system_start(event_system_init, 0);
    resource_state = system_start(resource_system_init, &(RESOURCE_SYSTEM_CONFIG){.max_loader_count = 16, .asset_base_path = TEST_FOLDER});
    job_state = system_start(job_system_init, &(JOB_SYSTEM_CONFIG){.frame_worker_count = 1, .io_worker_count = 2});
    asset_state = system_start(asset_system_init, 0);
    return event_state && resource_state && job_state && asset_state;
}

static void systems_stop(void) {
    job_system_drain();
    asset_system_shutdown(asset_state);
    job_system_shutdown(job_state);
    resource_system_shutdown(resource_state);
    event_system_shutdown(event_state);
    file_watch_stop();
    vfs_unmount("cache");
    yfree(asset_state);
    yfree(job_state);
    yfree(resource_state);
    yfree(event_state);
}

//START A kind of asset: a text
typedef struct WORD_DATA {
    char* text;
} WORD_DATA;

static u32 loaded_count, finished_count, destroyed_count, discarded_count;
static E_ASSET_USABLE usable_result;
static u32 word_kind;

static b8 word_load(ASSET_LOAD* load) {
    __atomic_add_fetch(&loaded_count, 1, __ATOMIC_RELAXED);
    asset_load_source_add(load, load->name);
    u64 size = 0;
    char* text = filesystem_exists(load->name) ? filesystem_read_file(load->name, &size) : 0;
    if (!text) return false;
    *(u32*)load->preview = (u32)size;
    asset_load_preview_show(load);
    ((WORD_DATA*)load->data)->text = text;
    return strcmp(text, "bad") != 0;
}

static void* word_finish(ASSET_LOAD* load, void* old) {
    (void)old;
    ++finished_count;
    WORD_DATA* data = load->data;
    void* value = data->text;
    data->text = 0;
    return value;
}

static void word_discard(void* data) {
    ++discarded_count;
    if (((WORD_DATA*)data)->text) yfree(((WORD_DATA*)data)->text);
}

static void word_destroy(void* value) {
    ++destroyed_count;
    yfree(value);
}

static E_ASSET_USABLE word_usable(void* value) {
    (void)value;
    return usable_result;
}

static void word_kind_add(void) {
    static const char* const extensions[] = {".png", ".jpg", 0};
    loaded_count = finished_count = destroyed_count = discarded_count = 0;
    usable_result = ASSET_USABLE_YES;
    word_kind = asset_system_kind_add(&(ASSET_KIND){.name = "word", .folder = "textures", .extensions = extensions, .data_size = sizeof(WORD_DATA),
        .preview_size = sizeof(u32), .uses_gpu = true, .load = word_load, .finish = word_finish, .usable = word_usable, .discard = word_discard, .destroy = word_destroy});
}

static b8 word_is(ASSET_HANDLE handle, const char* text) {
    const char* value = asset_system_value_get(handle, word_kind);
    return text ? value && strcmp(value, text) == 0 : !value;
}
//END A kind of asset: a text

static b8 find_and_count(void) {
    word_kind_add();
    ASSET_ID id;
    asset_id_from_string(ID_A, &id);
    // All ways lead to the same.
    const ASSET_HANDLE a = asset_system_acquire(word_kind, "a");
    expect_to_be_true(asset_handle_is_set(a) && word_is(a, 0) && asset_system_state_get(a) == ASSET_STATE_LOADING);
    const char* const names[] = {"a", "res://textures/a.png", "res://textures/a", "asset://" ID_A, "cooked://" ID_A ".pc.y_texture"};
    for (u32 i = 0; i < 5; ++i) expect_to_be_true(asset_handle_equal(a, asset_system_acquire(word_kind, names[i])));
    expect_to_be_true(asset_handle_equal(a, asset_system_acquire_id(word_kind, id)));
    asset_system_wait(a);
    expect_to_be_true(word_is(a, "one") && asset_system_state_get(a) == ASSET_STATE_READY && loaded_count == 1);
    expect_to_be_true(*(const u32*)asset_system_preview_get(a) == 3);
    expect_to_be_true(!asset_system_value_get(a, word_kind + 1));
    ASSET_USE use;
    expect_to_be_true(asset_system_place_get(a.index, &use) && use.reference_count == 7 && asset_id_equal(use.id, id) && strcmp(use.path, "res://textures/a.png") == 0);

    // Without an ID of its own.
    const ASSET_HANDLE plain = asset_system_acquire(word_kind, "plain");
    expect_to_be_true(asset_handle_equal(plain, asset_system_acquire(word_kind, "res://textures/plain.png")));
    asset_system_wait(plain);
    expect_to_be_true(word_is(plain, "three"));

    // Released and taken again before the next update: nothing is loaded.
    for (u32 i = 0; i < 7; ++i) asset_system_release(a);
    expect_to_be_true(asset_handle_equal(a, asset_system_acquire(word_kind, "a")));
    asset_system_update();
    expect_to_be_true(word_is(a, "one") && loaded_count == 2);
    // Now it goes, and its place is used by another one. The old handle doesn't lead there.
    asset_system_release(a);
    asset_system_update();
    expect_to_be_true(word_is(a, 0) && asset_system_state_get(a) == ASSET_STATE_NONE && destroyed_count == 1);
    expect_to_be_true(!asset_system_reference_add(a));
    const ASSET_HANDLE b = asset_system_acquire(word_kind, "b");
    expect_to_be_true(b.index == a.index && b.generation != a.generation);
    asset_system_wait(b);
    asset_system_release(a);  // Only a warning.
    asset_system_update();
    expect_to_be_true(word_is(b, "two") && word_is(a, 0));
    asset_system_release((ASSET_HANDLE){0});

    // Gone while it is being loaded.
    const ASSET_HANDLE again = asset_system_acquire(word_kind, "a");
    asset_system_release(again);
    asset_system_update();
    job_system_drain();
    expect_to_be_true(word_is(again, 0) && finished_count + 1 == loaded_count && discarded_count == loaded_count);

    // Something that isn't there.
    const ASSET_HANDLE none = asset_system_acquire(word_kind, "none");
    asset_system_wait(none);
    expect_to_be_true(asset_system_state_get(none) == ASSET_STATE_FAILED && word_is(none, 0));
    return true;
}

static b8 check_no_allocations(void) {
    word_kind_add();
    const ASSET_HANDLE a = asset_system_acquire(word_kind, "a");
    asset_system_wait(a);
    asset_system_update();
    MEMORY_HEAP_STATS before, after;
    ymemory_heap_stats(&before);
    for (u32 i = 0; i < 100; ++i) {
        asset_system_acquire(word_kind, "a");
        asset_system_release(a);
        expect_to_be_true(word_is(a, "one"));
        asset_system_update();
    }
    ymemory_heap_stats(&after);
    expect_to_be_true(before.total_allocations == after.total_allocations);
    return true;
}

static b8 renderer_restart(void) {
    word_kind_add();
    const ASSET_HANDLE a = asset_system_acquire(word_kind, "a");
    asset_system_wait(a);
    asset_system_gpu_release();
    expect_to_be_true(word_is(a, 0) && asset_system_state_get(a) == ASSET_STATE_LOADING && destroyed_count == 1);
    asset_system_gpu_restore();
    asset_system_wait(a);
    expect_to_be_true(word_is(a, "one") && loaded_count == 2);
    return true;
}

// Until something happens, or it can be said that nothing does.
static b8 changes_wait(u64 revision, f64 seconds) {
    const f64 end = platform_get_absolute_time() + seconds;
    while (platform_get_absolute_time() < end) {
        file_watch_update();
        job_system_update(0, 0);
        asset_system_update();
        if (asset_system_revision_get() != revision) {
            job_system_drain();
            return true;
        }
        platform_sleep(10);
    }
    return false;
}

static b8 changed_files(void) {
    word_kind_add();
    const ASSET_HANDLE a = asset_system_acquire(word_kind, "a");
    const ASSET_HANDLE b = asset_system_acquire(word_kind, "b");
    const ASSET_HANDLE late = asset_system_acquire(word_kind, "late");
    asset_system_wait(a);
    asset_system_update();
    u64 revision = asset_system_revision_get();
    expect_to_be_true(write_file("res://textures/a.png", "changed"));
    expect_to_be_true(changes_wait(revision, 5.0) && word_is(a, "changed") && word_is(b, "two") && destroyed_count == 1);

    // One that can't be loaded leaves the old one.
    revision = asset_system_revision_get();
    expect_to_be_true(write_file("res://textures/a.png", "bad"));
    expect_to_be_true(changes_wait(revision, 5.0));
    while (asset_system_revision_get() < revision + 1) asset_system_update();
    expect_to_be_true(word_is(a, "changed") && asset_system_state_get(a) == ASSET_STATE_READY);

    // One that needs time takes the place later.
    asset_system_update();
    usable_result = ASSET_USABLE_LATER;
    asset_system_reload(b);
    expect_to_be_true(write_file("res://textures/b.png", "later"));
    job_system_drain();
    asset_system_reload(b);
    job_system_drain();
    asset_system_update();
    expect_to_be_true(word_is(b, "two"));
    usable_result = ASSET_USABLE_YES;
    asset_system_update();
    expect_to_be_true(word_is(b, "later"));

    // A file that is moved with its .import is found by its ID, and by its old name for as long as it is loaded.
    expect_to_be_true(changes_wait(asset_system_revision_get(), 1.0) || true);
    revision = asset_system_revision_get();
    expect_to_be_true(filesystem_create_parent_folders("res://moved/new name.png"));
    expect_to_be_true(filesystem_rename("res://textures/b.png", "res://moved/new name.png"));
    expect_to_be_true(filesystem_rename("res://textures/b.png.import", "res://moved/new name.png.import"));
    expect_to_be_true(changes_wait(revision, 5.0) && word_is(b, "later"));
    ASSET_USE use;
    expect_to_be_true(asset_system_place_get(b.index, &use) && strcmp(use.path, "res://moved/new name.png") == 0);
    revision = asset_system_revision_get();
    expect_to_be_true(write_file("res://moved/new name.png", "there"));
    expect_to_be_true(changes_wait(revision, 5.0) && word_is(b, "there"));

    // One that is there only now.
    expect_to_be_true(asset_system_state_get(late) == ASSET_STATE_FAILED);
    revision = asset_system_revision_get();
    expect_to_be_true(write_file("res://textures/late.png", "at last"));
    asset_registry_scan(resource_system_registry(), false, 0);
    expect_to_be_true(changes_wait(revision, 5.0) && word_is(late, "at last"));

    // One that is gone stays loaded.
    expect_to_be_true(changes_wait(asset_system_revision_get(), 0.6) || true);
    expect_to_be_true(filesystem_remove("res://moved/new name.png"));
    changes_wait(asset_system_revision_get(), 1.0);
    expect_to_be_true(word_is(b, "there") && asset_system_state_get(b) == ASSET_STATE_READY);
    return true;
}

//START The engine's kinds, without a renderer
// Two triangles from 0 to `size`.
static b8 model_write(const char* path, f32 size) {
    char text[512];
    snprintf(text, sizeof(text), "v 0 0 0\nv %f 0 0\nv %f %f 0\nv 0 %f 0\nvn 0 0 1\nvt 0 0\no Square\nf 1/1/1 2/1/1 3/1/1\nf 1/1/1 3/1/1 4/1/1\n", size, size, size, size);
    return write_file(path, text);
}

static b8 model_is(MODEL_HANDLE handle, f32 size) {
    const MODEL* model = model_get(handle);
    Extents3D box;
    return model && model->part_count == 1 && !model->parts[0].geometry && model->box.max.x == size && model->box.max.y == size && model->box.min.x == 0.0f &&
           model_box_get(handle, &box) && box.max.x == size;
}

static b8 models(void) {
    model_system_init();
    expect_to_be_true(model_write("res://models/square.obj", 2.0f));
    const MODEL_HANDLE a = model_acquire("square");
    const MODEL_HANDLE b = model_acquire("res://models/square.obj");
    Extents3D box;
    expect_to_be_true(asset_handle_equal(a.asset, b.asset) && !model_get(a) && !model_box_get(a, &box));
    asset_system_wait(a.asset);
    expect_to_be_true(model_is(a, 2.0f) && model_get(a) == model_get(b));
    const MODEL_HANDLE cube = model_acquire(MODEL_BOX_NAME);
    asset_system_wait(cube.asset);
    expect_to_be_true(model_get(cube) && model_get(cube)->part_count == 1);
#if !defined(YASSETS_COOKED_ONLY)
    asset_system_update();
    const u64 number = model_get(a)->number;
    u64 revision = asset_system_revision_get();
    expect_to_be_true(model_write("res://models/square.obj", 3.0f));
    expect_to_be_true(changes_wait(revision, 5.0) && model_is(b, 3.0f) && model_get(b)->number != number);
    // Half written.
    revision = asset_system_revision_get();
    expect_to_be_true(write_file("res://models/square.obj", "v 0 0"));
    expect_to_be_true(changes_wait(revision, 5.0) && model_is(b, 3.0f));
#endif
    model_release(a);
    asset_system_update();
    expect_to_be_true(model_get(b) != 0);
    model_release(b);
    asset_system_update();
    expect_to_be_true(!model_get(b));
    return true;
}

#if defined(YAUDIO_MINIAUDIO)
static b8 sound_write(const char* path, u32 frame_count) {
    struct {
        u32 header[11];
        i16 samples[1000];
    } wav = {{0x46464952, 36 + frame_count * 2, 0x45564157, 0x20746D66, 16, 0x00010001, 48000, 96000, 0x00100002, 0x61746164, frame_count * 2}, {0}};
    for (u32 i = 0; i < frame_count; ++i) wav.samples[i] = 5000;
    return filesystem_create_parent_folders(path) && filesystem_write_file(path, &wav, sizeof(wav.header) + frame_count * 2);
}

static b8 sound_is(SOUND_HANDLE handle, u32 frame_count) {
    YAUDIO_CLIP_INFO info;
    return yaudio_clip_info(audio_system_context(), sound_clip_get(handle), &info) && info.frame_count == frame_count;
}

static b8 sounds_check(void) {
    expect_to_be_true(sound_write("res://sounds/door.wav", 500));
    const SOUND_HANDLE door = sound_acquire("door");
    const YAUDIO_CLIP_HANDLE clip = sound_clip_get(door);
    // Started before it is there, on a context without a device.
    YAUDIO_VOICE_HANDLE voice;
    expect_to_be_true(yaudio_voice_play(audio_system_context(), &(YAUDIO_VOICE_DESC){.source = YAUDIO_SOURCE_CLIP, .clip = clip, .gain = 1.0f}, &voice));
    asset_system_wait(door.asset);
    audio_system_update(false);
    expect_to_be_true(sound_is(door, 500) && yaudio_voice_is_active(audio_system_context(), voice));
    const SOUND_HANDLE none = sound_acquire("none");
    asset_system_wait(none.asset);
    expect_to_be_true(asset_system_state_get(none.asset) == ASSET_STATE_FAILED && yaudio_clip_state(audio_system_context(), sound_clip_get(none)) == YAUDIO_CLIP_FAILED);
#if !defined(YASSETS_COOKED_ONLY)
    asset_system_update();
    const u64 revision = asset_system_revision_get();
    expect_to_be_true(sound_write("res://sounds/door.wav", 800));
    expect_to_be_true(changes_wait(revision, 5.0) && sound_is(door, 800));
    const YAUDIO_CLIP_HANDLE after = sound_clip_get(door);
    expect_to_be_true(after.index == clip.index && after.generation == clip.generation && yaudio_voice_is_active(audio_system_context(), voice));
#endif
    sound_release(door);
    asset_system_update();
    expect_to_be_true(!sound_clip_get(door).generation);
    return true;
}

static b8 sounds(void) {
    void* console = system_start(console_init, 0);
    void* audio = system_start(audio_system_init, 0);
    const b8 ok = audio && sounds_check();
    job_system_drain();
    asset_system_shutdown(asset_state);
    audio_system_shutdown(audio);
    console_shutdown(console);
    yfree(audio);
    yfree(console);
    return ok;
}
#endif
//END The engine's kinds, without a renderer

static u8 run(b8 (*test)(void)) {
    const YMEMORY_CHECKPOINT checkpoint = ymemory_checkpoint_begin();
    b8 ok = systems_start() && test();
    systems_stop();
    if (!ymemory_checkpoint_end(&checkpoint, "asset system")) ok = false;
    return ok;
}

static u8 assets_are_found_and_counted(void) { return run(find_and_count); }
static u8 assets_need_no_memory_once_loaded(void) { return run(check_no_allocations); }
static u8 assets_come_back_with_the_renderer(void) { return run(renderer_restart); }
static u8 assets_change_with_their_files(void) { return run(changed_files); }
static u8 models_need_no_renderer(void) { return run(models); }
#if defined(YAUDIO_MINIAUDIO)
static u8 sounds_keep_their_clip(void) { return run(sounds); }
#endif

void asset_system_register_tests(void) {
    test_manager_register_test(assets_are_found_and_counted, "Assets are loaded once under all their names, and handles of gone ones lead nowhere");
    test_manager_register_test(assets_need_no_memory_once_loaded, "Loaded assets need no allocations");
    test_manager_register_test(assets_come_back_with_the_renderer, "Assets come back when the renderer starts again");
    test_manager_register_test(models_need_no_renderer, "A model is loaded once, without a renderer, and again when its file changes");
#if defined(YAUDIO_MINIAUDIO)  // Without it, sound files are not read.
    test_manager_register_test(sounds_keep_their_clip, "A sound can be played before it is loaded, and keeps its clip when its file changes");
#endif
#if !defined(YASSETS_COOKED_ONLY)
    test_manager_register_test(assets_change_with_their_files, "Assets are loaded again when their files change or move, and broken ones leave the old");
#endif
}
