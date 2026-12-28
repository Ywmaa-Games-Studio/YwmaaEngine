#include "yanim_timeline.h"

#include "core/ymemory.h"
#include "math/ymath.h"
#include "scene/yworld.h"

#include <math.h>
#include <string.h>

static ENTITY_HANDLE find_descendant_by_name(const SCENE_TREE* tree, ENTITY_HANDLE root, yname target_name) {
    if (target_name == YNAME_NONE) return root;
    for (ENTITY_HANDLE e = scene_tree_next(tree, root, root); entity_handle_is_valid(e); e = scene_tree_next(tree, root, e)) {
        const NAME_COMP* nc = yworld_get(tree->world, e, tree->name);
        if (nc && nc->name == target_name) return e;
    }
    return ENTITY_HANDLE_INVALID;
}

YANIM_TIMELINE_BINDING* yanim_timeline_binding_create(const YANIM_CLIP_ASSET* clip, const SCENE_TREE* tree, ENTITY_HANDLE root) {
    if (!clip || !tree || !entity_handle_is_valid(root)) return 0;
    YANIM_TIMELINE_BINDING* binding = yallocate_aligned(sizeof(YANIM_TIMELINE_BINDING), 8, MEMORY_TAG_SCENE);
    if (!binding) return 0;
    binding->clip_revision = clip->revision;
    binding->track_count = clip->property_track_count;
    binding->tracks = 0;
    if (binding->track_count) {
        binding->tracks = yallocate_aligned(sizeof(YANIM_TIMELINE_BOUND_TRACK) * binding->track_count, 8, MEMORY_TAG_SCENE);
        if (!binding->tracks) {
            yfree(binding);
            return 0;
        }
        for (u32 i = 0; i < binding->track_count; ++i) {
            const YANIM_PROPERTY_TRACK* tr = &clip->property_tracks[i];
            YANIM_TIMELINE_BOUND_TRACK bt = {
                .target = find_descendant_by_name(tree, root, tr->child_path),
                .component = yworld_component_find(tree->world, tr->component),
                .property = tr->property,
                .value_type = tr->value_type,
                .is_valid = false,
            };
            if (entity_handle_is_valid(bt.target) && bt.component != COMPONENT_ID_INVALID) {
                const COMPONENT_DESC* desc = yworld_component_desc(tree->world, bt.component);
                const YPROPERTY_DESC* prop = (desc && desc->properties) ? ystruct_property_find(desc->properties, tr->property) : 0;
                if (prop && prop->type == tr->value_type) {
                    bt.prop_size = prop->size;
                    bt.is_valid = true;
                }
            }
            binding->tracks[i] = bt;
        }
    }
    return binding;
}

void yanim_timeline_binding_destroy(YANIM_TIMELINE_BINDING* binding) {
    if (!binding) return;
    if (binding->tracks) yfree(binding->tracks);
    yfree(binding);
}

b8 yanim_timeline_state_init(YANIM_TIMELINE_STATE* state, const YANIM_CLIP_ASSET* clip, f32 speed, b8 is_looping) {
    if (!state) return false;
    yzero_memory(state, sizeof(*state));
    state->speed = isfinite(speed) ? speed : 1.0f;
    state->is_looping = is_looping;
    if (clip && clip->property_track_count) {
        state->key_hints = yallocate_aligned(sizeof(u32) * clip->property_track_count, 4, MEMORY_TAG_SCENE);
        if (!state->key_hints) return false;
        yzero_memory(state->key_hints, sizeof(u32) * clip->property_track_count);
        state->hint_count = clip->property_track_count;
    }
    return true;
}

void yanim_timeline_state_free(YANIM_TIMELINE_STATE* state) {
    if (!state) return;
    if (state->key_hints) yfree(state->key_hints);
    yzero_memory(state, sizeof(*state));
}

static void apply_property_track(
    const YANIM_PROPERTY_TRACK* tr,
    const YANIM_TIMELINE_BOUND_TRACK* bt,
    SCENE_TREE* tree,
    f32 time,
    u32* io_hint) {
    if (!bt->is_valid || !tr->key_count || !yworld_is_alive(tree->world, bt->target)) return;
    if (bt->value_type == YPROPERTY_TYPE_QUAT) {
        const Quaternion q = yanim_curve_eval_quat(tr->interp, tr->times, tr->values, tr->easings, tr->key_count, time, io_hint);
        yworld_property_set(tree->world, bt->target, bt->component, bt->property, &q);
        return;
    }
    f32 vals[4] = {0};
    const u32 comps = yanim_property_component_count(bt->value_type);
    if (!comps) return;
    yanim_curve_eval_floats(tr->interp, tr->times, tr->values, tr->easings, tr->key_count, comps, time, io_hint, vals);

    switch (bt->value_type) {
        case YPROPERTY_TYPE_BOOL: {
            const b8 v = vals[0] >= 0.5f;
            yworld_property_set(tree->world, bt->target, bt->component, bt->property, &v);
            break;
        }
        case YPROPERTY_TYPE_I32: {
            const i32 v = (i32)lrintf(vals[0]);
            yworld_property_set(tree->world, bt->target, bt->component, bt->property, &v);
            break;
        }
        case YPROPERTY_TYPE_U32: {
            const u32 v = vals[0] <= 0.0f ? 0U : (u32)lrintf(vals[0]);
            yworld_property_set(tree->world, bt->target, bt->component, bt->property, &v);
            break;
        }
        case YPROPERTY_TYPE_F32:
            yworld_property_set(tree->world, bt->target, bt->component, bt->property, &vals[0]);
            break;
        case YPROPERTY_TYPE_F64: {
            const f64 v = (f64)vals[0];
            yworld_property_set(tree->world, bt->target, bt->component, bt->property, &v);
            break;
        }
        case YPROPERTY_TYPE_VEC2: {
            const Vector2 v = {{{vals[0], vals[1]}}};
            yworld_property_set(tree->world, bt->target, bt->component, bt->property, &v);
            break;
        }
        case YPROPERTY_TYPE_VEC3: {
            const Vector3 v = {{{vals[0], vals[1], vals[2]}}};
            yworld_property_set(tree->world, bt->target, bt->component, bt->property, &v);
            break;
        }
        case YPROPERTY_TYPE_VEC4:
        case YPROPERTY_TYPE_COLOR: {
            const Vector4 v = {{{vals[0], vals[1], vals[2], vals[3]}}};
            yworld_property_set(tree->world, bt->target, bt->component, bt->property, &v);
            break;
        }
        case YPROPERTY_TYPE_ENUM: {
            if (bt->prop_size == 1U) {
                const i8 v = (i8)lrintf(vals[0]);
                yworld_property_set(tree->world, bt->target, bt->component, bt->property, &v);
            } else if (bt->prop_size == 2U) {
                const i16 v = (i16)lrintf(vals[0]);
                yworld_property_set(tree->world, bt->target, bt->component, bt->property, &v);
            } else if (bt->prop_size == 8U) {
                const i64 v = (i64)llrintf(vals[0]);
                yworld_property_set(tree->world, bt->target, bt->component, bt->property, &v);
            } else {
                const i32 v = (i32)lrintf(vals[0]);
                yworld_property_set(tree->world, bt->target, bt->component, bt->property, &v);
            }
            break;
        }
        default:
            break;
    }
}

b8 yanim_timeline_advance(
    const YANIM_CLIP_ASSET* clip,
    const YANIM_TIMELINE_BINDING* binding,
    SCENE_TREE* tree,
    YANIM_TIMELINE_STATE* state,
    f32 dt,
    PFN_ANIMATION_EVENT on_event,
    void* event_user) {
    if (!clip || !binding || !tree || !state) return false;
    b8 just_ended = false;
    if (!state->is_paused && !state->has_ended && dt != 0.0f) {
        ANIMATION_CLIP pseudo = {
            .duration = clip->duration,
            .events = clip->events,
            .event_count = clip->event_count,
        };
        ANIMATION_LAYER layer = {
            .clip = 0,
            .time = state->time,
            .loop = state->is_looping,
        };
        just_ended = animation_layer_advance(&layer, &pseudo, dt * state->speed, on_event, event_user);
        state->time = layer.time;
        if (just_ended) state->has_ended = true;
    }

    const u32 count = YMIN(clip->property_track_count, binding->track_count);
    for (u32 i = 0; i < count; ++i) {
        u32* hint = (state->key_hints && i < state->hint_count) ? &state->key_hints[i] : 0;
        apply_property_track(&clip->property_tracks[i], &binding->tracks[i], tree, state->time, hint);
    }
    return just_ended;
}
