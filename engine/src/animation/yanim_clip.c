#include "yanim_clip.h"

#include "core/logger.h"
#include "core/ymemory.h"
#include "core/ytext.h"
#include "io/filesystem.h"
#include "math/ymath.h"
#include "systems/animation_clip.h"

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static u64 g_clip_revision = 1ULL;

u32 yanim_property_component_count(E_YPROPERTY_TYPE type) {
    switch (type) {
        case YPROPERTY_TYPE_BOOL:
        case YPROPERTY_TYPE_I32:
        case YPROPERTY_TYPE_U32:
        case YPROPERTY_TYPE_F32:
        case YPROPERTY_TYPE_F64:
        case YPROPERTY_TYPE_ENUM:
            return 1U;
        case YPROPERTY_TYPE_VEC2:
            return 2U;
        case YPROPERTY_TYPE_VEC3:
            return 3U;
        case YPROPERTY_TYPE_VEC4:
        case YPROPERTY_TYPE_QUAT:
        case YPROPERTY_TYPE_COLOR:
            return 4U;
        default:
            return 0U;
    }
}

static const char* path_name(E_ANIMATION_PATH p) {
    switch (p) {
        case ANIMATION_PATH_TRANSLATION: return "translation";
        case ANIMATION_PATH_ROTATION: return "rotation";
        case ANIMATION_PATH_SCALE: return "scale";
    }
    return "translation";
}

static E_ANIMATION_PATH path_parse(const char* s) {
    if (!s) return ANIMATION_PATH_TRANSLATION;
    if (strcmp(s, "rotation") == 0) return ANIMATION_PATH_ROTATION;
    if (strcmp(s, "scale") == 0) return ANIMATION_PATH_SCALE;
    return ANIMATION_PATH_TRANSLATION;
}

static const char* prop_type_name(E_YPROPERTY_TYPE t) {
    switch (t) {
        case YPROPERTY_TYPE_BOOL: return "bool";
        case YPROPERTY_TYPE_I32: return "i32";
        case YPROPERTY_TYPE_U32: return "u32";
        case YPROPERTY_TYPE_F32: return "f32";
        case YPROPERTY_TYPE_F64: return "f64";
        case YPROPERTY_TYPE_VEC2: return "vec2";
        case YPROPERTY_TYPE_VEC3: return "vec3";
        case YPROPERTY_TYPE_VEC4: return "vec4";
        case YPROPERTY_TYPE_QUAT: return "quat";
        case YPROPERTY_TYPE_COLOR: return "color";
        case YPROPERTY_TYPE_ENUM: return "enum";
        default: return "f32";
    }
}

static E_YPROPERTY_TYPE prop_type_parse(const char* s) {
    if (!s) return YPROPERTY_TYPE_F32;
    if (strcmp(s, "bool") == 0) return YPROPERTY_TYPE_BOOL;
    if (strcmp(s, "i32") == 0) return YPROPERTY_TYPE_I32;
    if (strcmp(s, "u32") == 0) return YPROPERTY_TYPE_U32;
    if (strcmp(s, "f32") == 0) return YPROPERTY_TYPE_F32;
    if (strcmp(s, "f64") == 0) return YPROPERTY_TYPE_F64;
    if (strcmp(s, "vec2") == 0) return YPROPERTY_TYPE_VEC2;
    if (strcmp(s, "vec3") == 0) return YPROPERTY_TYPE_VEC3;
    if (strcmp(s, "vec4") == 0) return YPROPERTY_TYPE_VEC4;
    if (strcmp(s, "quat") == 0) return YPROPERTY_TYPE_QUAT;
    if (strcmp(s, "color") == 0) return YPROPERTY_TYPE_COLOR;
    if (strcmp(s, "enum") == 0) return YPROPERTY_TYPE_ENUM;
    return YPROPERTY_TYPE_NONE;
}

static yname name_or_none(const char* s) {
    return (s && s[0]) ? yname_create(s) : YNAME_NONE;
}

static int event_cmp(const void* a, const void* b) {
    const f32 ta = ((const ANIMATION_EVENT*)a)->time;
    const f32 tb = ((const ANIMATION_EVENT*)b)->time;
    return ta < tb ? -1 : ta > tb ? 1 : 0;
}

void yanim_clip_destroy(YANIM_CLIP_ASSET* clip) {
    if (!clip) return;
    for (u32 i = 0; i < clip->skeletal_track_count; ++i) {
        if (clip->skeletal_tracks[i].times) yfree(clip->skeletal_tracks[i].times);
        if (clip->skeletal_tracks[i].values) yfree(clip->skeletal_tracks[i].values);
        if (clip->skeletal_tracks[i].easings) yfree(clip->skeletal_tracks[i].easings);
    }
    if (clip->skeletal_tracks) yfree(clip->skeletal_tracks);
    for (u32 i = 0; i < clip->morph_track_count; ++i) {
        if (clip->morph_tracks[i].times) yfree(clip->morph_tracks[i].times);
        if (clip->morph_tracks[i].values) yfree(clip->morph_tracks[i].values);
        if (clip->morph_tracks[i].easings) yfree(clip->morph_tracks[i].easings);
    }
    if (clip->morph_tracks) yfree(clip->morph_tracks);
    for (u32 i = 0; i < clip->property_track_count; ++i) {
        if (clip->property_tracks[i].times) yfree(clip->property_tracks[i].times);
        if (clip->property_tracks[i].values) yfree(clip->property_tracks[i].values);
        if (clip->property_tracks[i].easings) yfree(clip->property_tracks[i].easings);
    }
    if (clip->property_tracks) yfree(clip->property_tracks);
    if (clip->events) yfree(clip->events);
    yfree(clip);
}

static b8 parse_keys_array(
    const YTEXT_VALUE* arr,
    E_YANIM_INTERP interp,
    u32 components,
    u32* out_count,
    f32** out_times,
    f32** out_values,
    u8** out_easings,
    f32* io_duration) {
    *out_count = 0U;
    *out_times = 0;
    *out_values = 0;
    *out_easings = 0;
    if (!arr || arr->type != YTEXT_TYPE_ARRAY || !arr->count || !components) return false;
    const u32 count = arr->count;
    const u32 stride = yanim_curve_key_stride(interp, components);
    const b8 cubic = (stride == components * 3U);
    f32* times = yallocate_aligned(sizeof(f32) * count, 4, MEMORY_TAG_RESOURCE);
    f32* values = yallocate_aligned(sizeof(f32) * (u64)count * stride, 4, MEMORY_TAG_RESOURCE);
    u8* easings = yallocate(count, MEMORY_TAG_RESOURCE);
    if (!times || !values || !easings) {
        if (times) yfree(times);
        if (values) yfree(values);
        if (easings) yfree(easings);
        return false;
    }
    yzero_memory(values, sizeof(f32) * (u64)count * stride);
    yzero_memory(easings, count);

    u32 written = 0U;
    for (u32 i = 0; i < count; ++i) {
        if (arr->items[i].type != YTEXT_TYPE_TABLE) continue;
        const YTEXT_TABLE* kt = arr->items[i].table;
        const f32 t = (f32)ytext_get_f64(kt, "t", 0.0);
        times[written] = t;
        if (t > *io_duration) *io_duration = t;

        const char* ease_s = ytext_get_string(kt, "ease", "linear");
        easings[written] = (u8)yanim_ease_parse(ease_s);

        f32* dst_val = values + (u64)written * stride + (cubic ? components : 0U);
        const YTEXT_VALUE* vv = ytext_get(kt, "v");
        if (vv) {
            if (vv->type == YTEXT_TYPE_ARRAY) {
                for (u32 c = 0; c < components && c < vv->count; ++c) {
                    if (vv->items[c].type == YTEXT_TYPE_FLOAT) dst_val[c] = (f32)vv->items[c].real;
                    else if (vv->items[c].type == YTEXT_TYPE_INT) dst_val[c] = (f32)vv->items[c].integer;
                    else if (vv->items[c].type == YTEXT_TYPE_BOOL) dst_val[c] = vv->items[c].boolean ? 1.0f : 0.0f;
                }
            } else if (vv->type == YTEXT_TYPE_FLOAT) {
                dst_val[0] = (f32)vv->real;
            } else if (vv->type == YTEXT_TYPE_INT) {
                dst_val[0] = (f32)vv->integer;
            } else if (vv->type == YTEXT_TYPE_BOOL) {
                dst_val[0] = vv->boolean ? 1.0f : 0.0f;
            }
        }
        if (cubic) {
            const YTEXT_VALUE* vin = ytext_get(kt, "in");
            f32* dst_in = values + (u64)written * stride;
            if (vin && vin->type == YTEXT_TYPE_ARRAY) {
                for (u32 c = 0; c < components && c < vin->count; ++c) {
                    dst_in[c] = vin->items[c].type == YTEXT_TYPE_FLOAT ? (f32)vin->items[c].real : (f32)vin->items[c].integer;
                }
            } else if (vin && vin->type == YTEXT_TYPE_FLOAT) {
                dst_in[0] = (f32)vin->real;
            }
            const YTEXT_VALUE* vout = ytext_get(kt, "out");
            f32* dst_out = values + (u64)written * stride + components * 2U;
            if (vout && vout->type == YTEXT_TYPE_ARRAY) {
                for (u32 c = 0; c < components && c < vout->count; ++c) {
                    dst_out[c] = vout->items[c].type == YTEXT_TYPE_FLOAT ? (f32)vout->items[c].real : (f32)vout->items[c].integer;
                }
            } else if (vout && vout->type == YTEXT_TYPE_FLOAT) {
                dst_out[0] = (f32)vout->real;
            }
        }
        ++written;
    }

    if (!written) {
        yfree(times);
        yfree(values);
        yfree(easings);
        return false;
    }
    b8 any_non_linear = false;
    for (u32 i = 0; i < written; ++i) {
        if (easings[i] != YANIM_EASE_LINEAR) {
            any_non_linear = true;
            break;
        }
    }
    if (!any_non_linear) {
        yfree(easings);
        easings = 0;
    }
    *out_count = written;
    *out_times = times;
    *out_values = values;
    *out_easings = easings;
    return true;
}

YANIM_CLIP_ASSET* yanim_clip_parse(const char* text, u64 length, const char* source_name) {
    YTEXT* doc = ytext_parse(text, length, source_name ? source_name : "anim_clip", false);
    if (!doc) return 0;

    YANIM_CLIP_ASSET* clip = yallocate_aligned(sizeof(YANIM_CLIP_ASSET), 8, MEMORY_TAG_RESOURCE);
    if (!clip) {
        ytext_destroy(doc);
        return 0;
    }
    yzero_memory(clip, sizeof(*clip));
    const YTEXT_TABLE* root = ytext_root(doc);
    clip->id = ytext_get_id(root, "id");
    clip->revision = g_clip_revision++;
    clip->duration = (f32)ytext_get_f64(root, "duration", 0.0);
    const char* name = ytext_get_string(root, "name", "");
    snprintf(clip->name, sizeof(clip->name), "%s", name);

    u32 skel_cap = 0U, morph_cap = 0U, prop_cap = 0U, ev_cap = 0U;
    for (YTEXT_SECTION* sec = ytext_sections(doc); sec; sec = sec->next) {
        if (strcmp(sec->name, "joint") == 0) ++skel_cap;
        else if (strcmp(sec->name, "morph") == 0) ++morph_cap;
        else if (strcmp(sec->name, "property") == 0) ++prop_cap;
        else if (strcmp(sec->name, "event") == 0) ++ev_cap;
    }

    if (skel_cap) clip->skeletal_tracks = yallocate_aligned(sizeof(YANIM_SKELETAL_TRACK) * skel_cap, 8, MEMORY_TAG_RESOURCE);
    if (morph_cap) clip->morph_tracks = yallocate_aligned(sizeof(YANIM_MORPH_TRACK) * morph_cap, 8, MEMORY_TAG_RESOURCE);
    if (prop_cap) clip->property_tracks = yallocate_aligned(sizeof(YANIM_PROPERTY_TRACK) * prop_cap, 8, MEMORY_TAG_RESOURCE);
    if (ev_cap) clip->events = yallocate_aligned(sizeof(ANIMATION_EVENT) * ev_cap, 8, MEMORY_TAG_RESOURCE);

    for (YTEXT_SECTION* sec = ytext_sections(doc); sec; sec = sec->next) {
        if (strcmp(sec->name, "joint") == 0 && clip->skeletal_tracks) {
            const yname joint = name_or_none(ytext_get_string(&sec->attributes, "name", ""));
            const E_ANIMATION_PATH path = path_parse(ytext_get_string(&sec->attributes, "path", "translation"));
            const E_YANIM_INTERP interp = yanim_interp_parse(ytext_get_string(&sec->values, "interp", "linear"));
            const u32 comps = path == ANIMATION_PATH_ROTATION ? 4U : 3U;
            YANIM_SKELETAL_TRACK tr = {.joint = joint, .path = path, .interp = interp};
            if (joint != YNAME_NONE && parse_keys_array(ytext_get(&sec->values, "keys"), interp, comps, &tr.key_count, &tr.times, &tr.values, &tr.easings, &clip->duration)) {
                clip->skeletal_tracks[clip->skeletal_track_count++] = tr;
            }
        } else if (strcmp(sec->name, "morph") == 0 && clip->morph_tracks) {
            const yname target = name_or_none(ytext_get_string(&sec->attributes, "name", ""));
            const E_YANIM_INTERP interp = yanim_interp_parse(ytext_get_string(&sec->values, "interp", "linear"));
            YANIM_MORPH_TRACK tr = {.target = target, .interp = interp};
            if (target != YNAME_NONE && parse_keys_array(ytext_get(&sec->values, "keys"), interp, 1U, &tr.key_count, &tr.times, &tr.values, &tr.easings, &clip->duration)) {
                clip->morph_tracks[clip->morph_track_count++] = tr;
            }
        } else if (strcmp(sec->name, "property") == 0 && clip->property_tracks) {
            const yname comp = name_or_none(ytext_get_string(&sec->attributes, "component", ""));
            const yname prop = name_or_none(ytext_get_string(&sec->attributes, "field", ""));
            const yname child = name_or_none(ytext_get_string(&sec->attributes, "child", ""));
            const E_YPROPERTY_TYPE vtype = prop_type_parse(ytext_get_string(&sec->values, "type", "f32"));
            const E_YANIM_INTERP interp = yanim_interp_parse(ytext_get_string(&sec->values, "interp", "linear"));
            const u32 comps = yanim_property_component_count(vtype);
            YANIM_PROPERTY_TRACK tr = {.component = comp, .property = prop, .child_path = child, .value_type = vtype, .interp = interp};
            if (comp != YNAME_NONE && prop != YNAME_NONE && comps &&
                parse_keys_array(ytext_get(&sec->values, "keys"), interp, comps, &tr.key_count, &tr.times, &tr.values, &tr.easings, &clip->duration)) {
                clip->property_tracks[clip->property_track_count++] = tr;
            }
        } else if (strcmp(sec->name, "event") == 0 && clip->events) {
            ANIMATION_EVENT ev = {
                .time = (f32)ytext_get_f64(&sec->values, "time", 0.0),
                .volume = (f32)ytext_get_f64(&sec->values, "volume", 1.0),
                .sound = ytext_get_id(&sec->values, "sound"),
            };
            snprintf(ev.name, sizeof(ev.name), "%s", ytext_get_string(&sec->attributes, "name", ""));
            if (ev.time >= 0.0f) {
                if (ev.time > clip->duration) clip->duration = ev.time;
                clip->events[clip->event_count++] = ev;
            }
        }
    }

    if (clip->event_count > 1U) {
        qsort(clip->events, clip->event_count, sizeof(ANIMATION_EVENT), event_cmp);
    }
    ytext_destroy(doc);
    return clip;
}

YANIM_CLIP_ASSET* yanim_clip_load(const char* path) {
    if (!path) return 0;
    u64 size = 0;
    FILE_HANDLE f;
    if (!filesystem_open(path, FILE_MODE_READ, false, &f)) return 0;
    if (!filesystem_size(&f, &size) || !size) {
        filesystem_close(&f);
        return 0;
    }
    char* text = yallocate(size + 1, MEMORY_TAG_RESOURCE);
    u64 read = 0;
    const b8 ok = text && filesystem_read(&f, size, text, &read);
    filesystem_close(&f);
    if (!ok) {
        if (text) yfree(text);
        return 0;
    }
    text[read] = 0;
    YANIM_CLIP_ASSET* clip = yanim_clip_parse(text, read, path);
    yfree(text);
    return clip;
}

typedef struct STR_BUF {
    char* data;
    u32 len;
    u32 cap;
    b8 oom;
} STR_BUF;

static void sb_append(STR_BUF* sb, const char* fmt, ...) {
    if (sb->oom) return;
    char tmp[1024];
    va_list args;
    va_start(args, fmt);
    const int n = vsnprintf(tmp, sizeof(tmp), fmt, args);
    va_end(args);
    if (n <= 0) return;
    const u32 add = (u32)n;
    if (sb->len + add + 1U > sb->cap) {
        u32 nc = sb->cap ? sb->cap * 2U : 2048U;
        while (nc < sb->len + add + 1U) nc *= 2U;
        char* nb = yallocate(nc, MEMORY_TAG_STRING);
        if (!nb) {
            sb->oom = true;
            return;
        }
        if (sb->len && sb->data) memcpy(nb, sb->data, sb->len);
        if (sb->data) yfree(sb->data);
        sb->data = nb;
        sb->cap = nc;
    }
    memcpy(sb->data + sb->len, tmp, add);
    sb->len += add;
    sb->data[sb->len] = 0;
}

static void sb_append_floats(STR_BUF* sb, const f32* vals, u32 components) {
    if (components == 1U) {
        sb_append(sb, "%.6g", (f64)vals[0]);
        return;
    }
    sb_append(sb, "[");
    for (u32 c = 0; c < components; ++c) {
        sb_append(sb, "%s%.6g", c ? ", " : "", (f64)vals[c]);
    }
    sb_append(sb, "]");
}

static void sb_append_keys(STR_BUF* sb, E_YANIM_INTERP interp, u32 components, u32 key_count, const f32* times, const f32* values, const u8* easings) {
    const u32 stride = yanim_curve_key_stride(interp, components);
    const b8 cubic = (stride == components * 3U);
    sb_append(sb, "keys = [");
    for (u32 k = 0; k < key_count; ++k) {
        if (k) sb_append(sb, ", ");
        sb_append(sb, "{ ");
        if (easings && easings[k] != YANIM_EASE_LINEAR) {
            sb_append(sb, "ease = \"%s\", ", yanim_ease_name((E_YANIM_EASING)easings[k]));
        }
        if (cubic) {
            sb_append(sb, "in = ");
            sb_append_floats(sb, values + (u64)k * stride, components);
            sb_append(sb, ", out = ");
            sb_append_floats(sb, values + (u64)k * stride + components * 2U, components);
            sb_append(sb, ", ");
        }
        sb_append(sb, "t = %.6g, v = ", (f64)times[k]);
        sb_append_floats(sb, values + (u64)k * stride + (cubic ? components : 0U), components);
        sb_append(sb, " }");
    }
    sb_append(sb, "]\n");
}

char* yanim_clip_write(const YANIM_CLIP_ASSET* clip, u64* out_length) {
    if (!clip) return 0;
    STR_BUF sb = {0};
    sb_append(&sb, "!version = 1\n");
    if (clip->duration > 0.0f) sb_append(&sb, "duration = %.6g\n", (f64)clip->duration);
    if (asset_id_is_valid(clip->id)) {
        char id_str[UUID_TEXT_SIZE];
        asset_id_to_string(clip->id, id_str);
        sb_append(&sb, "id = \"%s\"\n", id_str);
    }
    if (clip->name[0]) sb_append(&sb, "name = \"%s\"\n", clip->name);

    for (u32 i = 0; i < clip->skeletal_track_count; ++i) {
        const YANIM_SKELETAL_TRACK* tr = &clip->skeletal_tracks[i];
        const u32 comps = tr->path == ANIMATION_PATH_ROTATION ? 4U : 3U;
        sb_append(&sb, "\n[joint name=\"%s\" path=\"%s\"]\n", yname_string(tr->joint), path_name(tr->path));
        if (tr->interp != YANIM_INTERP_LINEAR) sb_append(&sb, "interp = \"%s\"\n", yanim_interp_name(tr->interp));
        sb_append_keys(&sb, tr->interp, comps, tr->key_count, tr->times, tr->values, tr->easings);
    }

    for (u32 i = 0; i < clip->morph_track_count; ++i) {
        const YANIM_MORPH_TRACK* tr = &clip->morph_tracks[i];
        sb_append(&sb, "\n[morph name=\"%s\"]\n", yname_string(tr->target));
        if (tr->interp != YANIM_INTERP_LINEAR) sb_append(&sb, "interp = \"%s\"\n", yanim_interp_name(tr->interp));
        sb_append_keys(&sb, tr->interp, 1U, tr->key_count, tr->times, tr->values, tr->easings);
    }

    for (u32 i = 0; i < clip->property_track_count; ++i) {
        const YANIM_PROPERTY_TRACK* tr = &clip->property_tracks[i];
        if (tr->child_path != YNAME_NONE) {
            sb_append(&sb, "\n[property child=\"%s\" component=\"%s\" field=\"%s\"]\n", yname_string(tr->child_path), yname_string(tr->component), yname_string(tr->property));
        } else {
            sb_append(&sb, "\n[property component=\"%s\" field=\"%s\"]\n", yname_string(tr->component), yname_string(tr->property));
        }
        if (tr->interp != YANIM_INTERP_LINEAR) sb_append(&sb, "interp = \"%s\"\n", yanim_interp_name(tr->interp));
        if (tr->value_type != YPROPERTY_TYPE_F32) sb_append(&sb, "type = \"%s\"\n", prop_type_name(tr->value_type));
        sb_append_keys(&sb, tr->interp, yanim_property_component_count(tr->value_type), tr->key_count, tr->times, tr->values, tr->easings);
    }

    for (u32 i = 0; i < clip->event_count; ++i) {
        const ANIMATION_EVENT* ev = &clip->events[i];
        sb_append(&sb, "\n[event name=\"%s\"]\n", ev->name);
        if (asset_id_is_valid(ev->sound)) {
            char sid[UUID_TEXT_SIZE];
            asset_id_to_string(ev->sound, sid);
            sb_append(&sb, "sound = \"%s\"\n", sid);
        }
        sb_append(&sb, "time = %.6g\n", (f64)ev->time);
        if (ev->volume != 1.0f) sb_append(&sb, "volume = %.6g\n", (f64)ev->volume);
    }

    if (sb.oom) {
        if (sb.data) yfree(sb.data);
        return 0;
    }
    if (out_length) *out_length = sb.len;
    return sb.data;
}

b8 yanim_clip_save(const YANIM_CLIP_ASSET* clip, const char* path) {
    if (!clip || !path) return false;
    u64 len = 0;
    char* text = yanim_clip_write(clip, &len);
    if (!text) return false;
    const b8 ok = filesystem_create_parent_folders(path) && filesystem_write_file(path, text, len);
    yfree(text);
    return ok;
}

YANIM_CLIP_ASSET* yanim_clip_from_skeleton_clip(const SKELETON* skeleton, const ANIMATION_CLIP* src, ASSET_ID id) {
    if (!skeleton || !src) return 0;
    YANIM_CLIP_ASSET* out = yallocate_aligned(sizeof(YANIM_CLIP_ASSET), 8, MEMORY_TAG_RESOURCE);
    if (!out) return 0;
    yzero_memory(out, sizeof(*out));
    out->id = id;
    out->revision = g_clip_revision++;
    out->duration = src->duration;
    snprintf(out->name, sizeof(out->name), "%s", src->name);

    if (src->channel_count) {
        out->skeletal_tracks = yallocate_aligned(sizeof(YANIM_SKELETAL_TRACK) * src->channel_count, 8, MEMORY_TAG_RESOURCE);
        if (!out->skeletal_tracks) {
            yanim_clip_destroy(out);
            return 0;
        }
        for (u32 i = 0; i < src->channel_count; ++i) {
            const ANIMATION_CHANNEL* ch = &src->channels[i];
            if (ch->joint >= skeleton->joint_count || !ch->key_count) continue;
            E_YANIM_INTERP interp = YANIM_INTERP_LINEAR;
            if (ch->interpolation == ANIMATION_INTERPOLATION_STEP) interp = YANIM_INTERP_STEP;
            else if (ch->interpolation == ANIMATION_INTERPOLATION_CUBIC) interp = YANIM_INTERP_HERMITE;
            const u32 comps = ch->path == ANIMATION_PATH_ROTATION ? 4U : 3U;
            const u32 stride = yanim_curve_key_stride(interp, comps);
            YANIM_SKELETAL_TRACK tr = {
                .joint = yname_create(skeleton->joints[ch->joint].name),
                .path = (E_ANIMATION_PATH)ch->path,
                .interp = interp,
                .key_count = ch->key_count,
                .times = yallocate_aligned(sizeof(f32) * ch->key_count, 4, MEMORY_TAG_RESOURCE),
                .values = yallocate_aligned(sizeof(f32) * (u64)ch->key_count * stride, 4, MEMORY_TAG_RESOURCE),
            };
            if (!tr.times || !tr.values) {
                if (tr.times) yfree(tr.times);
                if (tr.values) yfree(tr.values);
                yanim_clip_destroy(out);
                return 0;
            }
            memcpy(tr.times, ch->times, sizeof(f32) * ch->key_count);
            memcpy(tr.values, ch->values, sizeof(f32) * (u64)ch->key_count * stride);
            out->skeletal_tracks[out->skeletal_track_count++] = tr;
        }
    }
    if (src->event_count) {
        out->events = yallocate_aligned(sizeof(ANIMATION_EVENT) * src->event_count, 8, MEMORY_TAG_RESOURCE);
        if (!out->events) {
            yanim_clip_destroy(out);
            return 0;
        }
        memcpy(out->events, src->events, sizeof(ANIMATION_EVENT) * src->event_count);
        out->event_count = src->event_count;
    }
    return out;
}

b8 yanim_clip_to_skeleton_clip(const YANIM_CLIP_ASSET* src, const SKELETON* skeleton, ANIMATION_CLIP* out_clip) {
    if (!src || !skeleton || !out_clip) return false;
    animation_clip_init(out_clip, src->name);
    out_clip->duration = src->duration;

    if (src->skeletal_track_count) {
        out_clip->channels = yallocate_aligned(sizeof(ANIMATION_CHANNEL) * src->skeletal_track_count, 8, MEMORY_TAG_ARRAY);
        if (!out_clip->channels) return false;
        for (u32 i = 0; i < src->skeletal_track_count; ++i) {
            const YANIM_SKELETAL_TRACK* tr = &src->skeletal_tracks[i];
            const u32 joint = animation_joint_find(skeleton, yname_string(tr->joint));
            if (joint == INVALID_ID || !tr->key_count) continue;
            E_ANIMATION_INTERPOLATION interp = ANIMATION_INTERPOLATION_LINEAR;
            if (tr->interp == YANIM_INTERP_STEP) interp = ANIMATION_INTERPOLATION_STEP;
            else if (tr->interp == YANIM_INTERP_HERMITE || tr->interp == YANIM_INTERP_CUBIC_BEZIER) interp = ANIMATION_INTERPOLATION_CUBIC;
            const u32 comps = tr->path == ANIMATION_PATH_ROTATION ? 4U : 3U;
            const u32 stride = yanim_curve_key_stride(tr->interp, comps);
            ANIMATION_CHANNEL ch = {
                .joint = joint,
                .path = (u32)tr->path,
                .interpolation = (u32)interp,
                .key_count = tr->key_count,
                .times = yallocate_aligned(sizeof(f32) * tr->key_count, 4, MEMORY_TAG_ARRAY),
                .values = yallocate_aligned(sizeof(f32) * (u64)tr->key_count * stride, 4, MEMORY_TAG_ARRAY),
            };
            if (!ch.times || !ch.values) {
                if (ch.times) yfree(ch.times);
                if (ch.values) yfree(ch.values);
                animation_clip_free(out_clip);
                return false;
            }
            memcpy(ch.times, tr->times, sizeof(f32) * tr->key_count);
            memcpy(ch.values, tr->values, sizeof(f32) * (u64)tr->key_count * stride);
            out_clip->channels[out_clip->channel_count++] = ch;
        }
    }
    if (src->event_count) {
        out_clip->events = yallocate_aligned(sizeof(ANIMATION_EVENT) * src->event_count, 8, MEMORY_TAG_ARRAY);
        if (!out_clip->events) {
            animation_clip_free(out_clip);
            return false;
        }
        memcpy(out_clip->events, src->events, sizeof(ANIMATION_EVENT) * src->event_count);
        out_clip->event_count = src->event_count;
    }
    return true;
}
