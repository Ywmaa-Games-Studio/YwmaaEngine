#include "scene_animation.h"

#include "animation/yanim_clip_system.h"
#include "animation/yanim_graph_system.h"
#include "animation/yanim_timeline.h"
#include "assets/asset_types.h"
#include "core/logger.h"
#include "core/ymemory.h"
#include "math/ymath.h"
#include "renderer/camera.h"
#include "scene_audio.h"
#include "scene_physics.h"
#include "scene_sync.h"
#include "systems/asset_system.h"
#include "systems/job_system.h"
#include "systems/model_system.h"
#include "yworld_internal.h"

#include <math.h>
#include <string.h>

typedef struct GRAPH_PARAM_CACHE {
    yname name;
    E_YANIM_PARAM_TYPE type;
    YANIM_PARAM_VALUE value;
} GRAPH_PARAM_CACHE;

// An entity with an Animator, or for which something was asked before its first update.
typedef struct ANIMATED {
    ENTITY_HANDLE entity;
    ASSET_ID mesh;
    MODEL_HANDLE model;
    u64 model_number;   // MODEL.number of what the rest is for. 0: it isn't loaded, or has no joints.
    Extents3D model_box;
    SKELETON skeleton;  // The model's, or with `own_clips` / `extra_clips` in front of its clips.
    ANIMATION_CLIP* all_clips;  // Combined list; entries belong to others / extra_skel_clips.
    u32 all_clips_capacity;
    const ANIMATION_CLIP* own_clips;
    u32 own_clip_count;

    // External .y_anim skeletal clips from Animator.extra_clips.
    ASSET_ID extra_ids[ANIMATOR_EXTRA_CLIPS_MAX];
    ANIM_CLIP_HANDLE extra_handles[ANIMATOR_EXTRA_CLIPS_MAX];
    u64 extra_revisions[ANIMATOR_EXTRA_CLIPS_MAX];
    ANIMATION_CLIP extra_skel_clips[ANIMATOR_EXTRA_CLIPS_MAX];
    b8 extra_valid[ANIMATOR_EXTRA_CLIPS_MAX];
    b8 extra_dirty;

    // Animation graph (.y_anim_graph) state; allocated only when Animator.graph is set.
    ASSET_ID graph_id;
    ANIM_GRAPH_HANDLE graph_handle;
    u64 graph_revision;
    YANIM_BINDING* binding;
    YANIM_INSTANCE* instance;
    E_YANIM_ROOT_MOTION_MODE bound_root_motion;
    yname bound_root_joint;
    u64 overrides_hash;
    YANIM_CLIP_OVERRIDE* runtime_overrides;
    u32 runtime_override_count;
    u32 runtime_override_capacity;
    GRAPH_PARAM_CACHE* param_cache;
    u32 param_cache_count;
    u32 param_cache_capacity;
    b8 overrides_dirty;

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
    JOINT_POSE* fade_pose;        // What an interrupted fade had come to.
    JOINT_POSE* lod_prev_pose;    // Previous evaluated pose for skipped-frame interpolation.
    JOINT_POSE* lod_target_pose;  // Latest evaluated pose for skipped-frame interpolation.
    Matrice4* joints;
    Matrice4* skin;
    b8 fades_from_pose;
    b8 is_pose_right;
    b8 has_lod_poses;
    b8 lod_was_skipped;
    f32 lod_accum_dt;
    f32 lod_last_step_dt;
    u32 lod_interval;
    u32 lod_skip_age;

    // Root motion extracted in the last update.
    YANIM_ROOT_DELTA single_rm_delta;
    b8 has_single_rm;
    SCENE_ROOT_MOTION root_motion;

    PFN_SCENE_ANIMATION_POSE callback;
    void* callback_data;
} ANIMATED;

typedef struct TIMELINE_ITEM {
    ENTITY_HANDLE entity;
    ASSET_ID clip_id;
    ANIM_CLIP_HANDLE clip_handle;
    u64 clip_revision;
    const YANIM_CLIP_ASSET* own_clip;  // Not owned; set via scene_animation_timeline_clip_set.
    YANIM_TIMELINE_BINDING* binding;
    YANIM_TIMELINE_STATE state;
    b8 has_begun;
    b8 follows_component;
} TIMELINE_ITEM;

typedef struct INTERP_BATCH_ITEM {
    const SKELETON* skeleton;
    const JOINT_POSE* from_pose;
    const JOINT_POSE* to_pose;
    JOINT_POSE* out_pose;
    Matrice4* out_joints;
    Matrice4* out_skin;
    f32 weight;
} INTERP_BATCH_ITEM;

typedef struct ATTACH_ENTRY {
    ENTITY_HANDLE entity;
    u32 depth;
} ATTACH_ENTRY;

struct SCENE_ANIMATION {
    SCENE_TREE* tree;
    struct RENDER_SCENE* render_scene;
    struct SCENE_AUDIO* audio;
    struct Camera* camera;
    b8 ignores_plays_at_start;

    SCENE_ANIMATION_LOD_CONFIG lod_config;
    b8 has_lod_view;
    Vector3 lod_cam_pos;
    Matrice4 lod_view_proj;
    f32 lod_tan_half_fov;
    SCENE_ANIMATION_LOD_STATS lod_stats;
    u64 frame_index;

    ANIMATED* items;
    ANIMATION_BATCH_ITEM* batch;
    u32* batch_items;
    YANIM_GRAPH_BATCH_ITEM* graph_batch;
    u32* graph_batch_items;
    INTERP_BATCH_ITEM* interp_batch;
    u32* interp_batch_items;
    u32 count, capacity;
    u32* places;
    u32 place_capacity;

    TIMELINE_ITEM* timelines;
    u32 timeline_count, timeline_capacity;
    u32* timeline_places;
    u32 timeline_place_capacity;

    ATTACH_ENTRY* attach_entries;
    u32 attach_capacity;

    SCENE_ANIMATION_EVENT* events;
    u32 event_count, event_capacity;
};

//START Creating and destroying

static b8 grow(void** list, u32 count, u32 capacity, u64 size) {
    void* more = yallocate_aligned(capacity * size, 16, MEMORY_TAG_SCENE);
    if (!more) return false;
    if (count) ycopy_memory(more, *list, count * size);
    yfree(*list);
    *list = more;
    return true;
}

SCENE_ANIMATION* scene_animation_create(const SCENE_ANIMATION_CONFIG* config) {
    if (config->tree->animation) {
        PRINT_ERROR("scene_animation_create: the tree has one already.");
        return 0;
    }
    SCENE_ANIMATION* animation = yallocate(sizeof(SCENE_ANIMATION), MEMORY_TAG_SCENE);
    if (!animation) return 0;
    *animation = (SCENE_ANIMATION){
        .tree = config->tree,
        .render_scene = config->render_scene,
        .audio = config->audio,
        .camera = config->camera,
        .ignores_plays_at_start = config->ignores_plays_at_start,
        .lod_config = SCENE_ANIMATION_LOD_CONFIG_DEFAULT,
    };
    config->tree->animation = animation;
    return animation;
}

static void graph_runtime_drop(ANIMATED* item) {
    yanim_binding_destroy(item->binding);
    yanim_instance_destroy(item->instance);
    item->binding = 0;
    item->instance = 0;
    item->graph_revision = 0;
    item->overrides_hash = 0;
    item->bound_root_motion = YANIM_ROOT_MOTION_OFF;
    item->bound_root_joint = YNAME_NONE;
}

static void extra_clip_slot_clear(ANIMATED* item, u32 i) {
    if (asset_handle_is_set(item->extra_handles[i].asset)) {
        anim_clip_release(item->extra_handles[i]);
        item->extra_handles[i] = (ANIM_CLIP_HANDLE){0};
    }
    if (item->extra_valid[i]) {
        animation_clip_free(&item->extra_skel_clips[i]);
        item->extra_valid[i] = false;
    }
    item->extra_ids[i] = ASSET_ID_NONE;
    item->extra_revisions[i] = 0;
}

static void model_drop(SCENE_ANIMATION* animation, ANIMATED* item) {
    graph_runtime_drop(item);
    for (u32 i = 0; i < ANIMATOR_EXTRA_CLIPS_MAX; ++i) {
        if (item->extra_valid[i]) {
            animation_clip_free(&item->extra_skel_clips[i]);
            item->extra_valid[i] = false;
            item->extra_revisions[i] = 0;
        }
    }
    if (animation->render_scene) {
        const RENDER_INSTANCE_HANDLE instance = scene_tree_render_instance_get(animation->tree, item->entity);
        if (render_instance_handle_is_valid(instance)) render_scene_instance_pose_matrices_set(animation->render_scene, instance, 0, 0, 0);
    }
    if (item->pose) yfree(item->pose);
    item->pose = item->fade_pose = item->lod_prev_pose = item->lod_target_pose = 0;
    item->joints = item->skin = 0;
    item->skeleton = (SKELETON){0};
    item->model_number = 0;
    item->is_pose_right = item->fades_from_pose = item->has_lod_poses = false;
    item->lod_accum_dt = 0.0f;
}

static void item_free(SCENE_ANIMATION* animation, ANIMATED* item) {
    model_drop(animation, item);
    for (u32 i = 0; i < ANIMATOR_EXTRA_CLIPS_MAX; ++i) extra_clip_slot_clear(item, i);
    if (asset_handle_is_set(item->graph_handle.asset)) anim_graph_release(item->graph_handle);
    item->graph_handle = (ANIM_GRAPH_HANDLE){0};
    if (item->runtime_overrides) yfree(item->runtime_overrides);
    if (item->param_cache) yfree(item->param_cache);
    model_release(item->model);
    if (item->all_clips) yfree(item->all_clips);
}

static void item_remove(SCENE_ANIMATION* animation, u32 index) {
    item_free(animation, &animation->items[index]);
    animation->items[index] = animation->items[--animation->count];
    if (index < animation->count) animation->places[animation->items[index].entity.index] = index + 1;
}

static void timeline_item_free(TIMELINE_ITEM* tl) {
    yanim_timeline_binding_destroy(tl->binding);
    yanim_timeline_state_free(&tl->state);
    if (asset_handle_is_set(tl->clip_handle.asset)) anim_clip_release(tl->clip_handle);
    tl->binding = 0;
    tl->clip_handle = (ANIM_CLIP_HANDLE){0};
    tl->clip_revision = 0;
}

static void timeline_item_remove(SCENE_ANIMATION* animation, u32 index) {
    timeline_item_free(&animation->timelines[index]);
    animation->timelines[index] = animation->timelines[--animation->timeline_count];
    if (index < animation->timeline_count) {
        animation->timeline_places[animation->timelines[index].entity.index] = index + 1;
    }
}

void scene_animation_destroy(SCENE_ANIMATION* animation) {
    if (!animation) return;
    for (u32 i = 0; i < animation->count; ++i) item_free(animation, &animation->items[i]);
    for (u32 i = 0; i < animation->timeline_count; ++i) timeline_item_free(&animation->timelines[i]);
    animation->tree->animation = 0;
    yfree(animation->items);
    yfree(animation->batch);
    yfree(animation->batch_items);
    yfree(animation->graph_batch);
    yfree(animation->graph_batch_items);
    yfree(animation->interp_batch);
    yfree(animation->interp_batch_items);
    yfree(animation->places);
    yfree(animation->timelines);
    yfree(animation->timeline_places);
    yfree(animation->attach_entries);
    yfree(animation->events);
    yfree(animation);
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
        if (!grow((void**)&animation->batch, 0, capacity, sizeof(ANIMATION_BATCH_ITEM)) ||
            !grow((void**)&animation->batch_items, 0, capacity, sizeof(u32)) ||
            !grow((void**)&animation->graph_batch, 0, capacity, sizeof(YANIM_GRAPH_BATCH_ITEM)) ||
            !grow((void**)&animation->graph_batch_items, 0, capacity, sizeof(u32)) ||
            !grow((void**)&animation->interp_batch, 0, capacity, sizeof(INTERP_BATCH_ITEM)) ||
            !grow((void**)&animation->interp_batch_items, 0, capacity, sizeof(u32)) ||
            !grow((void**)&animation->items, animation->count, capacity, sizeof(ANIMATED))) return 0;
        animation->capacity = capacity;
    }
    item = &animation->items[animation->count++];
    *item = (ANIMATED){.entity = entity, .lod_interval = 1U};
    animation_player_init(&item->player);
    animation->places[entity.index] = animation->count;
    return item;
}

static TIMELINE_ITEM* timeline_find(const SCENE_ANIMATION* animation, ENTITY_HANDLE entity) {
    if (!animation || entity.index >= animation->timeline_place_capacity) return 0;
    const u32 place = animation->timeline_places[entity.index];
    if (!place || place > animation->timeline_count) return 0;
    TIMELINE_ITEM* tl = &animation->timelines[place - 1];
    return entity_handle_equals(tl->entity, entity) ? tl : 0;
}

static TIMELINE_ITEM* timeline_ensure(SCENE_ANIMATION* animation, ENTITY_HANDLE entity) {
    TIMELINE_ITEM* tl = timeline_find(animation, entity);
    if (tl) return tl;
    if (entity.index >= animation->timeline_place_capacity) {
        const u32 capacity = YMAX(YMAX(animation->timeline_place_capacity * 2, 32U), entity.index + 1);
        if (!grow((void**)&animation->timeline_places, animation->timeline_place_capacity, capacity, sizeof(u32))) return 0;
        yzero_memory(animation->timeline_places + animation->timeline_place_capacity, (capacity - animation->timeline_place_capacity) * sizeof(u32));
        animation->timeline_place_capacity = capacity;
    }
    if (animation->timeline_count == animation->timeline_capacity) {
        const u32 capacity = animation->timeline_capacity ? animation->timeline_capacity * 2 : 8;
        if (!grow((void**)&animation->timelines, animation->timeline_count, capacity, sizeof(TIMELINE_ITEM))) return 0;
        animation->timeline_capacity = capacity;
    }
    tl = &animation->timelines[animation->timeline_count++];
    *tl = (TIMELINE_ITEM){.entity = entity, .state = {.speed = 1.0f, .is_looping = true}};
    animation->timeline_places[entity.index] = animation->timeline_count;
    return tl;
}

static yname clip_name(const ANIMATED* item, i32 clip) {
    return clip >= 0 ? yname_create(item->skeleton.clips[clip].name) : YNAME_NONE;
}

static i32 clip_find(const ANIMATED* item, yname name) {
    return name == YNAME_NONE ? -1 : animation_clip_find(&item->skeleton, yname_string(name));
}

static void clips_match(ANIMATED* item) {
    ANIMATION_PLAYER* player = &item->player;
    const i32 clip = clip_find(item, item->clip);
    if (clip < 0 && item->clip != YNAME_NONE) item->clip = YNAME_NONE;
    if (clip >= 0) player->current.time = YMIN(player->current.time, item->skeleton.clips[clip].duration);
    player->current.clip = clip;
    player->previous.clip = clip_find(item, item->previous_clip);
    item->is_pose_right = false;
}

static u32 extra_clip_count_valid(const ANIMATED* item) {
    u32 n = 0U;
    for (u32 i = 0; i < ANIMATOR_EXTRA_CLIPS_MAX; ++i) n += item->extra_valid[i] ? 1U : 0U;
    return n;
}

static void clips_update(ANIMATED* item, const SKELETON* model) {
    const u32 extra_count = extra_clip_count_valid(item);
    if (!item->own_clip_count && !extra_count) {
        item->skeleton = *model;
        return;
    }
    const u32 count = item->own_clip_count + extra_count + model->clip_count;
    if (count > item->all_clips_capacity) {
        if (!grow((void**)&item->all_clips, 0, count, sizeof(ANIMATION_CLIP))) return;
        item->all_clips_capacity = count;
    }
    u32 cursor = 0U;
    if (item->own_clip_count) {
        memcpy(item->all_clips + cursor, item->own_clips, sizeof(ANIMATION_CLIP) * item->own_clip_count);
        cursor += item->own_clip_count;
    }
    for (u32 i = 0; i < ANIMATOR_EXTRA_CLIPS_MAX; ++i) {
        if (item->extra_valid[i]) item->all_clips[cursor++] = item->extra_skel_clips[i];
    }
    if (model->clip_count) {
        memcpy(item->all_clips + cursor, model->clips, sizeof(ANIMATION_CLIP) * model->clip_count);
    }
    item->skeleton = *model;
    item->skeleton.clips = item->all_clips;
    item->skeleton.clip_count = count;
}

static void extra_clips_sync(ANIMATED* item, const ANIMATOR_COMP* animator, const SKELETON* model_skel) {
    if (!animator) return;
    b8 changed = false;
    const u32 wanted_count = YMIN(animator->extra_clips.count, ANIMATOR_EXTRA_CLIPS_MAX);
    for (u32 i = 0; i < ANIMATOR_EXTRA_CLIPS_MAX; ++i) {
        const ASSET_ID wanted = i < wanted_count ? animator->extra_clips.items[i] : ASSET_ID_NONE;
        if (!asset_id_equal(wanted, item->extra_ids[i])) {
            extra_clip_slot_clear(item, i);
            item->extra_ids[i] = wanted;
            if (asset_id_is_valid(wanted)) {
                char name[256];
                if (scene_sync_asset_name_get(wanted, ASSET_TYPE_ANIM_CLIP, "Animator", "extra_clip", "animations", name)) {
                    item->extra_handles[i] = anim_clip_acquire(name);
                }
            }
            changed = true;
        }
        if (model_skel && asset_handle_is_set(item->extra_handles[i].asset)) {
            const YANIM_CLIP_ASSET* asset = anim_clip_get(item->extra_handles[i]);
            if (asset && asset->revision != item->extra_revisions[i]) {
                if (item->extra_valid[i]) {
                    animation_clip_free(&item->extra_skel_clips[i]);
                    item->extra_valid[i] = false;
                }
                item->extra_valid[i] = yanim_clip_to_skeleton_clip(asset, model_skel, &item->extra_skel_clips[i]);
                item->extra_revisions[i] = asset->revision;
                changed = true;
            }
        }
    }
    if (changed) {
        item->extra_dirty = true;
        item->overrides_dirty = true;
    }
}

static b8 model_update(SCENE_ANIMATION* animation, ANIMATED* item) {
    const SCENE_TREE* tree = animation->tree;
    const MESH_INSTANCE_COMP* mesh = yworld_get(tree->world, item->entity, tree->mesh_instance);
    const ANIMATOR_COMP* animator = yworld_get(tree->world, item->entity, tree->animator);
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
        if (animator && animator->extra_clips.count) extra_clips_sync(item, animator, 0);
        return false;
    }
    if (model->number == item->model_number) {
        if (animator && (animator->extra_clips.count || extra_clip_count_valid(item))) extra_clips_sync(item, animator, model->skeleton);
        if (item->own_clip_count || item->extra_dirty) {
            clips_update(item, model->skeleton);
            if (item->extra_dirty) {
                clips_match(item);
                item->extra_dirty = false;
            }
        }
        return true;
    }
    model_drop(animation, item);
    const u32 count = model->skeleton->joint_count;
    const u64 pose_size = (sizeof(JOINT_POSE) * count + 15U) & ~15ULL;
    // Single aligned block: pose, fade_pose, lod_prev_pose, lod_target_pose, joints, skin.
    u8* block = yallocate_aligned(pose_size * 4 + sizeof(Matrice4) * 2 * (u64)count, 16, MEMORY_TAG_SCENE);
    if (!block) return false;
    item->pose = (JOINT_POSE*)block;
    item->fade_pose = (JOINT_POSE*)(block + pose_size);
    item->lod_prev_pose = (JOINT_POSE*)(block + pose_size * 2);
    item->lod_target_pose = (JOINT_POSE*)(block + pose_size * 3);
    item->joints = (Matrice4*)(block + pose_size * 4);
    item->skin = item->joints + count;
    item->model_number = model->number;
    item->model_box = model->box;
    if (animator) extra_clips_sync(item, animator, model->skeleton);
    clips_update(item, model->skeleton);
    clips_match(item);
    item->extra_dirty = false;
    return true;
}

static ANIMATED* item_get(const SCENE_ANIMATION* animation, ENTITY_HANDLE entity, b8* out_has_model) {
    ANIMATED* item = item_find(animation, entity);
    *out_has_model = item && model_update((SCENE_ANIMATION*)animation, item);
    return item;
}

static ANIMATED* item_use(SCENE_ANIMATION* animation, ENTITY_HANDLE entity, b8* out_has_model) {
    *out_has_model = false;
    if (!animation || !yworld_get(animation->tree->world, entity, animation->tree->animator)) return 0;
    ANIMATED* item = item_ensure(animation, entity);
    *out_has_model = item && model_update(animation, item);
    return item;
}

//END Finding

//START Root motion helpers
static Vector3 quat_rotate_vec(Quaternion q, Vector3 v) {
    const Vector3 u = {{{q.x, q.y, q.z}}};
    const Vector3 uv = Vector3_cross(u, v);
    const Vector3 uuv = Vector3_cross(u, uv);
    return Vector3_add(v, Vector3_multiply_scalar(Vector3_add(Vector3_multiply_scalar(uv, q.w), uuv), 2.0f));
}

static void extract_world_trs(const Matrice4* m, Vector3* out_pos, Quaternion* out_rot, Vector3* out_scale) {
    if (out_pos) *out_pos = (Vector3){{{m->data[12], m->data[13], m->data[14]}}};
    const Vector3 rx = {{{m->data[0], m->data[1], m->data[2]}}};
    const Vector3 ry = {{{m->data[4], m->data[5], m->data[6]}}};
    const Vector3 rz = {{{m->data[8], m->data[9], m->data[10]}}};
    const f32 sx = Vector3_length(rx), sy = Vector3_length(ry), sz = Vector3_length(rz);
    if (out_scale) *out_scale = (Vector3){{{sx, sy, sz}}};
    if (!out_rot) return;
    if (sx < 1e-6f || sy < 1e-6f || sz < 1e-6f) {
        *out_rot = Quaternion_identity();
        return;
    }
    const f32 m00 = rx.x / sx, m01 = rx.y / sx, m02 = rx.z / sx;
    const f32 m10 = ry.x / sy, m11 = ry.y / sy, m12 = ry.z / sy;
    const f32 m20 = rz.x / sz, m21 = rz.y / sz, m22 = rz.z / sz;
    const f32 trace = m00 + m11 + m22;
    Quaternion q;
    if (trace > 0.0f) {
        const f32 s = 0.5f / sqrtf(trace + 1.0f);
        q = (Quaternion){{{(m12 - m21) * s, (m20 - m02) * s, (m01 - m10) * s, 0.25f / s}}};
    } else if (m00 > m11 && m00 > m22) {
        const f32 s = 2.0f * sqrtf(1.0f + m00 - m11 - m22);
        q = (Quaternion){{{0.25f * s, (m10 + m01) / s, (m20 + m02) / s, (m12 - m21) / s}}};
    } else if (m11 > m22) {
        const f32 s = 2.0f * sqrtf(1.0f + m11 - m00 - m22);
        q = (Quaternion){{{(m10 + m01) / s, 0.25f * s, (m21 + m12) / s, (m20 - m02) / s}}};
    } else {
        const f32 s = 2.0f * sqrtf(1.0f + m22 - m00 - m11);
        q = (Quaternion){{{(m20 + m02) / s, (m21 + m12) / s, 0.25f * s, (m01 - m10) / s}}};
    }
    *out_rot = Quaternion_normalize(q);
}

static void root_motion_apply(SCENE_ANIMATION* animation, ANIMATED* item, const ANIMATOR_COMP* animator, const YANIM_ROOT_DELTA* delta, f32 dt) {
    item->root_motion = (SCENE_ROOT_MOTION){0};
    if (!animator || animator->root_motion == YANIM_ROOT_MOTION_OFF || !delta || delta->weight <= 1e-5f) return;

    const SCENE_TREE* tree = animation->tree;
    const WORLD_TRANSFORM_COMP* src_wt = yworld_get(tree->world, item->entity, tree->world_transform);
    Quaternion src_rot = Quaternion_identity();
    Vector3 src_scale = {{{1.0f, 1.0f, 1.0f}}};
    if (src_wt) extract_world_trs(&src_wt->matrix, 0, &src_rot, &src_scale);

    const Vector3 scaled_local = {{{delta->translation.x * src_scale.x, delta->translation.y * src_scale.y, delta->translation.z * src_scale.z}}};
    const Vector3 world_delta = quat_rotate_vec(src_rot, scaled_local);

    item->root_motion = (SCENE_ROOT_MOTION){
        .local_translation = scaled_local,
        .local_rotation = delta->rotation,
        .world_translation = world_delta,
        .world_rotation = delta->rotation,
        .weight = delta->weight,
        .delta_time = dt,
        .valid = true,
    };

    if (animator->root_motion_apply == YANIM_ROOT_APPLY_MANUAL) return;
    const ENTITY_HANDLE target = entity_handle_is_valid(animator->root_motion_target) ? animator->root_motion_target : item->entity;
    if (!yworld_is_alive(tree->world, target)) return;

    if (animator->root_motion_apply == YANIM_ROOT_APPLY_TRANSFORM) {
        TRANSFORM_COMP* tr = yworld_get(tree->world, target, tree->transform);
        if (!tr) return;
        tr->position = Vector3_add(tr->position, world_delta);
        tr->rotation = Quaternion_normalize(Quaternion_multiply(tr->rotation, delta->rotation));
        yworld_add(tree->world, target, tree->dirty, 0);
    } else if (animator->root_motion_apply == YANIM_ROOT_APPLY_CHARACTER) {
        CHARACTER_CONTROLLER_COMP* cc = yworld_get(tree->world, target, tree->character_controller);
        if (!cc || dt <= 1e-6f) return;
        const f32 inv_dt = 1.0f / dt;
        cc->velocity.x = world_delta.x * inv_dt;
        cc->velocity.z = world_delta.z * inv_dt;
        if (animator->root_motion == YANIM_ROOT_MOTION_FULL_3D) cc->velocity.y = world_delta.y * inv_dt;
        TRANSFORM_COMP* tr = yworld_get(tree->world, target, tree->transform);
        if (tr) {
            tr->rotation = Quaternion_normalize(Quaternion_multiply(tr->rotation, delta->rotation));
            yworld_add(tree->world, target, tree->dirty, 0);
        }
    } else if (animator->root_motion_apply == YANIM_ROOT_APPLY_RIGID_BODY) {
        RIGID_BODY_COMP* rb = yworld_get(tree->world, target, tree->rigid_body);
        if (!rb) return;
        if (rb->type == RIGID_BODY_KINEMATIC) {
            TRANSFORM_COMP* tr = yworld_get(tree->world, target, tree->transform);
            if (!tr) return;
            tr->position = Vector3_add(tr->position, world_delta);
            tr->rotation = Quaternion_normalize(Quaternion_multiply(tr->rotation, delta->rotation));
            yworld_add(tree->world, target, tree->dirty, 0);
        } else if (rb->type == RIGID_BODY_DYNAMIC && dt > 1e-6f) {
            const f32 inv_dt = 1.0f / dt;
            const Vector3 lin_vel = Vector3_multiply_scalar(world_delta, inv_dt);
            Quaternion q = yanim_quat_shortest(delta->rotation);
            const f32 sin_h = sqrtf(q.x * q.x + q.y * q.y + q.z * q.z);
            Vector3 ang_vel = Vector3_zero();
            if (sin_h > 1e-6f) {
                const f32 ang = 2.0f * atan2f(sin_h, q.w) * inv_dt;
                ang_vel = Vector3_create(q.x / sin_h * ang, q.y / sin_h * ang, q.z / sin_h * ang);
            }
            if (tree->physics) {
                scene_physics_velocity_set(tree->physics, target, lin_vel, ang_vel);
            } else {
                rb->linear_velocity = lin_vel;
                rb->angular_velocity = ang_vel;
            }
        }
    }
}
//END Root motion helpers

//START Poses

static ANIMATION_BATCH_ITEM batch_item_get(ANIMATED* item, b8 strip_root) {
    return (ANIMATION_BATCH_ITEM){
        .skeleton = &item->skeleton,
        .player = &item->player,
        .out_joint_matrices = strip_root ? 0 : item->joints,
        .out_skin_matrices = strip_root ? 0 : item->skin,
        .out_pose = item->pose,
        .fade_from = item->fades_from_pose ? item->fade_pose : 0,
        .force_evaluate = true};
}

static void pose_finish(SCENE_ANIMATION* animation, ANIMATED* item) {
    if (item->callback) {
        item->callback(animation, item->entity, &item->skeleton, item->pose, item->callback_data);
        animation_pose_matrices(&item->skeleton, item->pose, item->joints, item->skin);
    }
    item->is_pose_right = true;
}

static const YANIM_GRAPH* graph_asset_get(const ANIMATED* item) {
    return asset_handle_is_set(item->graph_handle.asset) ? anim_graph_get(item->graph_handle) : 0;
}

static u64 overrides_hash_calc(const YANIM_CLIP_OVERRIDE* list, u32 count) {
    if (!count) return 0ULL;
    u64 h = 0xCBF29CE484222325ULL;
    for (u32 i = 0; i < count; ++i) {
        h = (h ^ list[i].clip) * 0x100000001B3ULL;
        h = (h ^ list[i].replacement) * 0x100000001B3ULL;
    }
    return h ? h : 1ULL;
}

static u32 overrides_collect(const ANIMATED* item, const ANIMATOR_COMP* animator, YANIM_CLIP_OVERRIDE out[ANIMATOR_CLIP_OVERRIDES_MAX * 2U]) {
    u32 count = 0U;
    if (animator) {
        for (u32 i = 0; i < animator->clip_overrides.count && count < ANIMATOR_CLIP_OVERRIDES_MAX; ++i) {
            const ANIMATOR_CLIP_OVERRIDE* o = &animator->clip_overrides.items[i];
            if (o->clip != YNAME_NONE && o->replacement != YNAME_NONE) {
                out[count++] = (YANIM_CLIP_OVERRIDE){o->clip, o->replacement};
            }
        }
    }
    for (u32 i = 0; i < item->runtime_override_count && count < ANIMATOR_CLIP_OVERRIDES_MAX * 2U; ++i) {
        const YANIM_CLIP_OVERRIDE ro = item->runtime_overrides[i];
        b8 replaced = false;
        for (u32 j = 0; j < count; ++j) {
            if (out[j].clip == ro.clip) {
                out[j].replacement = ro.replacement;
                replaced = true;
                break;
            }
        }
        if (!replaced) out[count++] = ro;
    }
    return count;
}

static void param_cache_set(ANIMATED* item, yname name, E_YANIM_PARAM_TYPE type, YANIM_PARAM_VALUE value) {
    if (name == YNAME_NONE) return;
    for (u32 i = 0; i < item->param_cache_count; ++i) {
        if (item->param_cache[i].name == name) {
            item->param_cache[i].type = type;
            item->param_cache[i].value = value;
            return;
        }
    }
    if (item->param_cache_count == item->param_cache_capacity) {
        const u32 cap = item->param_cache_capacity ? item->param_cache_capacity * 2U : 16U;
        if (!grow((void**)&item->param_cache, item->param_cache_count, cap, sizeof(GRAPH_PARAM_CACHE))) return;
        item->param_cache_capacity = cap;
    }
    item->param_cache[item->param_cache_count++] = (GRAPH_PARAM_CACHE){.name = name, .type = type, .value = value};
}

static void param_cache_apply(const ANIMATED* item, const YANIM_GRAPH* g, YANIM_INSTANCE* inst) {
    for (u32 i = 0; i < item->param_cache_count; ++i) {
        const GRAPH_PARAM_CACHE* c = &item->param_cache[i];
        const YANIM_PARAM_ID id = yanim_graph_param_find(g, c->name);
        if (id == YANIM_PARAM_INVALID || g->params[id].type != c->type) continue;
        if (c->type == YANIM_PARAM_FLOAT) yanim_instance_float_set_id(inst, g, id, c->value.f);
        else if (c->type == YANIM_PARAM_BOOL) yanim_instance_bool_set_id(inst, g, id, c->value.b);
        else if (c->type == YANIM_PARAM_INT) yanim_instance_int_set_id(inst, g, id, c->value.i);
        else if (c->type == YANIM_PARAM_TRIGGER && c->value.b) yanim_instance_trigger_set_id(inst, g, id);
    }
}

static const YANIM_GRAPH* graph_update(SCENE_ANIMATION* animation, ANIMATED* item, const ANIMATOR_COMP* animator) {
    (void)animation;
    const ASSET_ID wanted = animator ? animator->graph : ASSET_ID_NONE;
    if (!asset_id_equal(wanted, item->graph_id)) {
        graph_runtime_drop(item);
        const ANIM_GRAPH_HANDLE old = item->graph_handle;
        char name[256];
        item->graph_id = wanted;
        item->graph_handle = (ANIM_GRAPH_HANDLE){0};
        if (asset_id_is_valid(wanted) && scene_sync_asset_name_get(wanted, ASSET_TYPE_ANIM_GRAPH, "Animator", "graph", "animations", name)) {
            item->graph_handle = anim_graph_acquire(name);
        }
        if (asset_handle_is_set(old.asset)) anim_graph_release(old);
        item->is_pose_right = false;
    }
    const YANIM_GRAPH* g = graph_asset_get(item);
    if (!g || !item->model_number) {
        if (item->instance && !g) graph_runtime_drop(item);
        return 0;
    }
    YANIM_CLIP_OVERRIDE ovs[ANIMATOR_CLIP_OVERRIDES_MAX * 2U];
    const u32 ov_count = overrides_collect(item, animator, ovs);
    const u64 ov_hash = overrides_hash_calc(ovs, ov_count);
    const E_YANIM_ROOT_MOTION_MODE rm_mode = animator ? animator->root_motion : YANIM_ROOT_MOTION_OFF;
    const yname rm_joint = animator ? animator->root_joint : YNAME_NONE;

    if (!item->instance || g->revision != item->graph_revision) {
        graph_runtime_drop(item);
        item->binding = yanim_binding_create_ex(g, &item->skeleton, ovs, ov_count, rm_mode, rm_joint);
        item->instance = yanim_instance_create(g, item->skeleton.joint_count);
        if (item->instance) {
            param_cache_apply(item, g, item->instance);
            for (u32 i = 0; i < item->param_cache_count; ++i) {
                if (item->param_cache[i].type == YANIM_PARAM_TRIGGER) item->param_cache[i].value.b = false;
            }
        }
        item->graph_revision = g->revision;
        item->overrides_hash = ov_hash;
        item->bound_root_motion = rm_mode;
        item->bound_root_joint = rm_joint;
        item->overrides_dirty = false;
        item->is_pose_right = false;
    } else if (item->overrides_dirty || ov_hash != item->overrides_hash || rm_mode != item->bound_root_motion || rm_joint != item->bound_root_joint) {
        yanim_binding_rebind_ex(item->binding, g, &item->skeleton, ovs, ov_count, rm_mode, rm_joint);
        item->overrides_hash = ov_hash;
        item->bound_root_motion = rm_mode;
        item->bound_root_joint = rm_joint;
        item->overrides_dirty = false;
        item->is_pose_right = false;
    }
    return (item->instance && item->binding) ? g : 0;
}

static void pose_ensure(SCENE_ANIMATION* animation, ANIMATED* item) {
    if (item->is_pose_right) return;
    const ANIMATOR_COMP* animator = yworld_get(animation->tree->world, item->entity, animation->tree->animator);
    const YANIM_GRAPH* g = graph_update(animation, item, animator);
    if (g) {
        yanim_graph_evaluate_ex(g, item->binding, &item->skeleton, item->instance, 0.0f, item->pose, item->joints, item->skin, 0, 0, 0);
        pose_finish(animation, item);
        return;
    }
    const b8 strip_root = animator && animator->root_motion != YANIM_ROOT_MOTION_OFF;
    ANIMATION_BATCH_ITEM one = batch_item_get(item, strip_root);
    animation_batch_evaluate(&one, 1, 0.0f, 0, 0);
    if (strip_root) {
        const u32 rj = yanim_root_joint_resolve(&item->skeleton, animator->root_joint);
        yanim_pose_strip_root(&item->skeleton, rj, animator->root_motion, item->pose);
        animation_pose_matrices(&item->skeleton, item->pose, item->joints, item->skin);
    }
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
        ANIMATION_BATCH_ITEM one = batch_item_get(item, false);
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

//START Events

typedef struct TELLING {
    SCENE_ANIMATION* animation;
    ENTITY_HANDLE entity;
    yname clip;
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
    const ENTITY_HANDLE entity = telling->entity;
    event_push(animation, (SCENE_ANIMATION_EVENT){
        .kind = SCENE_ANIMATION_EVENT_MARK,
        .entity = entity,
        .clip = telling->clip,
        .name = event->name[0] ? yname_create(event->name) : YNAME_NONE,
        .time = event->time});
    if (!animation->audio || !asset_id_is_valid(event->sound)) return;
    const SCENE_TREE* tree = animation->tree;
    const AUDIO_SOURCE_COMP* own = yworld_get(tree->world, entity, tree->audio_source);
    const WORLD_TRANSFORM_COMP* place = yworld_get(tree->world, entity, tree->world_transform);
    AUDIO_SOURCE_COMP source = own ? *own : AUDIO_SOURCE_COMP_DEFAULT;
    source.sound = event->sound;
    source.volume *= event->volume;
    scene_audio_play_once(animation->audio, &source, place ? (Vector3){{{place->matrix.data[12], place->matrix.data[13], place->matrix.data[14]}}} : Vector3_zero());
}

//END Events

//START LOD & Frustum
typedef struct LOD_PLANE {
    f32 a, b, c, d;
} LOD_PLANE;

static void frustum_extract(const Matrice4* vp, LOD_PLANE planes[6]) {
    const f32* m = vp->data;
    const f32 c0[4] = {m[0], m[4], m[8], m[12]};
    const f32 c1[4] = {m[1], m[5], m[9], m[13]};
    const f32 c2[4] = {m[2], m[6], m[10], m[14]};
    const f32 c3[4] = {m[3], m[7], m[11], m[15]};
    const f32 raw[6][4] = {
        {c3[0] + c0[0], c3[1] + c0[1], c3[2] + c0[2], c3[3] + c0[3]},  // Left
        {c3[0] - c0[0], c3[1] - c0[1], c3[2] - c0[2], c3[3] - c0[3]},  // Right
        {c3[0] + c1[0], c3[1] + c1[1], c3[2] + c1[2], c3[3] + c1[3]},  // Bottom
        {c3[0] - c1[0], c3[1] - c1[1], c3[2] - c1[2], c3[3] - c1[3]},  // Top
        {c3[0] + c2[0], c3[1] + c2[1], c3[2] + c2[2], c3[3] + c2[3]},  // Near
        {c3[0] - c2[0], c3[1] - c2[1], c3[2] - c2[2], c3[3] - c2[3]},  // Far
    };
    for (u32 i = 0; i < 6U; ++i) {
        const f32 len = sqrtf(raw[i][0] * raw[i][0] + raw[i][1] * raw[i][1] + raw[i][2] * raw[i][2]);
        const f32 inv = len > 1e-6f ? 1.0f / len : 0.0f;
        planes[i] = (LOD_PLANE){raw[i][0] * inv, raw[i][1] * inv, raw[i][2] * inv, raw[i][3] * inv};
    }
}

static b8 lod_sphere_in_frustum(const LOD_PLANE planes[6], Vector3 center, f32 radius) {
    for (u32 i = 0; i < 6U; ++i) {
        if (planes[i].a * center.x + planes[i].b * center.y + planes[i].c * center.z + planes[i].d < -radius) {
            return false;
        }
    }
    return true;
}

typedef struct INTERP_BATCH_CTX {
    INTERP_BATCH_ITEM* items;
} INTERP_BATCH_CTX;

static void interp_batch_range(u32 start, u32 end, void* ctx_ptr, u32 worker_index) {
    (void)worker_index;
    INTERP_BATCH_CTX* ctx = ctx_ptr;
    for (u32 i = start; i < end; ++i) {
        INTERP_BATCH_ITEM* it = &ctx->items[i];
        animation_pose_blend(it->skeleton->joint_count, it->from_pose, it->to_pose, it->weight, it->out_pose);
        animation_pose_matrices(it->skeleton, it->out_pose, it->out_joints, it->out_skin);
    }
}

void scene_animation_lod_config_set(SCENE_ANIMATION* animation, const SCENE_ANIMATION_LOD_CONFIG* config) {
    if (animation && config) animation->lod_config = *config;
}

SCENE_ANIMATION_LOD_CONFIG scene_animation_lod_config_get(const SCENE_ANIMATION* animation) {
    return animation ? animation->lod_config : SCENE_ANIMATION_LOD_CONFIG_DEFAULT;
}

void scene_animation_lod_view_set(SCENE_ANIMATION* animation, Vector3 cam_pos, const Matrice4* view_proj, f32 tan_half_fov) {
    if (!animation || !view_proj) return;
    animation->has_lod_view = true;
    animation->lod_cam_pos = cam_pos;
    animation->lod_view_proj = *view_proj;
    animation->lod_tan_half_fov = tan_half_fov > 1e-4f ? tan_half_fov : 0.41421356f;
}

void scene_animation_lod_view_clear(SCENE_ANIMATION* animation) {
    if (animation) animation->has_lod_view = false;
}

SCENE_ANIMATION_LOD_STATS scene_animation_lod_stats(const SCENE_ANIMATION* animation) {
    return animation ? animation->lod_stats : (SCENE_ANIMATION_LOD_STATS){0};
}
//END LOD & Frustum

//START Every frame

static void time_update(SCENE_ANIMATION* animation, ANIMATED* item, const ANIMATOR_COMP* animator, f32 delta_time) {
    ANIMATION_PLAYER* player = &item->player;
    item->has_single_rm = false;
    item->single_rm_delta = yanim_root_delta_identity();
    if (item->follows_component) player->current.loop = animator->is_looping;
    if (item->is_paused || delta_time <= 0.0f) return;
    player->speed = speed_get(animator);
    const ANIMATION_LAYER before = player->current;
    const b8 was_fading = is_fading(item);
    TELLING telling = {.animation = animation, .entity = item->entity, .clip = item->clip};
    const b8 is_over = animation_player_update_events(player, &item->skeleton, delta_time, item->has_ended ? 0 : event_tell, &telling);
    if (item->has_ended) {
        player->current = before;
    } else if (is_over) {
        item->has_ended = true;
        event_push(animation, (SCENE_ANIMATION_EVENT){.kind = SCENE_ANIMATION_EVENT_ENDED, .entity = item->entity, .clip = item->clip, .name = YNAME_NONE, .time = player->current.time});
    } else if (animator->root_motion != YANIM_ROOT_MOTION_OFF && before.clip >= 0 && (u32)before.clip < item->skeleton.clip_count) {
        const u32 rj = yanim_root_joint_resolve(&item->skeleton, animator->root_joint);
        yanim_clip_root_delta(
            &item->skeleton, &item->skeleton.clips[before.clip], rj, animator->root_motion,
            before.time, player->current.time, delta_time * player->speed, before.loop, &item->single_rm_delta);
        item->has_single_rm = true;
    }
    if (was_fading || player->current.time != before.time) item->is_pose_right = false;
    if (!is_fading(item)) item->fades_from_pose = false;
}

static void item_update_prep(SCENE_ANIMATION* animation, ANIMATED* item, const ANIMATOR_COMP* animator, f32 delta_time) {
    const b8 has_model = model_update(animation, item);
    if (asset_id_is_valid(animator->graph)) {
        item->has_begun = true;
        const YANIM_GRAPH* g = graph_update(animation, item, animator);
        if (has_model && g && !item->is_paused && delta_time > 0.0f) item->is_pose_right = false;
        return;
    }
    if (asset_id_is_valid(item->graph_id)) graph_update(animation, item, animator);
    if (!item->has_begun && asset_handle_is_set(item->model.asset)) {
        item->has_begun = true;
        if (animator->plays_at_start && !animation->ignores_plays_at_start && scene_animation_play(animation, item->entity, 0, animator->is_looping, 0.0f)) item->follows_component = true;
    }
    if (!has_model) {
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
    if (tree->timeline_player) {
        YQUERY tq = yquery_begin(tree->world, &(YQUERY_DESC){.with = {tree->timeline_player}});
        while (yquery_next(&tq)) for (u32 i = 0; i < tq.count; ++i) timeline_ensure(animation, tq.entities[i]);
    }
}

static const YANIM_CLIP_ASSET* timeline_clip_sync(TIMELINE_ITEM* tl, const TIMELINE_PLAYER_COMP* comp, const SCENE_TREE* tree) {
    if (tl->own_clip) {
        if (!tl->binding || tl->binding->clip_revision != tl->own_clip->revision) {
            yanim_timeline_binding_destroy(tl->binding);
            yanim_timeline_state_free(&tl->state);
            tl->binding = yanim_timeline_binding_create(tl->own_clip, tree, tl->entity);
            yanim_timeline_state_init(&tl->state, tl->own_clip, comp->speed, comp->is_looping);
            tl->clip_revision = tl->own_clip->revision;
        }
        return tl->own_clip;
    }
    const ASSET_ID wanted = comp ? comp->clip : ASSET_ID_NONE;
    if (!asset_id_equal(wanted, tl->clip_id)) {
        yanim_timeline_binding_destroy(tl->binding);
        yanim_timeline_state_free(&tl->state);
        if (asset_handle_is_set(tl->clip_handle.asset)) anim_clip_release(tl->clip_handle);
        tl->binding = 0;
        tl->clip_handle = (ANIM_CLIP_HANDLE){0};
        tl->clip_id = wanted;
        tl->clip_revision = 0;
        if (asset_id_is_valid(wanted)) {
            char name[256];
            if (scene_sync_asset_name_get(wanted, ASSET_TYPE_ANIM_CLIP, "TimelinePlayer", "clip", "animations", name)) {
                tl->clip_handle = anim_clip_acquire(name);
            }
        }
    }
    const YANIM_CLIP_ASSET* clip = asset_handle_is_set(tl->clip_handle.asset) ? anim_clip_get(tl->clip_handle) : 0;
    if (!clip) return 0;
    if (!tl->binding || tl->binding->clip_revision != clip->revision) {
        const f32 prev_time = tl->state.time;
        const b8 prev_paused = tl->state.is_paused;
        yanim_timeline_binding_destroy(tl->binding);
        yanim_timeline_state_free(&tl->state);
        tl->binding = yanim_timeline_binding_create(clip, tree, tl->entity);
        yanim_timeline_state_init(&tl->state, clip, comp->speed, comp->is_looping);
        tl->state.time = YMIN(prev_time, clip->duration);
        tl->state.is_paused = prev_paused;
        tl->clip_revision = clip->revision;
    }
    return clip;
}

static void timelines_update(SCENE_ANIMATION* animation, f32 delta_time) {
    SCENE_TREE* tree = animation->tree;
    for (u32 i = 0; i < animation->timeline_count;) {
        TIMELINE_ITEM* tl = &animation->timelines[i];
        const TIMELINE_PLAYER_COMP* comp = tree->timeline_player ? yworld_get(tree->world, tl->entity, tree->timeline_player) : 0;
        if (!comp) {
            timeline_item_remove(animation, i);
            continue;
        }
        ++i;
        if (scene_tree_is_off(tree, tl->entity)) continue;
        const YANIM_CLIP_ASSET* clip = timeline_clip_sync(tl, comp, tree);
        if (!clip || !tl->binding) continue;
        if (!tl->has_begun) {
            tl->has_begun = true;
            if (!comp->plays_at_start || animation->ignores_plays_at_start) {
                tl->state.is_paused = true;
            } else {
                tl->follows_component = true;
            }
        }
        if (tl->follows_component) tl->state.is_looping = comp->is_looping;
        tl->state.speed = isfinite(comp->speed) ? comp->speed : 0.0f;
        TELLING telling = {.animation = animation, .entity = tl->entity, .clip = clip->name[0] ? yname_create(clip->name) : YNAME_NONE};
        const b8 ended = yanim_timeline_advance(clip, tl->binding, tree, &tl->state, delta_time, event_tell, &telling);
        if (ended) {
            event_push(animation, (SCENE_ANIMATION_EVENT){
                .kind = SCENE_ANIMATION_EVENT_ENDED, .entity = tl->entity, .clip = telling.clip, .name = YNAME_NONE, .time = tl->state.time});
        }
    }
}

static void attachments_update(SCENE_ANIMATION* animation) {
    SCENE_TREE* tree = animation->tree;
    if (!tree->joint_attachment) return;
    u32 attach_count = 0U;
    YQUERY q = yquery_begin(tree->world, &(YQUERY_DESC){.with = {tree->joint_attachment, tree->transform}});
    while (yquery_next(&q)) {
        const HIERARCHY_COMP* links = yquery_column(&q, tree->hierarchy);
        for (u32 i = 0; i < q.count; ++i) {
            if (attach_count == animation->attach_capacity) {
                const u32 cap = animation->attach_capacity ? animation->attach_capacity * 2U : 16U;
                if (!grow((void**)&animation->attach_entries, attach_count, cap, sizeof(ATTACH_ENTRY))) {
                    yquery_end(&q);
                    return;
                }
                animation->attach_capacity = cap;
            }
            animation->attach_entries[attach_count++] = (ATTACH_ENTRY){
                .entity = q.entities[i],
                .depth = links ? links[i].depth : 0U,
            };
        }
    }
    if (!attach_count) return;

    // Sort by hierarchy depth (insertion sort; usually tiny and nearly sorted).
    for (u32 i = 1; i < attach_count; ++i) {
        const ATTACH_ENTRY key = animation->attach_entries[i];
        u32 j = i;
        while (j > 0U && animation->attach_entries[j - 1U].depth > key.depth) {
            animation->attach_entries[j] = animation->attach_entries[j - 1U];
            --j;
        }
        animation->attach_entries[j] = key;
    }

    for (u32 i = 0; i < attach_count; ++i) {
        const ENTITY_HANDLE entity = animation->attach_entries[i].entity;
        if (scene_tree_is_off(tree, entity)) continue;
        const JOINT_ATTACHMENT_COMP* att = yworld_get(tree->world, entity, tree->joint_attachment);
        const TRANSFORM_COMP* local_tr = yworld_get(tree->world, entity, tree->transform);
        if (!att || !local_tr || att->joint == YNAME_NONE) continue;

        ENTITY_HANDLE source = att->target;
        if (!entity_handle_is_valid(source)) {
            const HIERARCHY_COMP* links = yworld_get(tree->world, entity, tree->hierarchy);
            source = links ? links->parent : ENTITY_HANDLE_INVALID;
        }
        if (!entity_handle_is_valid(source)) continue;

        Matrice4 socket_world;
        if (!scene_animation_socket_matrix_get(animation, source, yname_string(att->joint), &socket_world)) continue;

        // Apply inherit_rotation / inherit_scale onto socket_world.
        Vector3 sp, ss;
        Quaternion sr;
        extract_world_trs(&socket_world, &sp, &sr, &ss);
        const Quaternion eff_rot = att->inherit_rotation ? sr : Quaternion_identity();
        const Vector3 eff_scale = att->inherit_scale ? ss : (Vector3){{{1.0f, 1.0f, 1.0f}}};
        const Matrice4 parent_eff = Matrice4_multiply(Matrice4_multiply(Matrice4_scale(eff_scale), Quaternion_to_Matrice4(eff_rot)), Matrice4_translation(sp));
        const Matrice4 local_mat = Matrice4_multiply(Matrice4_multiply(Matrice4_scale(local_tr->scale), Quaternion_to_Matrice4(Quaternion_normalize(local_tr->rotation))), Matrice4_translation(local_tr->position));
        const Matrice4 world_mat = Matrice4_multiply(local_mat, parent_eff);
        scene_tree_entity_world_override(tree, entity, &world_mat);
    }
}

static u32 lod_interval_compute(const SCENE_ANIMATION* animation, const ANIMATED* item, const ANIMATOR_COMP* animator, const LOD_PLANE planes[6], Vector3 cam_pos, f32 tan_half_fov, b8* out_visible) {
    *out_visible = true;
    const E_ANIMATOR_LOD_MODE mode = animator ? animator->lod_mode : ANIMATOR_LOD_AUTO;
    if (mode == ANIMATOR_LOD_ALWAYS_FULL || (animator && animator->root_motion != YANIM_ROOT_MOTION_OFF) || item->callback) {
        return 1U;
    }
    const WORLD_TRANSFORM_COMP* wt = yworld_get(animation->tree->world, item->entity, animation->tree->world_transform);
    Vector3 local_center = {{{
        (item->model_box.min.x + item->model_box.max.x) * 0.5f,
        (item->model_box.min.y + item->model_box.max.y) * 0.5f,
        (item->model_box.min.z + item->model_box.max.z) * 0.5f,
    }}};
    const Vector3 half = {{{
        (item->model_box.max.x - item->model_box.min.x) * 0.5f,
        (item->model_box.max.y - item->model_box.min.y) * 0.5f,
        (item->model_box.max.z - item->model_box.min.z) * 0.5f,
    }}};
    f32 radius = YMAX(Vector3_length(half), 0.5f);
    Vector3 world_center = local_center;
    if (wt) {
        world_center = Vector3_multiply_Matrice4(local_center, wt->matrix);
        Vector3 s;
        extract_world_trs(&wt->matrix, 0, 0, &s);
        radius *= YMAX(YMAX(s.x, s.y), s.z);
    }
    radius *= YMAX(animation->lod_config.bounds_margin, 1.0f);

    if (!lod_sphere_in_frustum(planes, world_center, radius)) {
        *out_visible = false;
        return 1U;
    }
    const f32 dist = Vector3_length(Vector3_sub(world_center, cam_pos));
    const f32 screen_frac = radius / YMAX(dist * tan_half_fov, 1e-4f);
    if (screen_frac >= animation->lod_config.tier1_screen_frac) return 1U;
    if (screen_frac >= animation->lod_config.tier2_screen_frac) return 2U;
    if (screen_frac >= animation->lod_config.tier3_screen_frac) return 4U;
    return 8U;
}

void scene_animation_update(SCENE_ANIMATION* animation, f32 delta_time) {
    if (!animation) return;
    SCENE_TREE* tree = animation->tree;
    if (yworld_is_busy(tree->world)) {
        PRINT_ERROR("scene_animation_update was called while a query runs, or in a component's init or drop.");
        return;
    }
    if (!isfinite(delta_time)) delta_time = 0.0f;
    animation->event_count = 0;
    animation->lod_stats = (SCENE_ANIMATION_LOD_STATS){0};
    new_ones_find(animation);

    // 1. Advance TimelinePlayer entities (.y_anim reflected property tracks + events).
    timelines_update(animation, delta_time);

    // 2. Prepare Animator entities (sync models, extra_clips, graphs; remove deleted).
    for (u32 i = 0; i < animation->count;) {
        const ANIMATOR_COMP* animator = yworld_get(tree->world, animation->items[i].entity, tree->animator);
        if (!animator) {
            item_remove(animation, i);
            continue;
        }
        ANIMATED* item = &animation->items[i++];
        item->root_motion = (SCENE_ROOT_MOTION){0};
        if (!scene_tree_is_off(tree, item->entity)) item_update_prep(animation, item, animator, delta_time);
    }

    // 3. Prepare LOD camera frustum (disabled / full-rate when headless & no manual lod_view).
    b8 use_lod = false;
    Vector3 cam_pos = Vector3_zero();
    Matrice4 view_proj = Matrice4_identity();
    f32 tan_half_fov = 0.41421356f;
    LOD_PLANE planes[6] = {0};
    if (animation->lod_config.enabled) {
        if (animation->has_lod_view) {
            use_lod = true;
            cam_pos = animation->lod_cam_pos;
            view_proj = animation->lod_view_proj;
            tan_half_fov = animation->lod_tan_half_fov;
        } else if (animation->camera) {
            use_lod = true;
            cam_pos = camera_position_get(animation->camera);
            view_proj = Matrice4_multiply(camera_view_get(animation->camera), camera_projection_get(animation->camera, 16.0f / 9.0f));
            tan_half_fov = tanf(animation->camera->fov * 0.5f);
            if (tan_half_fov < 1e-4f) tan_half_fov = 0.41421356f;
        }
        if (use_lod) frustum_extract(&view_proj, planes);
    }

    // 4. Classify items into parallel graph, single-clip, and skipped-frame interpolation batches.
    u32 batch_count = 0U;
    u32 graph_count = 0U;
    u32 interp_count = 0U;

    for (u32 i = 0; i < animation->count; ++i) {
        ANIMATED* item = &animation->items[i];
        if (!item->model_number || scene_tree_is_off(tree, item->entity)) continue;
        const ANIMATOR_COMP* animator = yworld_get(tree->world, item->entity, tree->animator);
        if (!animator) continue;
        ++animation->lod_stats.total_animated;

        const YANIM_GRAPH* g = (item->instance && item->binding && asset_id_equal(animator->graph, item->graph_id)) ? graph_asset_get(item) : 0;
        const b8 running = !item->is_paused && delta_time > 0.0f;

        b8 is_visible = true;
        u32 interval = 1U;
        if (use_lod) interval = lod_interval_compute(animation, item, animator, planes, cam_pos, tan_half_fov, &is_visible);
        item->lod_interval = interval;

        // Off-screen handling.
        if (use_lod && !is_visible) {
            if (animator->lod_mode == ANIMATOR_LOD_CULL_COMPLETELY) {
                if (running) item->lod_accum_dt += delta_time;
                item->lod_was_skipped = true;
                ++animation->lod_stats.culled_completely;
                continue;
            }
            // CULL_POSE (default for AUTO off-screen): advance state/events/root-motion with zero bone sampling.
            const f32 step_dt = running ? (delta_time + item->lod_accum_dt) : 0.0f;
            item->lod_accum_dt = 0.0f;
            item->lod_was_skipped = true;
            ++animation->lod_stats.culled_pose;
            if (g) {
                animation->graph_batch_items[graph_count] = i;
                animation->graph_batch[graph_count++] = (YANIM_GRAPH_BATCH_ITEM){
                    .graph = g, .binding = item->binding, .skeleton = &item->skeleton, .instance = item->instance,
                    .dt = step_dt * speed_get(animator), .use_item_dt = true, .skip_pose = true,
                    .out_pose = 0, .out_joint_matrices = 0, .out_skin_matrices = 0};
            } else {
                time_update(animation, item, animator, step_dt);
                if (item->has_single_rm) root_motion_apply(animation, item, animator, &item->single_rm_delta, step_dt);
            }
            continue;
        }

        // On-screen staggered update-rate throttling.
        const b8 eval_now = (interval <= 1U) || (((animation->frame_index + (u64)item->entity.index) % (u64)interval) == 0ULL) || !item->is_pose_right || item->lod_was_skipped;
        if (!eval_now) {
            if (running) item->lod_accum_dt += delta_time;
            ++item->lod_skip_age;
            ++animation->lod_stats.skipped_throttled;
            if (animation->lod_config.interpolate_skipped_frames && item->has_lod_poses && item->lod_prev_pose && item->lod_target_pose) {
                const f32 frac = (f32)item->lod_skip_age / (f32)interval;
                const f32 clamped_frac = frac < 0.0f ? 0.0f : (frac > 1.0f ? 1.0f : frac);
                animation->interp_batch_items[interp_count] = i;
                animation->interp_batch[interp_count++] = (INTERP_BATCH_ITEM){
                    .skeleton = &item->skeleton,
                    .from_pose = item->lod_prev_pose,
                    .to_pose = item->lod_target_pose,
                    .out_pose = item->pose,
                    .out_joints = item->joints,
                    .out_skin = item->skin,
                    .weight = clamped_frac,
                };
                ++animation->lod_stats.interpolated;
            }
            continue;
        }

        const f32 step_dt = running ? (delta_time + item->lod_accum_dt) : 0.0f;
        item->lod_accum_dt = 0.0f;
        item->lod_last_step_dt = step_dt;
        item->lod_skip_age = 0U;
        item->lod_was_skipped = false;

        if (g) {
            ++animation->lod_stats.evaluated_full;
            animation->graph_batch_items[graph_count] = i;
            animation->graph_batch[graph_count++] = (YANIM_GRAPH_BATCH_ITEM){
                .graph = g, .binding = item->binding, .skeleton = &item->skeleton, .instance = item->instance,
                .dt = step_dt * speed_get(animator), .use_item_dt = true, .skip_pose = false,
                .out_pose = item->pose, .out_joint_matrices = item->joints, .out_skin_matrices = item->skin};
            continue;
        }

        time_update(animation, item, animator, step_dt);
        if (item->is_pose_right && !item->callback) continue;
        if (!item->callback && !item->has_single_rm && !render_instance_handle_is_valid(drawn_instance_get(animation, item))) continue;
        ++animation->lod_stats.evaluated_full;
        const b8 strip_root = animator->root_motion != YANIM_ROOT_MOTION_OFF;
        animation->batch_items[batch_count] = i;
        animation->batch[batch_count++] = batch_item_get(item, strip_root);
    }

    // 5. Execute parallel batches on job_system v2 (zero steady-state allocs, bit-exact 1T == NT).
    if (graph_count) {
        yanim_graph_batch_evaluate(animation->graph_batch, graph_count, 0.0f, 0, 0);
        for (u32 i = 0; i < graph_count; ++i) {
            ANIMATED* item = &animation->items[animation->graph_batch_items[i]];
            const YANIM_GRAPH_BATCH_ITEM* gb = &animation->graph_batch[i];
            const ANIMATOR_COMP* animator = yworld_get(tree->world, item->entity, tree->animator);
            TELLING telling = {.animation = animation, .entity = item->entity, .clip = item->clip};
            for (u32 e = 0; e < gb->event_count; ++e) event_tell(&gb->events[e], &telling);
            if (!gb->skip_pose) {
                pose_finish(animation, item);
                if (item->lod_interval > 1U && animation->lod_config.interpolate_skipped_frames && item->lod_prev_pose && item->lod_target_pose) {
                    const u64 pbytes = sizeof(JOINT_POSE) * item->skeleton.joint_count;
                    if (item->has_lod_poses) memcpy(item->lod_prev_pose, item->lod_target_pose, pbytes);
                    else memcpy(item->lod_prev_pose, item->pose, pbytes);
                    memcpy(item->lod_target_pose, item->pose, pbytes);
                    item->has_lod_poses = true;
                }
            }
            if (animator && animator->root_motion != YANIM_ROOT_MOTION_OFF) {
                root_motion_apply(animation, item, animator, &gb->out_root_delta, gb->dt);
            }
        }
    }

    if (batch_count) {
        animation_batch_evaluate(animation->batch, batch_count, 0.0f, 0, 0);
        for (u32 i = 0; i < batch_count; ++i) {
            ANIMATED* item = &animation->items[animation->batch_items[i]];
            const ANIMATOR_COMP* animator = yworld_get(tree->world, item->entity, tree->animator);
            if (animator && animator->root_motion != YANIM_ROOT_MOTION_OFF) {
                const u32 rj = yanim_root_joint_resolve(&item->skeleton, animator->root_joint);
                yanim_pose_strip_root(&item->skeleton, rj, animator->root_motion, item->pose);
                animation_pose_matrices(&item->skeleton, item->pose, item->joints, item->skin);
            }
            pose_finish(animation, item);
            if (item->lod_interval > 1U && animation->lod_config.interpolate_skipped_frames && item->lod_prev_pose && item->lod_target_pose) {
                const u64 pbytes = sizeof(JOINT_POSE) * item->skeleton.joint_count;
                if (item->has_lod_poses) memcpy(item->lod_prev_pose, item->lod_target_pose, pbytes);
                else memcpy(item->lod_prev_pose, item->pose, pbytes);
                memcpy(item->lod_target_pose, item->pose, pbytes);
                item->has_lod_poses = true;
            }
            if (item->has_single_rm) root_motion_apply(animation, item, animator, &item->single_rm_delta, item->lod_last_step_dt);
        }
    }

    if (interp_count) {
        INTERP_BATCH_CTX ctx = {.items = animation->interp_batch};
        job_parallel_for(interp_count, ANIMATION_BATCH_DEFAULT_GRAIN, interp_batch_range, &ctx, ANIMATION_JOB_OWNER_TAG);
        for (u32 i = 0; i < interp_count; ++i) {
            ANIMATED* item = &animation->items[animation->interp_batch_items[i]];
            if (item->callback) pose_finish(animation, item);
        }
    }

    // 6. Push joint & skin matrices to renderer (drives both GPU skinning and rigid joint parts).
    for (u32 i = 0; animation->render_scene && i < animation->count; ++i) {
        const ANIMATED* item = &animation->items[i];
        if (!item->is_pose_right) continue;
        const RENDER_INSTANCE_HANDLE instance = drawn_instance_get(animation, item);
        if (render_instance_handle_is_valid(instance)) {
            render_scene_instance_pose_matrices_set(animation->render_scene, instance, item->joints, item->skin, item->skeleton.joint_count);
        }
    }

    // 7. Update JointAttachment entities (depth-sorted, zero 1-frame lag).
    attachments_update(animation);

    ++animation->frame_index;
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
    item->overrides_dirty = true;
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

b8 scene_animation_socket_matrix_get(SCENE_ANIMATION* animation, ENTITY_HANDLE entity, const char* socket_or_joint, Matrice4* out_matrix) {
    b8 has_model;
    ANIMATED* item = item_get(animation, entity, &has_model);
    if (!has_model || !socket_or_joint || !socket_or_joint[0]) return false;
    pose_ensure(animation, item);
    const WORLD_TRANSFORM_COMP* place = yworld_get(animation->tree->world, entity, animation->tree->world_transform);

    const u32 sock_idx = animation_socket_find(&item->skeleton, socket_or_joint);
    if (sock_idx != INVALID_ID) {
        const SKELETON_SOCKET* s = &item->skeleton.sockets[sock_idx];
        const Matrice4 local = animation_socket_local_matrix(s);
        const Matrice4 mesh_space = Matrice4_multiply(local, item->joints[s->joint]);
        *out_matrix = place ? Matrice4_multiply(mesh_space, place->matrix) : mesh_space;
        return true;
    }
    const u32 joint_idx = animation_joint_find(&item->skeleton, socket_or_joint);
    if (joint_idx == INVALID_ID) return false;
    *out_matrix = place ? Matrice4_multiply(item->joints[joint_idx], place->matrix) : item->joints[joint_idx];
    return true;
}

b8 scene_animation_joint_matrix_get(SCENE_ANIMATION* animation, ENTITY_HANDLE entity, const char* joint, Matrice4* out_matrix) {
    b8 has_model;
    ANIMATED* item = item_get(animation, entity, &has_model);
    if (!has_model || !joint || !joint[0]) return false;
    const u32 number = animation_joint_find(&item->skeleton, joint);
    if (number != INVALID_ID) {
        pose_ensure(animation, item);
        const WORLD_TRANSFORM_COMP* place = yworld_get(animation->tree->world, entity, animation->tree->world_transform);
        *out_matrix = place ? Matrice4_multiply(item->joints[number], place->matrix) : item->joints[number];
        return true;
    }
    return scene_animation_socket_matrix_get(animation, entity, joint, out_matrix);
}

b8 scene_animation_root_motion_get(const SCENE_ANIMATION* animation, ENTITY_HANDLE entity, SCENE_ROOT_MOTION* out_motion) {
    const ANIMATED* item = item_find(animation, entity);
    if (!item || !item->root_motion.valid) {
        if (out_motion) *out_motion = (SCENE_ROOT_MOTION){0};
        return false;
    }
    if (out_motion) *out_motion = item->root_motion;
    return true;
}

//END For own tools and movement

//START Timelines (.y_anim)

b8 scene_animation_timeline_play(SCENE_ANIMATION* animation, ENTITY_HANDLE entity, b8 is_looping) {
    if (!animation || !animation->tree->timeline_player || !yworld_get(animation->tree->world, entity, animation->tree->timeline_player)) return false;
    TIMELINE_ITEM* tl = timeline_ensure(animation, entity);
    if (!tl) return false;
    tl->state.time = 0.0f;
    tl->state.is_looping = is_looping;
    tl->state.is_paused = false;
    tl->state.has_ended = false;
    tl->has_begun = true;
    tl->follows_component = false;
    return true;
}

b8 scene_animation_timeline_stop(SCENE_ANIMATION* animation, ENTITY_HANDLE entity) {
    TIMELINE_ITEM* tl = timeline_find(animation, entity);
    if (!tl) return false;
    tl->state.time = 0.0f;
    tl->state.is_paused = true;
    tl->state.has_ended = false;
    tl->has_begun = true;
    return true;
}

void scene_animation_timeline_pause(SCENE_ANIMATION* animation, ENTITY_HANDLE entity, b8 is_paused) {
    if (!animation) return;
    if (entity_handle_is_valid(entity)) {
        TIMELINE_ITEM* tl = timeline_find(animation, entity);
        if (tl) tl->state.is_paused = is_paused;
        return;
    }
    for (u32 i = 0; i < animation->timeline_count; ++i) animation->timelines[i].state.is_paused = is_paused;
}

b8 scene_animation_timeline_time_set(SCENE_ANIMATION* animation, ENTITY_HANDLE entity, f32 seconds) {
    TIMELINE_ITEM* tl = timeline_find(animation, entity);
    if (!tl || !isfinite(seconds)) return false;
    const YANIM_CLIP_ASSET* clip = tl->own_clip ? tl->own_clip : (asset_handle_is_set(tl->clip_handle.asset) ? anim_clip_get(tl->clip_handle) : 0);
    if (!clip) return false;
    tl->state.time = YCLAMP(seconds, 0.0f, clip->duration);
    tl->state.has_ended = false;
    return true;
}

b8 scene_animation_timeline_state_get(const SCENE_ANIMATION* animation, ENTITY_HANDLE entity, SCENE_TIMELINE_STATE* out_state) {
    const TIMELINE_ITEM* tl = timeline_find(animation, entity);
    if (!tl || !out_state) return false;
    const YANIM_CLIP_ASSET* clip = tl->own_clip ? tl->own_clip : (asset_handle_is_set(tl->clip_handle.asset) ? anim_clip_get(tl->clip_handle) : 0);
    *out_state = (SCENE_TIMELINE_STATE){
        .time = tl->state.time,
        .duration = clip ? clip->duration : 0.0f,
        .speed = tl->state.speed,
        .is_looping = tl->state.is_looping,
        .is_paused = tl->state.is_paused,
        .has_ended = tl->state.has_ended,
        .is_loading = clip == 0 && asset_handle_is_set(tl->clip_handle.asset),
    };
    return true;
}

b8 scene_animation_timeline_clip_set(SCENE_ANIMATION* animation, ENTITY_HANDLE entity, const YANIM_CLIP_ASSET* clip) {
    if (!animation || !animation->tree->timeline_player || !yworld_get(animation->tree->world, entity, animation->tree->timeline_player)) return false;
    TIMELINE_ITEM* tl = timeline_ensure(animation, entity);
    if (!tl) return false;
    yanim_timeline_binding_destroy(tl->binding);
    yanim_timeline_state_free(&tl->state);
    tl->binding = 0;
    tl->clip_revision = 0;
    tl->own_clip = clip;
    if (clip) {
        const TIMELINE_PLAYER_COMP* comp = yworld_get(animation->tree->world, entity, animation->tree->timeline_player);
        tl->binding = yanim_timeline_binding_create(clip, animation->tree, entity);
        yanim_timeline_state_init(&tl->state, clip, comp ? comp->speed : 1.0f, comp ? comp->is_looping : true);
        tl->clip_revision = clip->revision;
    }
    return true;
}

//END Timelines (.y_anim)

//START Animation graphs (.y_anim_graph)

const YANIM_GRAPH* scene_animation_graph_get(const SCENE_ANIMATION* animation, ENTITY_HANDLE entity) {
    const ANIMATED* item = item_find(animation, entity);
    if (!item || !item->instance || !item->binding) return 0;
    return graph_asset_get(item);
}

YANIM_PARAM_ID scene_animation_param_find(const SCENE_ANIMATION* animation, ENTITY_HANDLE entity, const char* name) {
    const YANIM_GRAPH* g = scene_animation_graph_get(animation, entity);
    return (g && name && name[0]) ? yanim_graph_param_find(g, yname_hash(name)) : YANIM_PARAM_INVALID;
}

static b8 param_write_named(SCENE_ANIMATION* animation, ENTITY_HANDLE entity, const char* name, E_YANIM_PARAM_TYPE type, YANIM_PARAM_VALUE value) {
    if (!name || !name[0]) return false;
    b8 has_model;
    ANIMATED* item = item_use(animation, entity, &has_model);
    if (!item) return false;
    const yname yn = yname_create(name);
    param_cache_set(item, yn, type, value);
    const ANIMATOR_COMP* animator = yworld_get(animation->tree->world, entity, animation->tree->animator);
    const YANIM_GRAPH* g = has_model ? graph_update(animation, item, animator) : 0;
    if (!g) return asset_id_is_valid(animator->graph);
    const YANIM_PARAM_ID id = yanim_graph_param_find(g, yn);
    if (id == YANIM_PARAM_INVALID || g->params[id].type != type) return false;
    item->is_pose_right = false;
    switch (type) {
        case YANIM_PARAM_FLOAT: return yanim_instance_float_set_id(item->instance, g, id, value.f);
        case YANIM_PARAM_BOOL: return yanim_instance_bool_set_id(item->instance, g, id, value.b);
        case YANIM_PARAM_INT: return yanim_instance_int_set_id(item->instance, g, id, value.i);
        case YANIM_PARAM_TRIGGER:
            return value.b ? yanim_instance_trigger_set_id(item->instance, g, id) : yanim_instance_trigger_reset_id(item->instance, g, id);
    }
    return false;
}

b8 scene_animation_float_set(SCENE_ANIMATION* animation, ENTITY_HANDLE entity, const char* name, f32 value) {
    return param_write_named(animation, entity, name, YANIM_PARAM_FLOAT, (YANIM_PARAM_VALUE){.f = value});
}
b8 scene_animation_bool_set(SCENE_ANIMATION* animation, ENTITY_HANDLE entity, const char* name, b8 value) {
    return param_write_named(animation, entity, name, YANIM_PARAM_BOOL, (YANIM_PARAM_VALUE){.b = value});
}
b8 scene_animation_int_set(SCENE_ANIMATION* animation, ENTITY_HANDLE entity, const char* name, i32 value) {
    return param_write_named(animation, entity, name, YANIM_PARAM_INT, (YANIM_PARAM_VALUE){.i = value});
}
b8 scene_animation_trigger_set(SCENE_ANIMATION* animation, ENTITY_HANDLE entity, const char* name) {
    return param_write_named(animation, entity, name, YANIM_PARAM_TRIGGER, (YANIM_PARAM_VALUE){.b = true});
}
b8 scene_animation_trigger_reset(SCENE_ANIMATION* animation, ENTITY_HANDLE entity, const char* name) {
    return param_write_named(animation, entity, name, YANIM_PARAM_TRIGGER, (YANIM_PARAM_VALUE){.b = false});
}

b8 scene_animation_float_set_id(SCENE_ANIMATION* animation, ENTITY_HANDLE entity, YANIM_PARAM_ID id, f32 value) {
    ANIMATED* item = item_find(animation, entity);
    const YANIM_GRAPH* g = item ? graph_asset_get(item) : 0;
    if (!g || !item->instance || id >= g->param_count) return false;
    param_cache_set(item, g->params[id].name, YANIM_PARAM_FLOAT, (YANIM_PARAM_VALUE){.f = value});
    item->is_pose_right = false;
    return yanim_instance_float_set_id(item->instance, g, id, value);
}
b8 scene_animation_bool_set_id(SCENE_ANIMATION* animation, ENTITY_HANDLE entity, YANIM_PARAM_ID id, b8 value) {
    ANIMATED* item = item_find(animation, entity);
    const YANIM_GRAPH* g = item ? graph_asset_get(item) : 0;
    if (!g || !item->instance || id >= g->param_count) return false;
    param_cache_set(item, g->params[id].name, YANIM_PARAM_BOOL, (YANIM_PARAM_VALUE){.b = value});
    item->is_pose_right = false;
    return yanim_instance_bool_set_id(item->instance, g, id, value);
}
b8 scene_animation_int_set_id(SCENE_ANIMATION* animation, ENTITY_HANDLE entity, YANIM_PARAM_ID id, i32 value) {
    ANIMATED* item = item_find(animation, entity);
    const YANIM_GRAPH* g = item ? graph_asset_get(item) : 0;
    if (!g || !item->instance || id >= g->param_count) return false;
    param_cache_set(item, g->params[id].name, YANIM_PARAM_INT, (YANIM_PARAM_VALUE){.i = value});
    item->is_pose_right = false;
    return yanim_instance_int_set_id(item->instance, g, id, value);
}
b8 scene_animation_trigger_set_id(SCENE_ANIMATION* animation, ENTITY_HANDLE entity, YANIM_PARAM_ID id) {
    ANIMATED* item = item_find(animation, entity);
    const YANIM_GRAPH* g = item ? graph_asset_get(item) : 0;
    if (!g || !item->instance || id >= g->param_count) return false;
    item->is_pose_right = false;
    return yanim_instance_trigger_set_id(item->instance, g, id);
}

f32 scene_animation_float_get(const SCENE_ANIMATION* animation, ENTITY_HANDLE entity, const char* name) {
    const ANIMATED* item = item_find(animation, entity);
    const YANIM_GRAPH* g = item ? graph_asset_get(item) : 0;
    if (!g || !item->instance || !name) return 0.0f;
    return yanim_instance_float_get_id(item->instance, g, yanim_graph_param_find(g, yname_hash(name)));
}
b8 scene_animation_bool_get(const SCENE_ANIMATION* animation, ENTITY_HANDLE entity, const char* name) {
    const ANIMATED* item = item_find(animation, entity);
    const YANIM_GRAPH* g = item ? graph_asset_get(item) : 0;
    if (!g || !item->instance || !name) return false;
    return yanim_instance_bool_get_id(item->instance, g, yanim_graph_param_find(g, yname_hash(name)));
}
i32 scene_animation_int_get(const SCENE_ANIMATION* animation, ENTITY_HANDLE entity, const char* name) {
    const ANIMATED* item = item_find(animation, entity);
    const YANIM_GRAPH* g = item ? graph_asset_get(item) : 0;
    if (!g || !item->instance || !name) return 0;
    return yanim_instance_int_get_id(item->instance, g, yanim_graph_param_find(g, yname_hash(name)));
}

b8 scene_animation_slot_play(SCENE_ANIMATION* animation, ENTITY_HANDLE entity, const char* slot, const char* clip, f32 blend_in, f32 blend_out, f32 speed) {
    if (!slot || !slot[0] || !clip || !clip[0]) return false;
    b8 has_model;
    ANIMATED* item = item_get(animation, entity, &has_model);
    if (!item || !has_model) return false;
    const ANIMATOR_COMP* animator = yworld_get(animation->tree->world, entity, animation->tree->animator);
    const YANIM_GRAPH* g = graph_update(animation, item, animator);
    if (!g) return false;
    const b8 ok = yanim_instance_slot_play(item->instance, g, &item->skeleton, yname_hash(slot), clip, blend_in, blend_out, speed);
    if (ok) item->is_pose_right = false;
    return ok;
}

b8 scene_animation_slot_stop(SCENE_ANIMATION* animation, ENTITY_HANDLE entity, const char* slot, f32 blend_out) {
    const ANIMATED* item_c = item_find(animation, entity);
    if (!item_c || !slot) return false;
    ANIMATED* item = (ANIMATED*)item_c;
    const YANIM_GRAPH* g = graph_asset_get(item);
    if (!g || !item->instance) return false;
    const b8 ok = yanim_instance_slot_stop(item->instance, g, yname_hash(slot), blend_out);
    if (ok) item->is_pose_right = false;
    return ok;
}

b8 scene_animation_slot_is_playing(const SCENE_ANIMATION* animation, ENTITY_HANDLE entity, const char* slot) {
    const ANIMATED* item = item_find(animation, entity);
    const YANIM_GRAPH* g = item ? graph_asset_get(item) : 0;
    if (!g || !item->instance || !slot) return false;
    return yanim_instance_slot_is_playing(item->instance, g, yname_hash(slot));
}

b8 scene_animation_clip_override_set(SCENE_ANIMATION* animation, ENTITY_HANDLE entity, const char* clip, const char* replacement) {
    if (!clip || !clip[0] || !replacement || !replacement[0]) return false;
    b8 has_model;
    ANIMATED* item = item_use(animation, entity, &has_model);
    if (!item) return false;
    const yname cn = yname_create(clip), rn = yname_create(replacement);
    for (u32 i = 0; i < item->runtime_override_count; ++i) {
        if (item->runtime_overrides[i].clip == cn) {
            item->runtime_overrides[i].replacement = rn;
            item->overrides_dirty = true;
            item->is_pose_right = false;
            return true;
        }
    }
    if (item->runtime_override_count == item->runtime_override_capacity) {
        const u32 cap = item->runtime_override_capacity ? item->runtime_override_capacity * 2U : 8U;
        if (!grow((void**)&item->runtime_overrides, item->runtime_override_count, cap, sizeof(YANIM_CLIP_OVERRIDE))) return false;
        item->runtime_override_capacity = cap;
    }
    item->runtime_overrides[item->runtime_override_count++] = (YANIM_CLIP_OVERRIDE){cn, rn};
    item->overrides_dirty = true;
    item->is_pose_right = false;
    return true;
}

b8 scene_animation_clip_override_clear(SCENE_ANIMATION* animation, ENTITY_HANDLE entity, const char* clip) {
    ANIMATED* item = item_find(animation, entity);
    if (!item || !clip || !clip[0]) return false;
    const yname cn = yname_hash(clip);
    for (u32 i = 0; i < item->runtime_override_count; ++i) {
        if (item->runtime_overrides[i].clip == cn) {
            item->runtime_overrides[i] = item->runtime_overrides[--item->runtime_override_count];
            item->overrides_dirty = true;
            item->is_pose_right = false;
            return true;
        }
    }
    return false;
}

yname scene_animation_graph_state_get(const SCENE_ANIMATION* animation, ENTITY_HANDLE entity, const char* machine) {
    const ANIMATED* item = item_find(animation, entity);
    const YANIM_GRAPH* g = item ? graph_asset_get(item) : 0;
    if (!g || !item->instance || !machine) return YNAME_NONE;
    return yanim_instance_sm_state_get(item->instance, g, yname_hash(machine));
}

//END Animation graphs
