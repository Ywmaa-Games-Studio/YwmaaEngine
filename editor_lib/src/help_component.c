#include "help_component.h"

#include <assets/asset_types.h>
#include <core/ymemory.h>
#include <core/yname.h>
#include <core/yreflect.h>

#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>

//START Writing
static void room_make(HELP_WRITER* writer, u64 length) {
    if (writer->length + length + 1 <= writer->capacity) return;
    u64 capacity = writer->capacity ? writer->capacity * 2 : 1024;
    while (capacity < writer->length + length + 1) capacity *= 2;
    writer->text = yreallocate(writer->text, writer->capacity, capacity, MEMORY_TAG_STRING);
    writer->capacity = capacity;
}

void help_write(HELP_WRITER* writer, const char* format, ...) {
    va_list arguments, again;
    va_start(arguments, format);
    va_copy(again, arguments);
    const int length = vsnprintf(0, 0, format, arguments);
    va_end(arguments);
    if (length >= 0) {
        room_make(writer, (u64)length);
        vsnprintf(writer->text + writer->length, (size_t)length + 1, format, again);
        writer->length += (u64)length;
    }
    va_end(again);
}

void help_write_plain(HELP_WRITER* writer, const char* text) {
    for (; *text; ++text) {
        if (*text == '\n') help_write(writer, " ");
        else help_write(writer, strchr("\\`*[]<|", *text) ? "\\%c" : "%c", *text);
    }
}
//END Writing

//START Types
static const char* asset_text(u32 type) {
    switch (type) {
        case ASSET_TYPE_MODEL: return "Model";
        case ASSET_TYPE_MATERIAL: return "Material";
        case ASSET_TYPE_SKY: return "Sky";
        case ASSET_TYPE_ANIM_GRAPH: return "Animation Graph";
        case ASSET_TYPE_SCENE: return "Scene";
        case ASSET_TYPE_TEXTURE: return "Texture";
        case ASSET_TYPE_SCRIPT: return "Script";
        default: return "Any asset";
    }
}

static void number_write(HELP_WRITER* writer, f64 value) {
    help_write(writer, "%.6g", value);
}

static void limits_write(HELP_WRITER* writer, const YPROPERTY_DESC* property) {
    if (property->min == 0.0 && property->max == 0.0) return;
    const b8 has_min = isfinite(property->min), has_max = isfinite(property->max);
    if (!has_min && !has_max) return;
    help_write(writer, has_min && has_max ? ", " : has_min ? ", at least " : ", at most ");
    if (has_min) number_write(writer, property->min);
    if (has_min && has_max) help_write(writer, " to ");
    if (has_max) number_write(writer, property->max);
}

static void values_write(HELP_WRITER* writer, const YPROPERTY_DESC* property) {
    for (u32 i = 0; i < property->value_count; ++i) help_write(writer, "%s`%s`", i ? ", " : " ", property->values[i].name);
}

static void type_write(HELP_WRITER* writer, const YPROPERTY_DESC* property) {
    switch (property->type) {
        case YPROPERTY_TYPE_BOOL: help_write(writer, "Yes or no"); break;
        case YPROPERTY_TYPE_I32:
        case YPROPERTY_TYPE_U32:
        case YPROPERTY_TYPE_I64:
        case YPROPERTY_TYPE_U64: help_write(writer, "Whole number"); limits_write(writer, property); break;
        case YPROPERTY_TYPE_F32:
        case YPROPERTY_TYPE_F64: help_write(writer, "Number"); limits_write(writer, property); break;
        case YPROPERTY_TYPE_VEC2: help_write(writer, "x, y"); limits_write(writer, property); break;
        case YPROPERTY_TYPE_VEC3: help_write(writer, "x, y, z"); limits_write(writer, property); break;
        case YPROPERTY_TYPE_VEC4: help_write(writer, "x, y, z, w"); limits_write(writer, property); break;
        case YPROPERTY_TYPE_QUAT: help_write(writer, "Rotation"); break;
        case YPROPERTY_TYPE_COLOR: help_write(writer, "Color"); break;
        case YPROPERTY_TYPE_STRING: help_write(writer, "Text, up to %u bytes", property->size - 1); break;
        case YPROPERTY_TYPE_YNAME: help_write(writer, "Name"); break;
        case YPROPERTY_TYPE_ASSET_ID: help_write(writer, "%s", asset_text(property->asset_type)); break;
        case YPROPERTY_TYPE_ENTITY_HANDLE: help_write(writer, "Entity"); break;
        case YPROPERTY_TYPE_ENUM: help_write(writer, "One of"); values_write(writer, property); break;
        case YPROPERTY_TYPE_FLAGS: help_write(writer, "Any of"); values_write(writer, property); break;
        case YPROPERTY_TYPE_STRUCT: help_write(writer, "Group"); break;
        case YPROPERTY_TYPE_ARRAY:
        case YPROPERTY_TYPE_LIST:
            help_write(writer, property->type == YPROPERTY_TYPE_LIST ? "List, up to %u: " : "%u times: ", yproperty_item_capacity(property));
            type_write(writer, property->element);
            break;
        default: break;
    }
}
//END Types

//START Values
static void value_write(HELP_WRITER* writer, const YPROPERTY_DESC* property, const void* value) {
    const f32* numbers = value;
    u32 count = 0;
    switch (property->type) {
        case YPROPERTY_TYPE_BOOL: help_write(writer, *(const b8*)value ? "yes" : "no"); return;
        case YPROPERTY_TYPE_I32: help_write(writer, "%d", *(const i32*)value); return;
        case YPROPERTY_TYPE_U32: help_write(writer, "%u", *(const u32*)value); return;
        case YPROPERTY_TYPE_I64: help_write(writer, "%lld", *(const i64*)value); return;
        case YPROPERTY_TYPE_U64: help_write(writer, "%llu", *(const u64*)value); return;
        case YPROPERTY_TYPE_F64: number_write(writer, *(const f64*)value); return;
        case YPROPERTY_TYPE_F32: count = 1; break;
        case YPROPERTY_TYPE_VEC2: count = 2; break;
        case YPROPERTY_TYPE_VEC3: count = 3; break;
        case YPROPERTY_TYPE_VEC4:
        case YPROPERTY_TYPE_COLOR: count = 4; break;
        case YPROPERTY_TYPE_QUAT:
            if (numbers[0] == 0.0f && numbers[1] == 0.0f && numbers[2] == 0.0f) {
                help_write(writer, "not turned");
                return;
            }
            count = 4;
            break;
        case YPROPERTY_TYPE_STRING:
            if (*(const char*)value) help_write_plain(writer, value);
            else help_write(writer, "empty");
            return;
        case YPROPERTY_TYPE_YNAME: {
            const char* text = *(const yname*)value == YNAME_NONE ? "" : yname_string(*(const yname*)value);
            if (text[0]) help_write_plain(writer, text);
            else help_write(writer, "empty");
            return;
        }
        case YPROPERTY_TYPE_ASSET_ID: help_write(writer, asset_id_is_valid(*(const ASSET_ID*)value) ? "an asset" : "none"); return;
        case YPROPERTY_TYPE_ENTITY_HANDLE: help_write(writer, "none"); return;
        case YPROPERTY_TYPE_ENUM: {
            const YENUM_VALUE* entry = yproperty_value_of(property, yproperty_number_get(property, value));
            if (entry) help_write(writer, "`%s`", entry->name);
            return;
        }
        case YPROPERTY_TYPE_FLAGS: {
            const i64 number = yproperty_number_get(property, value);
            const char* between = "";
            for (u32 i = 0; i < property->value_count; ++i) {
                const i64 bits = property->values[i].value;
                if (!bits || (number & bits) != bits) continue;
                help_write(writer, "%s`%s`", between, property->values[i].name);
                between = ", ";
            }
            if (!between[0]) help_write(writer, "none");
            return;
        }
        case YPROPERTY_TYPE_LIST: help_write(writer, yproperty_item_count(property, value) ? "%u items" : "empty", yproperty_item_count(property, value)); return;
        default: return;
    }
    for (u32 i = 0; i < count; ++i) {
        if (i) help_write(writer, ", ");
        number_write(writer, (f64)numbers[i]);
    }
}
//END Values

static void properties_write(HELP_WRITER* writer, const YSTRUCT_DESC* desc, const char* before, u32 depth) {
    for (u32 i = 0; i < desc->property_count; ++i) {
        const YPROPERTY_DESC* property = &desc->properties[i];
        help_write(writer, "| `%s%s`", before, property->name);
        if (property->label) {
            help_write(writer, " (");
            help_write_plain(writer, property->label);
            help_write(writer, ")");
        }
        help_write(writer, " | ");
        type_write(writer, property);
        help_write(writer, " | ");
        value_write(writer, property, yproperty_default(property, desc));
        help_write(writer, " | ");
        if (property->tooltip) help_write_plain(writer, property->tooltip);
        const char* note = !(property->flags & YPROP_INSPECT) ? "Not in the Inspector." : (property->flags & YPROP_READONLY) ? "The Inspector only shows it." : 0;
        if (note) help_write(writer, "%s%s", property->tooltip ? ". " : "", note);
        help_write(writer, " |\n");
        // What is in a group, or in each item of a list.
        const YPROPERTY_DESC* inner = property;
        while (inner->type == YPROPERTY_TYPE_LIST || inner->type == YPROPERTY_TYPE_ARRAY) inner = inner->element;
        char name[256];
        if (inner->type != YPROPERTY_TYPE_STRUCT || depth > 4 || snprintf(name, sizeof(name), "%s%s.", before, property->name) >= (int)sizeof(name)) continue;
        properties_write(writer, inner->structure, name, depth + 1);
    }
}

b8 help_component_is_shown(const COMPONENT_DESC* desc) {
    return desc && !(desc->flags & COMP_FLAG_SPARSE_TAG) && (!desc->size || desc->properties);
}

void help_component_write(HELP_WRITER* writer, const COMPONENT_DESC* desc, const char* owner, const char* in_code) {
    help_write(writer, "# ");
    help_write_plain(writer, desc->name);
    help_write(writer, "\n\n*%s*\n", owner);
    if (desc->description) {
        help_write(writer, "\n");
        help_write_plain(writer, desc->description);
        help_write(writer, "\n");
    }
    if (!desc->size) {
        help_write(writer, "\nA tag: it has no properties. An entity has it or not.\n");
    } else if (desc->properties && desc->properties->property_count) {
        help_write(writer, "\n## Properties\n\n| Property | What it is | Default | What it does |\n|---|---|---|---|\n");
        properties_write(writer, desc->properties, "", 0);
    }
    if (in_code) help_write(writer, "\n## In code\n\n%s\n", in_code);
}
