#include "scene_animation.h"

#include "assets/asset_types.h"
#include "core/logger.h"
#include "core/ymemory.h"
#include "math/ymath.h"
#include "scene_audio.h"
#include "scene_sync.h"
#include "systems/asset_system.h"
#include "systems/model_system.h"
#include "yworld_internal.h"

#include <math.h>
#include <string.h>

// An entity with an Animator, or for which something was asked before its first update.
typedef struct ANIMATED {
    ENTITY_HANDLE entity;
    ASSET_ID mesh;
    MODEL_HANDLE model;
    u64 model_number;   // MODEL.number of what the rest is for. 0: it isn't loaded, or has no joints.
    SKELETON skeleton;  // The model's, or with `own_clips` in front of its clips.
    ANIMATION_CLIP* all_clips;  // The list with both. The clips in it belong to others.
    u32 all_clips_capacity;
    const ANIMATION_CLIP* own_clips;
    u32 own_clip_count;

    ANIMATION_PLAYER player;
    yname clip, previous_clip;  // Those of the player, as the numbers can change.
    b8 has_begun;               // plays_at_start was looked at.
    b8 follows_component;       // It loops as the component says.
    b8 is_paused;
    b8 has_ended;
    // What plays once the model is there.
    b8 is_waiting;
    yname waiting_clip;  // YNAME_NONE: the first
    b8 waiting_loops;
    b8 has_waiting_time;
    f32 waiting_time;
    yname missing_clip;  // The log told about it.

    // One element per joint, all in one block that begins with `pose`.
    JOINT_POSE* pose;
    JOINT_POSE* fade_pose;  // What an interrupted fade had come to.
    Matrice4* joints;
    Matrice4* skin;
    b8 fades_from_pose;
    b8 is_pose_right;
    PFN_SCENE_ANIMATION_POSE callback;
    void* callback_data;
} ANIMATED;

struct SCENE_ANIMATION {
    SCENE_TREE* tree;
    struct RENDER_SCENE* render_scene;
    struct SCENE_AUDIO* audio;
    b8 ignores_plays_at_start;

    ANIMATED* items;
    ANIMATION_BATCH_ITEM* batch;  // As much room as `items`.
    u32* batch_items;
    u32 count, capacity;
    u32* places;  // By the entity's index: where it is in `items`, plus 1. Can be wrong, so look at the entity there.
    u32 place_capacity;
    SCENE_ANIMATION_EVENT* events;
    u32 event_count, event_capacity;
};

//START Creating and destroying

SCENE_ANIMATION* scene_animation_create(const SCENE_ANIMATION_CONFIG* config) {
    if (config->tree->animation) {
        PRINT_ERROR("scene_animation_create: the tree has one already.");
        return 0;
    }
    SCENE_ANIMATION* animation = yallocate(sizeof(SCENE_ANIMATION), MEMORY_TAG_SCENE);
    if (!animation) return 0;
    *animation = (SCENE_ANIMATION){.tree = config->tree, .render_scene = config->render_scene, .audio = config->audio, .ignores_plays_at_start = config->ignores_plays_at_start};
    config->tree->animation = animation;
    return animation;
}

static void model_drop(SCENE_ANIMATION* animation, ANIMATED* item) {
    if (animation->render_scene) {
        const RENDER_INSTANCE_HANDLE instance = scene_tree_render_instance_get(animation->tree, item->entity);
        if (render_instance_handle_is_valid(instance)) render_scene_instance_skin_set(animation->render_scene, instance, 0, 0);
    }
    if (item->pose) yfree(item->pose);
    item->pose = item->fade_pose = 0;
    item->joints = item->skin = 0;
    item->skeleton = (SKELETON){0};
    item->model_number = 0;
    item->is_pose_right = item->fades_from_pose = false;
}

static void item_free(SCENE_ANIMATION* animation, ANIMATED* item) {
    model_drop(animation, item);
    model_release(item->model);
    if (item->all_clips) yfree(item->all_clips);
}

static void item_remove(SCENE_ANIMATION* animation, u32 index) {
    item_free(animation, &animation->items[index]);
    animation->items[index] = animation->items[--animation->count];
    if (index < animation->count) animation->places[animation->items[index].entity.index] = index + 1;
}

void scene_animation_destroy(SCENE_ANIMATION* animation) {
    if (!animation) return;
    for (u32 i = 0; i < animation->count; ++i) item_free(animation, &animation->items[i]);
    animation->tree->animation = 0;
    yfree(animation->items);
    yfree(animation->batch);
    yfree(animation->batch_items);
    yfree(animation->places);
    yfree(animation->events);
    yfree(animation);
}

// More room, or false with everything as it was.
static b8 grow(void** list, u32 count, u32 capacity, u64 size) {
    void* more = yallocate_aligned(capacity * size, 16, MEMORY_TAG_SCENE);
    if (!more) return false;
    if (count) ycopy_memory(more, *list, count * size);
    yfree(*list);
    *list = more;
    return true;
}

//END Creating and destroying

//START Finding

static ANIMATED* item_find(const SCENE_ANIMATION* animation, ENTITY_HANDLE entity) {
    if (!animation || entity.index >= animation->place_capacity) return 0;
    const u32 place = animation->places[entity.index];
    if (!place || place > animation->count) return 0;
    ANIMATED* item = &animation->items[place - 1];
    return entity_handle_equals(item->entity, entity) ? item : 0;
}

static ANIMATED* item_ensure(SCENE_ANIMATION* animation, ENTITY_HANDLE entity) {
    ANIMATED* item = item_find(animation, entity);
    if (item) return item;
    if (entity.index >= animation->place_capacity) {
        const u32 capacity = YMAX(YMAX(animation->place_capacity * 2, 64U), entity.index + 1);
        if (!grow((void**)&animation->places, animation->place_capacity, capacity, sizeof(u32))) return 0;
        yzero_memory(animation->places + animation->place_capacity, (capacity - animation->place_capacity) * sizeof(u32));
        animation->place_capacity = capacity;
    }
    if (animation->count == animation->capacity) {
        const u32 capacity = animation->capacity ? animation->capacity * 2 : 16;
        if (!grow((void**)&animation->batch, 0, capacity, sizeof(ANIMATION_BATCH_ITEM)) || !grow((void**)&animation->batch_items, 0, capacity, sizeof(u32)) ||
            !grow((void**)&animation->items, animation->count, capacity, sizeof(ANIMATED))) return 0;
        animation->capacity = capacity;
    }
    item = &animation->items[animation->count++];
    *item = (ANIMATED){.entity = entity};
    animation_player_init(&item->player);
    animation->places[entity.index] = animation->count;
    return item;
}

static yname clip_name(const ANIMATED* item, i32 clip) {
    return clip >= 0 ? yname_create(item->skeleton.clips[clip].name) : YNAME_NONE;
}

static i32 clip_find(const ANIMATED* item, yname name) {
    return name == YNAME_NONE ? -1 : animation_clip_find(&item->skeleton, yname_string(name));
}

// The clips' numbers after there were others, or more of them.
static void clips_match(ANIMATED* item) {
    ANIMATION_PLAYER* player = &item->player;
    const i32 clip = clip_find(item, item->clip);
    if (clip < 0 && item->clip != YNAME_NONE) item->clip = YNAME_NONE;
    if (clip >= 0) player->current.time = YMIN(player->current.time, item->skeleton.clips[clip].duration);
    player->current.clip = clip;
    player->previous.clip = clip_find(item, item->previous_clip);
    item->is_pose_right = false;
}

// Own clips are looked at again each time, as they may have been changed.
static void clips_update(ANIMATED* item, const SKELETON* model) {
    if (!item->own_clip_count) {
        item->skeleton = *model;
        return;
    }
    const u32 count = item->own_clip_count + model->clip_count;
    if (count > item->all_clips_capacity) {
        if (!grow((void**)&item->all_clips, 0, count, sizeof(ANIMATION_CLIP))) return;
        item->all_clips_capacity = count;
    }
    memcpy(item->all_clips, item->own_clips, sizeof(ANIMATION_CLIP) * item->own_clip_count);
    if (model->clip_count) memcpy(item->all_clips + item->own_clip_count, model->clips, sizeof(ANIMATION_CLIP) * model->clip_count);
    item->skeleton = *model;
    item->skeleton.clips = item->all_clips;
    item->skeleton.clip_count = count;
}

// Brings the item to the model that its entity shows now. False if that isn't loaded, or has no joints.
static b8 model_update(SCENE_ANIMATION* animation, ANIMATED* item) {
    const SCENE_TREE* tree = animation->tree;
    const MESH_INSTANCE_COMP* mesh = yworld_get(tree->world, item->entity, tree->mesh_instance);
    const ASSET_ID wanted = mesh && !asset_id_equal(mesh->mesh, SCENE_BOX_MESH) ? mesh->mesh : ASSET_ID_NONE;
    if (!asset_id_equal(wanted, item->mesh)) {
        model_drop(animation, item);
        const MODEL_HANDLE old = item->model;
        char name[256];
        item->mesh = wanted;
        item->model = (MODEL_HANDLE){0};
        if (asset_id_is_valid(wanted) && scene_sync_asset_name_get(wanted, ASSET_TYPE_MODEL, "Animator", "mesh", "models", name)) item->model = model_acquire(name);
        model_release(old);
    }
    const MODEL* model = model_get(item->model);
    if (!model || !model->skeleton) {
        if (item->model_number) model_drop(animation, item);
        return false;
    }
    if (model->number == item->model_number) {
        if (item->own_clip_count) clips_update(item, model->skeleton);
        return true;
    }
    model_drop(animation, item);
    const u32 count = model->skeleton->joint_count;
    const u64 pose_size = (sizeof(JOINT_POSE) * count + 15U) & ~15ULL;
    u8* block = yallocate_aligned(pose_size * 2 + sizeof(Matrice4) * 2 * (u64)count, 16, MEMORY_TAG_SCENE);
    if (!block) return false;
    item->pose = (JOINT_POSE*)block;
    item->fade_pose = (JOINT_POSE*)(block + pose_size);
    item->joints = (Matrice4*)(block + pose_size * 2);
    item->skin = item->joints + count;
    item->model_number = model->number;
    clips_update(item, model->skeleton);
    clips_match(item);
    return true;
}

// The item of an entity for asking, up to date. 0 if there is none.
static ANIMATED* item_get(const SCENE_ANIMATION* animation, ENTITY_HANDLE entity, b8* out_has_model) {
    ANIMATED* item = item_find(animation, entity);
    *out_has_model = item && model_update((SCENE_ANIMATION*)animation, item);
    return item;
}

// For telling it to do something, which works before its first update too. 0 if it has no Animator.
static ANIMATED* item_use(SCENE_ANIMATION* animation, ENTITY_HANDLE entity, b8* out_has_model) {
    *out_has_model = false;
    if (!animation || !yworld_get(animation->tree->world, entity, animation->tree->animator)) return 0;
    ANIMATED* item = item_ensure(animation, entity);
    *out_has_model = item && model_update(animation, item);
    return item;
}

//END Finding

//START Poses

static ANIMATION_BATCH_ITEM batch_item_get(ANIMATED* item) {
    return (ANIMATION_BATCH_ITEM){
        .skeleton = &item->skeleton, .player = &item->player, .out_joint_matrices = item->joints, .out_skin_matrices = item->skin, .out_pose = item->pose,
        .fade_from = item->fades_from_pose ? item->fade_pose : 0, .force_evaluate = true};
}

// After the clips.
static void pose_finish(SCENE_ANIMATION* animation, ANIMATED* item) {
    if (item->callback) {
        item->callback(animation, item->entity, &item->skeleton, item->pose, item->callback_data);
        animation_pose_matrices(&item->skeleton, item->pose, item->joints, item->skin);
    }
    item->is_pose_right = true;
}

static void pose_ensure(SCENE_ANIMATION* animation, ANIMATED* item) {
    if (item->is_pose_right) return;
    ANIMATION_BATCH_ITEM one = batch_item_get(item);
    animation_batch_evaluate(&one, 1, 0.0f, 0, 0);
    pose_finish(animation, item);
}

//END Poses

//START Playing

static b8 is_fading(const ANIMATED* item) {
    return item->player.fade_time < item->player.fade_duration;
}

static void clip_start(ANIMATED* item, i32 clip, b8 is_looping, f32 fade_seconds, f32 speed) {
    ANIMATION_PLAYER* player = &item->player;
    if (!(fade_seconds > 0.0f) || !isfinite(fade_seconds)) fade_seconds = 0.0f;
    if (fade_seconds > 0.0f && is_fading(item)) {
        // The player knows only two clips. So it goes on from what is seen now, without a jump.
        ANIMATION_BATCH_ITEM one = batch_item_get(item);
        animation_batch_evaluate(&one, 1, 0.0f, 0, 0);
        memcpy(item->fade_pose, item->pose, sizeof(JOINT_POSE) * item->skeleton.joint_count);
        item->fades_from_pose = true;
    } else {
        item->fades_from_pose = false;
    }
    animation_player_play(player, &item->skeleton, clip, is_looping, fade_seconds);
    if (clip >= 0 && speed < 0.0f) player->current.time = item->skeleton.clips[clip].duration;
    item->previous_clip = item->clip;
    item->clip = clip_name(item, clip);
    item->is_waiting = item->has_ended = item->is_paused = item->is_pose_right = false;
}

static f32 speed_get(const ANIMATOR_COMP* animator) {
    return isfinite(animator->speed) ? animator->speed : 0.0f;
}

// `name`: YNAME_NONE for the first. False if there is none.
static b8 clip_play(ANIMATED* item, const ANIMATOR_COMP* animator, yname name, b8 is_looping, f32 fade_seconds) {
    const i32 clip = name != YNAME_NONE ? clip_find(item, name) : item->skeleton.clip_count ? 0 : -1;
    if (clip < 0) {
        if (item->missing_clip != name) {
            char id[UUID_TEXT_SIZE];
            asset_id_to_string(item->mesh, id);
            PRINT_WARNING("Animator: the model %s has no animation '%s'. It has %u others.", id, yname_string(name), item->skeleton.clip_count);
            item->missing_clip = name;
        }
        return false;
    }
    if (is_looping && clip == item->player.current.clip && item->player.current.loop && !item->has_ended) {
        item->is_waiting = false;
        return true;
    }
    clip_start(item, clip, is_looping, fade_seconds, speed_get(animator));
    return true;
}

b8 scene_animation_play(SCENE_ANIMATION* animation, ENTITY_HANDLE entity, const char* clip, b8 is_looping, f32 fade_seconds) {
    b8 has_model;
    ANIMATED* item = item_use(animation, entity, &has_model);
    if (!item) return false;
    const ANIMATOR_COMP* animator = yworld_get(animation->tree->world, entity, animation->tree->animator);
    const yname name = clip && clip[0] ? yname_create(clip) : animator->clip;
    if (has_model) {
        if (!clip_play(item, animator, name, is_looping, fade_seconds)) return false;
    } else {
        if (!asset_handle_is_set(item->model.asset) || model_get(item->model) || asset_system_state_get(item->model.asset) == ASSET_STATE_FAILED) return false;
        if (item->is_waiting && item->waiting_clip == name && item->waiting_loops && is_looping) return true;
        item->is_waiting = true;
        item->waiting_clip = name;
        item->waiting_loops = is_looping;
        item->has_waiting_time = item->is_paused = item->has_ended = false;
    }
    item->has_begun = true;
    item->follows_component = false;
    return true;
}

b8 scene_animation_stop(SCENE_ANIMATION* animation, ENTITY_HANDLE entity, f32 fade_seconds) {
    b8 has_model;
    ANIMATED* item = item_use(animation, entity, &has_model);
    if (!item) return false;
    const b8 has_any = item->is_waiting || item->clip != YNAME_NONE;
    item->has_begun = true;
    item->is_waiting = false;
    if (has_model && item->clip != YNAME_NONE) clip_start(item, -1, false, fade_seconds, 0.0f);
    item->clip = YNAME_NONE;
    item->has_ended = false;
    return has_any;
}

void scene_animation_pause(SCENE_ANIMATION* animation, ENTITY_HANDLE entity, b8 is_paused) {
    if (!animation) return;
    if (entity_handle_is_valid(entity)) {
        ANIMATED* item = item_find(animation, entity);
        if (item) item->is_paused = is_paused;
        return;
    }
    for (u32 i = 0; i < animation->count; ++i) animation->items[i].is_paused = is_paused;
}

b8 scene_animation_time_set(SCENE_ANIMATION* animation, ENTITY_HANDLE entity, f32 seconds) {
    b8 has_model;
    ANIMATED* item = item_get(animation, entity, &has_model);
    if (!item || !isfinite(seconds)) return false;
    if (item->is_waiting) {
        item->has_waiting_time = true;
        item->waiting_time = seconds;
        return true;
    }
    const i32 clip = item->player.current.clip;
    if (!has_model || clip < 0) return false;
    item->player.current.time = YCLAMP(seconds, 0.0f, item->skeleton.clips[clip].duration);
    item->has_ended = item->is_pose_right = false;
    return true;
}

b8 scene_animation_state_get(const SCENE_ANIMATION* animation, ENTITY_HANDLE entity, SCENE_ANIMATION_STATE* out_state) {
    b8 has_model;
    *out_state = (SCENE_ANIMATION_STATE){.clip = YNAME_NONE, .fade = 1.0f};
    const ANIMATED* item = item_get(animation, entity, &has_model);
    if (!item) return false;
    const ANIMATION_PLAYER* player = &item->player;
    out_state->is_paused = item->is_paused;
    out_state->has_ended = item->has_ended;
    out_state->is_loading = item->is_waiting;
    if (item->is_waiting) {
        out_state->clip = item->waiting_clip;
        out_state->time = item->has_waiting_time ? item->waiting_time : 0.0f;
        out_state->is_looping = item->waiting_loops;
        return true;
    }
    out_state->clip = item->clip;
    if (is_fading(item)) out_state->fade = player->fade_time / player->fade_duration;
    if (!has_model || player->current.clip < 0) return true;
    out_state->time = player->current.time;
    out_state->duration = item->skeleton.clips[player->current.clip].duration;
    out_state->is_looping = player->current.loop;
    return true;
}

b8 scene_animation_is_playing(const SCENE_ANIMATION* animation, ENTITY_HANDLE entity, const char* clip) {
    const ANIMATED* item = item_find(animation, entity);
    if (!item || item->has_ended) return false;
    const yname name = item->is_waiting ? item->waiting_clip : item->clip;
    if (!item->is_waiting && name == YNAME_NONE) return false;
    return !clip || name == yname_hash(clip);
}

b8 scene_animation_has_ended(const SCENE_ANIMATION* animation, ENTITY_HANDLE entity) {
    const ANIMATED* item = item_find(animation, entity);
    return item && item->has_ended;
}

//END Playing

//START Every frame

typedef struct TELLING {
    SCENE_ANIMATION* animation;
    const ANIMATED* item;
} TELLING;

static void event_push(SCENE_ANIMATION* animation, SCENE_ANIMATION_EVENT event) {
    if (animation->event_count == animation->event_capacity) {
        const u32 capacity = animation->event_capacity ? animation->event_capacity * 2 : 32;
        if (!grow((void**)&animation->events, animation->event_count, capacity, sizeof(SCENE_ANIMATION_EVENT))) return;
        animation->event_capacity = capacity;
    }
    animation->events[animation->event_count++] = event;
}

static void event_tell(const ANIMATION_EVENT* event, void* user_data) {
    const TELLING* telling = user_data;
    SCENE_ANIMATION* animation = telling->animation;
    const ENTITY_HANDLE entity = telling->item->entity;
    event_push(animation, (SCENE_ANIMATION_EVENT){.kind = SCENE_ANIMATION_EVENT_MARK, .entity = entity, .clip = telling->item->clip, .name = event->name[0] ? yname_create(event->name) : YNAME_NONE, .time = event->time});
    if (!animation->audio || !asset_id_is_valid(event->sound)) return;
    // As the entity's own sounds are heard, if it has some.
    const SCENE_TREE* tree = animation->tree;
    const AUDIO_SOURCE_COMP* own = yworld_get(tree->world, entity, tree->audio_source);
    const WORLD_TRANSFORM_COMP* place = yworld_get(tree->world, entity, tree->world_transform);
    AUDIO_SOURCE_COMP source = own ? *own : AUDIO_SOURCE_COMP_DEFAULT;
    source.sound = event->sound;
    source.volume *= event->volume;
    scene_audio_play_once(animation->audio, &source, place ? (Vector3){{{place->matrix.data[12], place->matrix.data[13], place->matrix.data[14]}}} : Vector3_zero());
}

static void time_update(SCENE_ANIMATION* animation, ANIMATED* item, const ANIMATOR_COMP* animator, f32 delta_time) {
    ANIMATION_PLAYER* player = &item->player;
    if (item->follows_component) player->current.loop = animator->is_looping;
    if (item->is_paused || delta_time <= 0.0f) return;
    player->speed = speed_get(animator);
    const ANIMATION_LAYER before = player->current;
    const b8 was_fading = is_fading(item);
    TELLING telling = {animation, item};
    const b8 is_over = animation_player_update_events(player, &item->skeleton, delta_time, item->has_ended ? 0 : event_tell, &telling);
    if (item->has_ended) {
        player->current = before;  // Only the fade goes on.
    } else if (is_over) {
        item->has_ended = true;
        event_push(animation, (SCENE_ANIMATION_EVENT){.kind = SCENE_ANIMATION_EVENT_ENDED, .entity = item->entity, .clip = item->clip, .name = YNAME_NONE, .time = player->current.time});
    }
    if (was_fading || player->current.time != before.time) item->is_pose_right = false;
    if (!is_fading(item)) item->fades_from_pose = false;
}

static void item_update(SCENE_ANIMATION* animation, ANIMATED* item, const ANIMATOR_COMP* animator, f32 delta_time) {
    const b8 has_model = model_update(animation, item);
    if (!item->has_begun && asset_handle_is_set(item->model.asset)) {
        item->has_begun = true;
        if (animator->plays_at_start && !animation->ignores_plays_at_start && scene_animation_play(animation, item->entity, 0, animator->is_looping, 0.0f)) item->follows_component = true;
    }
    if (!has_model) {
        // It never comes.
        if (item->is_waiting && (model_get(item->model) || asset_system_state_get(item->model.asset) == ASSET_STATE_FAILED)) {
            char id[UUID_TEXT_SIZE];
            asset_id_to_string(item->mesh, id);
            PRINT_WARNING("Animator: the model %s has no animations.", id);
            item->is_waiting = false;
        }
        return;
    }
    if (item->is_waiting) {
        item->is_waiting = false;
        const b8 was_paused = item->is_paused, has_time = item->has_waiting_time;
        if (clip_play(item, animator, item->waiting_clip, item->waiting_loops, 0.0f) && has_time) scene_animation_time_set(animation, item->entity, item->waiting_time);
        item->has_waiting_time = false;
        item->is_paused = was_paused;
    }
    time_update(animation, item, animator, delta_time);
}

static RENDER_INSTANCE_HANDLE drawn_instance_get(const SCENE_ANIMATION* animation, const ANIMATED* item) {
    const SCENE_TREE* tree = animation->tree;
    const MESH_INSTANCE_COMP* mesh = animation->render_scene ? yworld_get(tree->world, item->entity, tree->mesh_instance) : 0;
    return mesh && !mesh->is_hidden && !scene_tree_is_off(tree, item->entity) ? scene_tree_render_instance_get(tree, item->entity) : RENDER_INSTANCE_HANDLE_INVALID;
}

static void new_ones_find(SCENE_ANIMATION* animation) {
    const SCENE_TREE* tree = animation->tree;
    YQUERY query = yquery_begin(tree->world, &(YQUERY_DESC){.with = {tree->animator}});
    while (yquery_next(&query)) for (u32 i = 0; i < query.count; ++i) item_ensure(animation, query.entities[i]);
}

void scene_animation_update(SCENE_ANIMATION* animation, f32 delta_time) {
    if (!animation) return;
    const SCENE_TREE* tree = animation->tree;
    if (yworld_is_busy(tree->world)) {
        PRINT_ERROR("scene_animation_update was called while a query runs, or in a component's init or drop.");
        return;
    }
    if (!isfinite(delta_time)) delta_time = 0.0f;
    animation->event_count = 0;
    new_ones_find(animation);
    for (u32 i = 0; i < animation->count;) {
        const ANIMATOR_COMP* animator = yworld_get(tree->world, animation->items[i].entity, tree->animator);
        if (!animator) {
            item_remove(animation, i);
            continue;
        }
        // What is switched off stands still, without events.
        ANIMATED* item = &animation->items[i++];
        if (!scene_tree_is_off(tree, item->entity)) item_update(animation, item, animator, delta_time);
    }

    // On all cores. What nobody sees gets its pose when somebody asks for it.
    u32 batch_count = 0;
    for (u32 i = 0; i < animation->count; ++i) {
        ANIMATED* item = &animation->items[i];
        if (!item->model_number || (item->is_pose_right && !item->callback)) continue;
        if (!item->callback && !render_instance_handle_is_valid(drawn_instance_get(animation, item))) continue;
        animation->batch_items[batch_count] = i;
        animation->batch[batch_count++] = batch_item_get(item);
    }
    animation_batch_evaluate(animation->batch, batch_count, 0.0f, 0, 0);
    for (u32 i = 0; i < batch_count; ++i) pose_finish(animation, &animation->items[animation->batch_items[i]]);

    for (u32 i = 0; animation->render_scene && i < animation->count; ++i) {
        const ANIMATED* item = &animation->items[i];
        if (!item->is_pose_right) continue;
        // Costs next to nothing if it is the same. The renderer may have forgotten it.
        const RENDER_INSTANCE_HANDLE instance = drawn_instance_get(animation, item);
        if (render_instance_handle_is_valid(instance)) render_scene_instance_skin_set(animation->render_scene, instance, item->skin, item->skeleton.joint_count);
    }
}

//END Every frame

//START Events

const SCENE_ANIMATION_EVENT* scene_animation_events(const SCENE_ANIMATION* animation, u32* out_count) {
    *out_count = animation ? animation->event_count : 0;
    return animation ? animation->events : 0;
}

u32 scene_animation_event_count(const SCENE_ANIMATION* animation, ENTITY_HANDLE entity, const char* name) {
    const yname wanted = yname_hash(name);
    u32 count = 0;
    for (u32 i = 0; animation && i < animation->event_count; ++i) {
        const SCENE_ANIMATION_EVENT* event = &animation->events[i];
        count += event->kind == SCENE_ANIMATION_EVENT_MARK && event->name == wanted && entity_handle_equals(event->entity, entity);
    }
    return count;
}

//END Events

//START For own tools and movement

const SKELETON* scene_animation_skeleton_get(const SCENE_ANIMATION* animation, ENTITY_HANDLE entity) {
    b8 has_model;
    const ANIMATED* item = item_get(animation, entity, &has_model);
    return has_model ? &item->skeleton : 0;
}

b8 scene_animation_clips_set(SCENE_ANIMATION* animation, ENTITY_HANDLE entity, const ANIMATION_CLIP* clips, u32 count) {
    b8 has_model;
    ANIMATED* item = item_find(animation, entity);
    if (!clips) count = 0;
    if (item) {
        // Before anything looks at the old ones, which may be gone.
        item->own_clips = clips;
        item->own_clip_count = count;
    }
    item = item_use(animation, entity, &has_model);
    if (!item) return false;
    item->own_clips = clips;
    item->own_clip_count = count;
    if (!has_model) return true;
    const MODEL* model = model_get(item->model);
    clips_update(item, model->skeleton);
    clips_match(item);
    return true;
}

void scene_animation_refresh(SCENE_ANIMATION* animation, ENTITY_HANDLE entity) {
    ANIMATED* item = item_find(animation, entity);
    if (item) item->is_pose_right = false;
}

b8 scene_animation_pose_callback_set(SCENE_ANIMATION* animation, ENTITY_HANDLE entity, PFN_SCENE_ANIMATION_POSE callback, void* user_data) {
    b8 has_model;
    ANIMATED* item = item_use(animation, entity, &has_model);
    if (!item) return false;
    item->callback = callback;
    item->callback_data = user_data;
    item->is_pose_right = false;
    return true;
}

const JOINT_POSE* scene_animation_pose_get(SCENE_ANIMATION* animation, ENTITY_HANDLE entity) {
    b8 has_model;
    ANIMATED* item = item_get(animation, entity, &has_model);
    if (!has_model) return 0;
    pose_ensure(animation, item);
    return item->pose;
}

b8 scene_animation_joint_matrix_get(SCENE_ANIMATION* animation, ENTITY_HANDLE entity, const char* joint, Matrice4* out_matrix) {
    b8 has_model;
    ANIMATED* item = item_get(animation, entity, &has_model);
    const u32 number = has_model ? animation_joint_find(&item->skeleton, joint) : INVALID_ID;
    if (number == INVALID_ID) return false;
    pose_ensure(animation, item);
    const WORLD_TRANSFORM_COMP* place = yworld_get(animation->tree->world, entity, animation->tree->world_transform);
    *out_matrix = place ? Matrice4_multiply(item->joints[number], place->matrix) : item->joints[number];
    return true;
}

//END For own tools and movement
