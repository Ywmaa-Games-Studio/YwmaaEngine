#include "yreflect.h"

#include "core/logger.h"

#include <math.h>
#include <string.h>

#define MAX_DEPTH 8  // Structs and arrays in each other.
#define MAX_VECTOR 4

STATIC_ASSERT(sizeof(b8) == 1, "A bool is read as a byte");
STATIC_ASSERT(sizeof(Vector2) == 8 && sizeof(Vector3) == 12 && sizeof(Vector4) == 16, "Vectors are read as floats");
STATIC_ASSERT(sizeof(ASSET_ID) == 16, "ASSET_IDs are compared as two numbers");

// As many bytes as a type always has, 0 if that differs.
static const u8 type_sizes[YPROPERTY_TYPE_COUNT] = {
    [YPROPERTY_TYPE_BOOL] = 1,
    [YPROPERTY_TYPE_I32] = 4,
    [YPROPERTY_TYPE_U32] = 4,
    [YPROPERTY_TYPE_I64] = 8,
    [YPROPERTY_TYPE_U64] = 8,
    [YPROPERTY_TYPE_F32] = 4,
    [YPROPERTY_TYPE_F64] = 8,
    [YPROPERTY_TYPE_VEC2] = 8,
    [YPROPERTY_TYPE_VEC3] = 12,
    [YPROPERTY_TYPE_VEC4] = 16,
    [YPROPERTY_TYPE_QUAT] = 16,
    [YPROPERTY_TYPE_COLOR] = 16,
    [YPROPERTY_TYPE_YNAME] = 8,
    [YPROPERTY_TYPE_ASSET_ID] = 16,
    [YPROPERTY_TYPE_ENTITY_HANDLE] = 8,
};

static b8 has_items(const YPROPERTY_DESC* property) {
    return property->type == YPROPERTY_TYPE_ARRAY || property->type == YPROPERTY_TYPE_LIST;
}

static b8 has_values(const YPROPERTY_DESC* property) {
    return property->type == YPROPERTY_TYPE_ENUM || property->type == YPROPERTY_TYPE_FLAGS;
}

static b8 name_is(const char* text, yname name) {
    return text && text[0] && yname_hash(text) == name;
}

static b8 text_equals(const char* a, const char* b) {
    return a && b && a[0] && strcmp(a, b) == 0;
}

// ---- Checking tables ----

static const char* struct_problem(const YSTRUCT_DESC* desc, u32 depth, const char** out_property);

static const char* values_problem(const YPROPERTY_DESC* property) {
    if (property->size != 1 && property->size != 2 && property->size != 4 && property->size != 8) return "isn't an integer";
    if (!property->values || !property->value_count) return "has no table of values";
    for (u32 i = 0; i < property->value_count; ++i) {
        const char* name = property->values[i].name;
        if (!name || !name[0]) return "has a value without a name";
        for (u32 k = 0; k < i; ++k) {
            if (yname_hash(property->values[k].name) == yname_hash(name)) return "has two values with the same name";
        }
    }
    return 0;
}

static const char* property_problem(const YPROPERTY_DESC* property, u32 struct_size, u32 depth, const char** out_property) {
    *out_property = property->name && property->name[0] ? property->name : "?";
    if (!property->name || !property->name[0]) return "has no name";
    if (depth >= MAX_DEPTH) return "is too deep in other structs";
    if (property->type <= YPROPERTY_TYPE_NONE || property->type >= YPROPERTY_TYPE_COUNT) return "has no type";
    if (!property->size || property->offset > struct_size || property->size > struct_size - property->offset) return "isn't inside its struct";
    if (type_sizes[property->type] && property->size != type_sizes[property->type]) return "has the wrong size for its type";
    if (has_values(property)) return values_problem(property);
    if (property->type == YPROPERTY_TYPE_STRUCT) {
        if (!property->structure) return "has no table for its struct";
        if (property->structure->size != property->size) return "has the table of another struct";
        return struct_problem(property->structure, depth + 1, out_property);
    }
    if (!has_items(property)) return 0;
    const YPROPERTY_DESC* element = property->element;
    if (!element) return "has no line for its first item";
    if (element->offset < property->offset || element->offset - property->offset > property->size) return "has the line of another field for its items";
    const u32 before = element->offset - property->offset;
    const char* problem = property_problem(element, struct_size, depth + 1, out_property);
    if (problem) return problem;
    *out_property = property->name;
    if (property->type == YPROPERTY_TYPE_ARRAY) return before || property->size % element->size ? "has the line of another field for its items" : 0;
    if (property->size < sizeof(u32) || property->count_offset > property->size - sizeof(u32) || (property->size - before) < element->size) return "isn't a YLIST";
    // There can be padding between and after them, but the count isn't in the items.
    const u32 end = before + yproperty_item_capacity(property) * element->size;
    return property->count_offset + sizeof(u32) > before && property->count_offset < end ? "isn't a YLIST" : 0;
}

static const char* struct_problem(const YSTRUCT_DESC* desc, u32 depth, const char** out_property) {
    *out_property = "the table";
    if (!desc->size || !desc->default_value || (desc->property_count && !desc->properties)) return "isn't complete";
    if (!desc->alignment || (desc->alignment & (desc->alignment - 1)) || desc->size % desc->alignment) return "has a wrong alignment";
    for (u32 i = 0; i < desc->property_count; ++i) {
        const char* problem = property_problem(&desc->properties[i], desc->size, depth, out_property);
        if (problem) return problem;
        for (u32 k = 0; k < i; ++k) {
            // Two names with the same number would be as bad as the same name.
            if (yname_hash(desc->properties[k].name) == yname_hash(desc->properties[i].name)) return "is there twice";
        }
    }
    return 0;
}

b8 ystruct_check(const YSTRUCT_DESC* desc) {
    const char* property = "";
    const char* problem = struct_problem(desc, 0, &property);
    if (problem) PRINT_ERROR("The property table of '%s' is wrong: '%s' %s.", desc->name ? desc->name : "?", property, problem);
    return !problem;
}

const YPROPERTY_DESC* ystruct_property_find(const YSTRUCT_DESC* desc, yname name) {
    for (u32 i = 0; i < desc->property_count; ++i) {
        if (name_is(desc->properties[i].name, name)) return &desc->properties[i];
    }
    for (u32 i = 0; i < desc->property_count; ++i) {
        if (name_is(desc->properties[i].old_name, name)) return &desc->properties[i];
    }
    return 0;
}

// ---- Values ----

static u32 text_length(const char* text, u32 size) {
    const char* end = memchr(text, 0, size);
    return end ? (u32)(end - text) : size;
}

// How much of a text fits, without cutting a UTF-8 character.
static u32 text_fit(const char* text, u32 length, u32 size) {
    if (length < size) return length;
    length = size - 1;
    while (length && ((u8)text[length] & 0xC0) == 0x80) --length;
    return length;
}

static b8 text_write(char* place, u32 size, const char* text, u32 length) {
    const u32 fits = text_fit(text, length, size);
    memmove(place, text, fits);
    memset(place + fits, 0, size - fits);
    return fits == length;
}

static u32 float_count(E_YPROPERTY_TYPE type) {
    switch (type) {
        case YPROPERTY_TYPE_F32: return 1;
        case YPROPERTY_TYPE_VEC2: return 2;
        case YPROPERTY_TYPE_VEC3: return 3;
        case YPROPERTY_TYPE_VEC4:
        case YPROPERTY_TYPE_QUAT:
        case YPROPERTY_TYPE_COLOR: return 4;
        default: return 0;
    }
}

static b8 number_equals(f64 a, f64 b) {
    return a == b || (isnan(a) && isnan(b));
}

u32 yproperty_item_count(const YPROPERTY_DESC* property, const void* value) {
    const u32 capacity = yproperty_item_capacity(property);
    if (property->type != YPROPERTY_TYPE_LIST) return capacity;
    u32 count;
    memcpy(&count, (const u8*)value + property->count_offset, sizeof(count));
    return count < capacity ? count : capacity;
}

b8 ystruct_equals(const YSTRUCT_DESC* desc, const void* a, const void* b) {
    for (u32 i = 0; i < desc->property_count; ++i) {
        const YPROPERTY_DESC* property = &desc->properties[i];
        if (!yproperty_equals(property, yproperty_get(property, a), yproperty_get(property, b))) return false;
    }
    return true;
}

b8 yproperty_equals(const YPROPERTY_DESC* property, const void* value_a, const void* value_b) {
    const u32 floats = float_count(property->type);
    if (floats) {
        f32 a[MAX_VECTOR], b[MAX_VECTOR];
        memcpy(a, value_a, property->size);
        memcpy(b, value_b, property->size);
        for (u32 i = 0; i < floats; ++i) {
            if (!number_equals(a[i], b[i])) return false;
        }
        return true;
    }
    switch (property->type) {
        case YPROPERTY_TYPE_F64: {
            f64 a, b;
            memcpy(&a, value_a, sizeof(a));
            memcpy(&b, value_b, sizeof(b));
            return number_equals(a, b);
        }
        case YPROPERTY_TYPE_BOOL: return !*(const u8*)value_a == !*(const u8*)value_b;
        case YPROPERTY_TYPE_STRING: {
            const u32 length = text_length(value_a, property->size);
            return length == text_length(value_b, property->size) && memcmp(value_a, value_b, length) == 0;
        }
        case YPROPERTY_TYPE_ENTITY_HANDLE: {
            u32 a[2], b[2];  // Index and generation. Without a generation there is no entity.
            memcpy(a, value_a, sizeof(a));
            memcpy(b, value_b, sizeof(b));
            return a[1] == b[1] && (a[0] == b[0] || !a[1]);
        }
        case YPROPERTY_TYPE_STRUCT: return ystruct_equals(property->structure, value_a, value_b);
        case YPROPERTY_TYPE_ARRAY:
        case YPROPERTY_TYPE_LIST: {
            const u32 count = yproperty_item_count(property, value_a);
            if (count != yproperty_item_count(property, value_b)) return false;
            for (u32 i = 0; i < count; ++i) {
                if (!yproperty_equals(property->element, yproperty_item(property, value_a, i), yproperty_item(property, value_b, i))) return false;
            }
            return true;
        }
        default: return memcmp(value_a, value_b, property->size) == 0;  // Whole numbers without padding.
    }
}

static void value_copy(const YPROPERTY_DESC* property, void* place, const void* value) {
    if (place == value) return;
    if (property->type == YPROPERTY_TYPE_STRING) {
        text_write(place, property->size, value, text_length(value, property->size));
    } else if (property->type == YPROPERTY_TYPE_BOOL) {
        *(u8*)place = *(const u8*)value != 0;
    } else if (property->type == YPROPERTY_TYPE_STRUCT) {
        for (u32 i = 0; i < property->structure->property_count; ++i) {
            const YPROPERTY_DESC* part = &property->structure->properties[i];
            value_copy(part, (u8*)place + part->offset, yproperty_get(part, value));
        }
    } else if (has_items(property)) {
        const u32 count = yproperty_item_count(property, value);
        for (u32 i = 0; i < count; ++i) value_copy(property->element, (void*)yproperty_item(property, place, i), yproperty_item(property, value, i));
        if (property->type == YPROPERTY_TYPE_LIST) {
            memset((void*)yproperty_item(property, place, count), 0, (size_t)(yproperty_item_capacity(property) - count) * property->element->size);
            memcpy((u8*)place + property->count_offset, &count, sizeof(count));
        }
    } else {
        memcpy(place, value, property->size);
    }
}

void yproperty_set(const YPROPERTY_DESC* property, void* structure, const void* value) {
    value_copy(property, (u8*)structure + property->offset, value);
}

b8 yproperty_string_set(const YPROPERTY_DESC* property, void* structure, const char* text) {
    if (property->type != YPROPERTY_TYPE_STRING) return false;
    return text_write((char*)structure + property->offset, property->size, text ? text : "", text ? (u32)strlen(text) : 0);
}

// ---- Enums and flags ----

// The bits an integer of this size has.
static u64 size_mask(u32 size) {
    return size >= 8 ? ~0ULL : (1ULL << (size * 8)) - 1;
}

static u64 bits_get(const void* value, u32 size) {
    switch (size) {
        case 1: return *(const u8*)value;
        case 2: { u16 bits; memcpy(&bits, value, sizeof(bits)); return bits; }
        case 4: { u32 bits; memcpy(&bits, value, sizeof(bits)); return bits; }
        default: { u64 bits; memcpy(&bits, value, sizeof(bits)); return bits; }
    }
}

static void bits_set(void* place, u32 size, u64 number) {
    switch (size) {
        case 1: { const u8 bits = (u8)number; memcpy(place, &bits, sizeof(bits)); break; }
        case 2: { const u16 bits = (u16)number; memcpy(place, &bits, sizeof(bits)); break; }
        case 4: { const u32 bits = (u32)number; memcpy(place, &bits, sizeof(bits)); break; }
        default: memcpy(place, &number, sizeof(number)); break;
    }
}

const YENUM_VALUE* yproperty_value_of(const YPROPERTY_DESC* property, i64 number) {
    const u64 mask = size_mask(property->size);
    for (u32 i = 0; i < property->value_count; ++i) {
        // The same -1 can come from a signed and an unsigned enum.
        if (((u64)property->values[i].value & mask) == ((u64)number & mask)) return &property->values[i];
    }
    return 0;
}

const YENUM_VALUE* yproperty_value_find(const YPROPERTY_DESC* property, yname name) {
    for (u32 i = 0; i < property->value_count; ++i) {
        if (name_is(property->values[i].name, name)) return &property->values[i];
    }
    for (u32 i = 0; i < property->value_count; ++i) {
        if (name_is(property->values[i].old_name, name)) return &property->values[i];
    }
    return 0;
}

i64 yproperty_number_get(const YPROPERTY_DESC* property, const void* value) {
    const u64 bits = bits_get(value, property->size);
    // As the table has it, so that a negative value stays negative.
    const YENUM_VALUE* known = property->type == YPROPERTY_TYPE_ENUM ? yproperty_value_of(property, (i64)bits) : 0;
    return known ? known->value : (i64)bits;
}

void yproperty_number_set(const YPROPERTY_DESC* property, void* structure, i64 number) {
    bits_set((u8*)structure + property->offset, property->size, (u64)number);
}

// ---- Copying tables ----

// Goes through a table twice: first without a block, to count, and then to fill it.
typedef struct TABLE_COPY {
    u8* block;
    u64 used;
    u64 alignment;  // What the block needs.
} TABLE_COPY;

static void* copy_bytes(TABLE_COPY* copy, const void* source, u64 size, u64 alignment) {
    copy->used = get_aligned(copy->used, alignment);
    if (alignment > copy->alignment) copy->alignment = alignment;
    void* place = copy->block ? copy->block + copy->used : 0;
    if (place && size) memcpy(place, source, size);
    copy->used += size;
    return place;
}

static const char* copy_text(TABLE_COPY* copy, const char* text) {
    return text ? copy_bytes(copy, text, strlen(text) + 1, 1) : 0;
}

static YSTRUCT_DESC* copy_struct(TABLE_COPY* copy, const YSTRUCT_DESC* source);

static YPROPERTY_DESC* copy_properties(TABLE_COPY* copy, const YPROPERTY_DESC* source, u32 count) {
    YPROPERTY_DESC* properties = copy_bytes(copy, source, (u64)count * sizeof(*source), _Alignof(YPROPERTY_DESC));
    for (u32 i = 0; i < count; ++i) {
        YPROPERTY_DESC property = source[i];
        property.name = copy_text(copy, source[i].name);
        property.old_name = copy_text(copy, source[i].old_name);
        property.label = copy_text(copy, source[i].label);
        property.tooltip = copy_text(copy, source[i].tooltip);
        property.values = 0;
        property.structure = 0;
        property.element = 0;
        // Only what the type uses: ystruct_check hasn't looked at the rest.
        if (has_values(&source[i])) {
            YENUM_VALUE* values = copy_bytes(copy, source[i].values, (u64)source[i].value_count * sizeof(*values), _Alignof(YENUM_VALUE));
            for (u32 k = 0; k < source[i].value_count; ++k) {
                YENUM_VALUE value = source[i].values[k];
                value.name = copy_text(copy, value.name);
                value.old_name = copy_text(copy, value.old_name);
                value.label = copy_text(copy, value.label);
                if (values) values[k] = value;
            }
            property.values = values;
        } else {
            property.value_count = 0;
        }
        if (source[i].type == YPROPERTY_TYPE_STRUCT) property.structure = copy_struct(copy, source[i].structure);
        if (has_items(&source[i])) property.element = copy_properties(copy, source[i].element, 1);
        if (properties) properties[i] = property;
    }
    return properties;
}

static YSTRUCT_DESC* copy_struct(TABLE_COPY* copy, const YSTRUCT_DESC* source) {
    YSTRUCT_DESC* desc = copy_bytes(copy, source, sizeof(*source), _Alignof(YSTRUCT_DESC));
    const char* name = copy_text(copy, source->name);
    const void* default_value = copy_bytes(copy, source->default_value, source->size, source->alignment);
    const YPROPERTY_DESC* properties = copy_properties(copy, source->properties, source->property_count);
    if (desc) {
        desc->name = name;
        desc->default_value = default_value;
        desc->properties = properties;
    }
    return desc;
}

YSTRUCT_DESC* ystruct_copy(const YSTRUCT_DESC* desc, const ALLOCATOR* allocator, u8 memory_tag, u64* out_size) {
    TABLE_COPY copy = {0};
    copy_struct(&copy, desc);
    *out_size = copy.used;
    copy = (TABLE_COPY){.block = allocator_allocate(allocator, copy.used, copy.alignment, memory_tag)};
    return copy.block ? copy_struct(&copy, desc) : 0;
}

void ystruct_free(YSTRUCT_DESC* copy, const ALLOCATOR* allocator, u64 size) {
    if (copy) allocator_free(allocator, copy, size);
}

// ---- Other versions of a struct ----

static b8 values_are_same(const YPROPERTY_DESC* old_property, const YPROPERTY_DESC* new_property) {
    const u64 mask = size_mask(old_property->size);
    for (u32 i = 0; i < old_property->value_count; ++i) {
        const YENUM_VALUE* value = &old_property->values[i];
        const YENUM_VALUE* found = yproperty_value_find(new_property, yname_hash(value->name));
        if (!found || ((u64)found->value & mask) != ((u64)value->value & mask)) return false;
    }
    return true;
}

static b8 property_is_same(const YPROPERTY_DESC* old_property, const YPROPERTY_DESC* new_property) {
    if (old_property->type != new_property->type || old_property->offset != new_property->offset || old_property->size != new_property->size) return false;
    if (has_values(old_property)) return values_are_same(old_property, new_property);
    if (old_property->type == YPROPERTY_TYPE_STRUCT) return ystruct_is_same(old_property->structure, new_property->structure);
    return !has_items(old_property) || (old_property->count_offset == new_property->count_offset && property_is_same(old_property->element, new_property->element));
}

// What a property of the new table was in the old one.
static const YPROPERTY_DESC* old_property_find(const YSTRUCT_DESC* old_desc, const YPROPERTY_DESC* property) {
    for (u32 i = 0; i < old_desc->property_count; ++i) {
        if (text_equals(old_desc->properties[i].name, property->name)) return &old_desc->properties[i];
    }
    for (u32 i = 0; i < old_desc->property_count; ++i) {
        if (text_equals(old_desc->properties[i].name, property->old_name)) return &old_desc->properties[i];
    }
    return 0;
}

b8 ystruct_is_same(const YSTRUCT_DESC* old_desc, const YSTRUCT_DESC* new_desc) {
    if (old_desc->size != new_desc->size || old_desc->alignment != new_desc->alignment) return false;
    for (u32 i = 0; i < new_desc->property_count; ++i) {
        const YPROPERTY_DESC* old_property = old_property_find(old_desc, &new_desc->properties[i]);
        if (!old_property || !property_is_same(old_property, &new_desc->properties[i])) return false;
    }
    return true;
}

typedef struct NUMBER {
    f64 real;
    u64 bits;  // Of a whole number, negative ones as an i64.
    b8 is_real;
    b8 is_negative;
} NUMBER;

static b8 number_read(const YPROPERTY_DESC* property, const void* value, NUMBER* out) {
    *out = (NUMBER){0};
    switch (property->type) {
        case YPROPERTY_TYPE_BOOL: out->bits = *(const u8*)value != 0; return true;
        case YPROPERTY_TYPE_U32:
        case YPROPERTY_TYPE_U64: out->bits = bits_get(value, property->size); return true;
        case YPROPERTY_TYPE_I32: out->bits = (u64)(i64)(i32)(u32)bits_get(value, 4); break;
        case YPROPERTY_TYPE_I64: out->bits = bits_get(value, 8); break;
        case YPROPERTY_TYPE_ENUM:
        case YPROPERTY_TYPE_FLAGS: {
            out->bits = (u64)yproperty_number_get(property, value);
            // Only a value that is negative in the table is.
            const YENUM_VALUE* known = property->type == YPROPERTY_TYPE_ENUM ? yproperty_value_of(property, (i64)out->bits) : 0;
            out->is_negative = known && known->value < 0;
            return true;
        }
        case YPROPERTY_TYPE_F32: {
            f32 real;
            memcpy(&real, value, sizeof(real));
            out->real = real;
            out->is_real = true;
            return true;
        }
        case YPROPERTY_TYPE_F64:
            memcpy(&out->real, value, sizeof(out->real));
            out->is_real = true;
            return true;
        default: return false;
    }
    out->is_negative = (i64)out->bits < 0;
    return true;
}

// The nearest whole number from lowest to highest.
static u64 number_whole(const NUMBER* number, i64 lowest, u64 highest) {
    if (number->is_real) {
        if (number->real <= (f64)lowest) return (u64)lowest;
        if (number->real >= (f64)highest) return highest;
        const f64 rounded = round(number->real);
        return rounded < 0 ? (u64)(i64)rounded : (u64)rounded;
    }
    if (number->is_negative) return (i64)number->bits < lowest ? (u64)lowest : number->bits;
    return number->bits > highest ? highest : number->bits;
}

static b8 number_write(const YPROPERTY_DESC* property, void* place, const NUMBER* number) {
    const b8 is_nan = number->is_real && isnan(number->real);
    const f64 real = number->is_real ? number->real : (number->is_negative ? (f64)(i64)number->bits : (f64)number->bits);
    switch (property->type) {
        case YPROPERTY_TYPE_F32: {
            const f32 narrow = (f32)real;
            memcpy(place, &narrow, sizeof(narrow));
            return true;
        }
        case YPROPERTY_TYPE_F64: memcpy(place, &real, sizeof(real)); return true;
        default: break;
    }
    if (is_nan) return false;
    switch (property->type) {
        case YPROPERTY_TYPE_BOOL: *(u8*)place = number->is_real ? number->real != 0 : number->bits != 0; return true;
        case YPROPERTY_TYPE_I32: bits_set(place, 4, number_whole(number, -2147483647LL - 1, 2147483647ULL)); return true;
        case YPROPERTY_TYPE_U32: bits_set(place, 4, number_whole(number, 0, 0xFFFFFFFFULL)); return true;
        case YPROPERTY_TYPE_I64: bits_set(place, 8, number_whole(number, -9223372036854775807LL - 1, 9223372036854775807ULL)); return true;
        case YPROPERTY_TYPE_U64: bits_set(place, 8, number_whole(number, 0, ~0ULL)); return true;
        case YPROPERTY_TYPE_ENUM:
            if (number->is_real || !yproperty_value_of(property, (i64)number->bits)) return false;
            bits_set(place, property->size, number->bits);
            return true;
        case YPROPERTY_TYPE_FLAGS:
            if (number->is_real) return false;
            bits_set(place, property->size, number->bits);
            return true;
        default: return false;
    }
}

static const YENUM_VALUE* new_value_find(const YENUM_VALUE* old_value, const YPROPERTY_DESC* new_property) {
    return yproperty_value_find(new_property, yname_hash(old_value->name));
}

static void enum_convert(const YPROPERTY_DESC* old_property, const void* old_value, const YPROPERTY_DESC* new_property, void* place) {
    const u64 bits = bits_get(old_value, old_property->size);
    const YENUM_VALUE* known = yproperty_value_of(old_property, (i64)bits);
    // Without a name, the number is all there is.
    const YENUM_VALUE* found = known ? new_value_find(known, new_property) : 0;
    if (known && !found) return;
    bits_set(place, new_property->size, found ? (u64)found->value : bits);
}

static void flags_convert(const YPROPERTY_DESC* old_property, const void* old_value, const YPROPERTY_DESC* new_property, void* place) {
    const u64 bits = bits_get(old_value, old_property->size), mask = size_mask(old_property->size);
    u64 left = bits, result = 0;
    // Single bits first. Names for several at once, such as "all", only count for what no other name covers.
    for (u32 pass = 0; pass < 2; ++pass) {
        const u64 before = left;
        for (u32 i = 0; i < old_property->value_count; ++i) {
            const u64 flag = (u64)old_property->values[i].value & mask;
            if (!flag || (bits & flag) != flag || !(before & flag) || ((flag & (flag - 1)) != 0) != pass) continue;
            const YENUM_VALUE* found = new_value_find(&old_property->values[i], new_property);
            if (found) result |= (u64)found->value;
            left &= ~flag;
        }
    }
    bits_set(place, new_property->size, result | left);
}

// The place has its default already, which stays if the value doesn't fit there.
static void value_convert(const YPROPERTY_DESC* old_property, const void* old_value, const YPROPERTY_DESC* new_property, void* place);

static void properties_convert(const YSTRUCT_DESC* old_desc, const void* old_struct, const YSTRUCT_DESC* new_desc, void* new_struct) {
    for (u32 i = 0; i < new_desc->property_count; ++i) {
        const YPROPERTY_DESC* property = &new_desc->properties[i];
        const YPROPERTY_DESC* old_property = old_property_find(old_desc, property);
        if (old_property) value_convert(old_property, yproperty_get(old_property, old_struct), property, (u8*)new_struct + property->offset);
    }
}

static b8 is_number(E_YPROPERTY_TYPE type) {
    return (type >= YPROPERTY_TYPE_BOOL && type <= YPROPERTY_TYPE_F64) || type == YPROPERTY_TYPE_ENUM || type == YPROPERTY_TYPE_FLAGS;
}

static b8 can_convert(const YPROPERTY_DESC* old_property, const YPROPERTY_DESC* new_property) {
    const E_YPROPERTY_TYPE old_type = old_property->type, new_type = new_property->type;
    if (has_items(old_property) && has_items(new_property)) return can_convert(old_property->element, new_property->element);
    if (old_type == new_type) return true;
    if (is_number(old_type) && is_number(new_type)) return !has_values(new_property) || (old_type != YPROPERTY_TYPE_F32 && old_type != YPROPERTY_TYPE_F64);
    // Vectors keep the numbers both have. But a rotation is no colour, and three quarters of one are none.
    if (float_count(old_type) < 2 || float_count(new_type) < 2) return false;
    if (old_type == YPROPERTY_TYPE_QUAT) return new_type == YPROPERTY_TYPE_VEC4;
    return new_type != YPROPERTY_TYPE_QUAT || old_type == YPROPERTY_TYPE_VEC4;
}

static void items_convert(const YPROPERTY_DESC* old_property, const void* old_value, const YPROPERTY_DESC* new_property, void* place) {
    const YPROPERTY_DESC* element = new_property->element;
    const u32 capacity = yproperty_item_capacity(new_property);
    const u32 old_count = yproperty_item_count(old_property, old_value);
    const u32 count = old_count < capacity ? old_count : capacity;
    const b8 is_list = new_property->type == YPROPERTY_TYPE_LIST;
    if (is_list) {
        memset((void*)yproperty_item(new_property, place, 0), 0, (size_t)capacity * element->size);
        memcpy((u8*)place + new_property->count_offset, &count, sizeof(count));
    }
    for (u32 i = 0; i < count; ++i) {
        void* item = (void*)yproperty_item(new_property, place, i);
        if (is_list && element->type == YPROPERTY_TYPE_STRUCT) memcpy(item, element->structure->default_value, element->size);
        value_convert(old_property->element, yproperty_item(old_property, old_value, i), element, item);
    }
}

static void value_convert(const YPROPERTY_DESC* old_property, const void* old_value, const YPROPERTY_DESC* new_property, void* place) {
    const E_YPROPERTY_TYPE old_type = old_property->type, new_type = new_property->type;
    if (!can_convert(old_property, new_property)) return;
    if (has_items(old_property)) {
        items_convert(old_property, old_value, new_property, place);
    } else if (old_type == YPROPERTY_TYPE_STRING) {
        text_write(place, new_property->size, old_value, text_length(old_value, old_property->size));
    } else if (old_type == YPROPERTY_TYPE_STRUCT) {
        properties_convert(old_property->structure, old_value, new_property->structure, place);
    } else if (old_type == YPROPERTY_TYPE_ENUM && new_type == YPROPERTY_TYPE_ENUM) {
        enum_convert(old_property, old_value, new_property, place);
    } else if (old_type == YPROPERTY_TYPE_FLAGS && new_type == YPROPERTY_TYPE_FLAGS) {
        flags_convert(old_property, old_value, new_property, place);
    } else if (old_type == new_type) {
        value_copy(new_property, place, old_value);
    } else if (float_count(old_type) > 1) {
        memcpy(place, old_value, old_property->size < new_property->size ? old_property->size : new_property->size);
    } else {
        NUMBER number;
        if (number_read(old_property, old_value, &number)) number_write(new_property, place, &number);
    }
}

void ystruct_convert(const YSTRUCT_DESC* old_desc, const void* old_struct, const YSTRUCT_DESC* new_desc, void* new_struct) {
    memcpy(new_struct, new_desc->default_value, new_desc->size);
    properties_convert(old_desc, old_struct, new_desc, new_struct);
}

const YPROPERTY_DESC* ystruct_convert_source(const YSTRUCT_DESC* old_desc, const YPROPERTY_DESC* new_property) {
    const YPROPERTY_DESC* old_property = old_property_find(old_desc, new_property);
    return old_property && can_convert(old_property, new_property) ? old_property : 0;
}

void ystruct_convert_log(const YSTRUCT_DESC* old_desc, const YSTRUCT_DESC* new_desc, const char* name) {
    for (u32 i = 0; i < old_desc->property_count; ++i) {
        const YPROPERTY_DESC* old_property = &old_desc->properties[i];
        const YPROPERTY_DESC* taken_by = 0;
        for (u32 k = 0; k < new_desc->property_count && !taken_by; ++k) {
            if (old_property_find(old_desc, &new_desc->properties[k]) == old_property) taken_by = &new_desc->properties[k];
        }
        if (!taken_by) {
            PRINT_WARNING("%s: '%s' is gone, and its values with it. If it was renamed, the new property needs its .old_name.", name, old_property->name);
        } else if (!can_convert(old_property, taken_by)) {
            PRINT_WARNING("%s: '%s' has a type now that its old values don't fit. It starts with its default.", name, taken_by->name);
        }
    }
}
