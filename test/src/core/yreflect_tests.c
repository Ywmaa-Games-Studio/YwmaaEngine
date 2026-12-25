// Property tables: every type is read, written, compared, reset, copied and converted. They run with the engine, and in
// the small programs of `zig build test-scene`, also as a 32-bit one.

#include "yreflect_tests.h"
#include "../expect.h"
#include "../test_manager.h"

#include <core/yreflect.h>
#include <core/ymemory.h>
#include <math.h>
#include <scene/yworld.h>
#include <string.h>

typedef enum TEAM { TEAM_NONE = -1, TEAM_RED = 0, TEAM_BLUE = 7 } TEAM;
enum { PERK_FAST = 1, PERK_STRONG = 2, PERK_BOTH = 3, PERK_LAST = 0x80 };

typedef struct PART {
    u8 kind;  // With padding behind it.
    f64 weight;
    char tag[5];
} PART;

typedef struct ALL {
    b8 flag;
    i32 small;
    u32 count;
    i64 large;
    u64 huge;
    f32 real;
    f64 precise;
    Vector2 v2;
    Vector3 v3;
    Vector4 v4;
    Quaternion turn;
    Color color;
    char text[8];
    yname name;
    ASSET_ID asset;
    ENTITY_HANDLE entity;
    TEAM team;
    i16 small_team;
    u8 perks;
    PART part;
    f32 grid[2][3];
    YLIST(PART, 3) parts;
    u32 not_in_the_table;
} ALL;

#define ALL_DEFAULT ((ALL){.real = 1.5f, .turn = {{{0, 0, 0, 1}}}, .text = "abc", .team = TEAM_BLUE, .part = {.kind = 2, .weight = 3}, .parts = {.count = 1, .items = {{.kind = 9}}}, .not_in_the_table = 5})

static const YENUM_VALUE team_values[] = {YENUM("none", TEAM_NONE), YENUM("red", TEAM_RED, .old_name = "crimson"), YENUM("blue", TEAM_BLUE)};
static const YENUM_VALUE perk_values[] = {YENUM("fast", PERK_FAST), YENUM("strong", PERK_STRONG), YENUM("both", PERK_BOTH), YENUM("last", PERK_LAST)};

YPROPERTY_STRUCT(PART, ((PART){.kind = 1, .weight = 10}),
    YPROPERTY_ENUM(PART, kind, team_values, YPROP_ALL),
    YPROPERTY_F64(PART, weight, YPROP_ALL),
    YPROPERTY_STRING(PART, tag, YPROP_ALL));

YPROPERTY_STRUCT(ALL, ALL_DEFAULT,
    YPROPERTY_BOOL(ALL, flag, YPROP_ALL),
    YPROPERTY_I32(ALL, small, YPROP_ALL, .min = -5, .max = 5, .step = 1),
    YPROPERTY_U32(ALL, count, YPROP_ALL),
    YPROPERTY_I64(ALL, large, YPROP_ALL),
    YPROPERTY_U64(ALL, huge, YPROP_ALL),
    YPROPERTY_F32(ALL, real, YPROP_ALL, .old_name = "number"),
    YPROPERTY_F64(ALL, precise, YPROP_ALL),
    YPROPERTY_VEC2(ALL, v2, YPROP_ALL),
    YPROPERTY_VEC3(ALL, v3, YPROP_ALL),
    YPROPERTY_VEC4(ALL, v4, YPROP_ALL),
    YPROPERTY_QUAT(ALL, turn, YPROP_ALL),
    YPROPERTY_COLOR(ALL, color, YPROP_ALL),
    YPROPERTY_STRING(ALL, text, YPROP_ALL),
    YPROPERTY_YNAME(ALL, name, YPROP_ALL),
    YPROPERTY_ASSET_ID(ALL, asset, YPROP_ALL, .asset_type = 3),
    YPROPERTY_ENTITY_HANDLE(ALL, entity, YPROP_ALL),
    YPROPERTY_ENUM(ALL, team, team_values, YPROP_ALL),
    YPROPERTY_ENUM(ALL, small_team, team_values, YPROP_ALL),
    YPROPERTY_FLAGS(ALL, perks, perk_values, YPROP_ALL | YPROP_READONLY, .label = "Perks", .tooltip = "What it can do"),
    YPROPERTY_NESTED(ALL, part, PART, YPROP_ALL),
    YPROPERTY_ARRAY(ALL, grid, YPROPERTY_ARRAY(ALL, grid[0], YPROPERTY_F32(ALL, grid[0][0], 0), 0), YPROP_ALL),
    YPROPERTY_LIST(ALL, parts, YPROPERTY_NESTED(ALL, parts.items[0], PART, 0), YPROP_ALL));

static const YPROPERTY_DESC* property_of(const YSTRUCT_DESC* desc, const char* name) {
    return ystruct_property_find(desc, yname_hash(name));
}

// All fields have another value than the default. What isn't one has `filler` in it.
static ALL all_make(u8 filler) {
    ALL all, *a = &all;
    memset(a, filler, sizeof(*a));
    a->flag = true;
    a->small = -7;
    a->count = 4000000000U;
    a->large = -5000000000LL;
    a->huge = ~0ULL;
    a->real = 0.1f;
    a->precise = 0.1;
    a->v2 = (Vector2){{{1, 2}}};
    a->v3 = (Vector3){{{1, 2, 3}}};
    a->v4 = (Vector4){{{1, 2, 3, 4}}};
    a->turn = (Quaternion){{{1, 0, 0, 0}}};
    a->color = (Color){{{1, 0.5f, 0.25f, 1}}};
    memcpy(a->text, "xy", 3);
    a->name = yname_hash("Fox");
    a->asset = (ASSET_ID){1, 2};
    a->entity = (ENTITY_HANDLE){3, 4};
    a->team = TEAM_NONE;
    a->small_team = -1;
    a->perks = PERK_FAST | PERK_LAST;
    a->part.kind = 7;
    a->part.weight = -1;
    memcpy(a->part.tag, "t", 2);
    for (u32 i = 0; i < 6; ++i) a->grid[i / 3][i % 3] = (f32)i + 1;
    a->parts.count = 2;
    for (u32 i = 0; i < 2; ++i) {
        a->parts.items[i].kind = (u8)i;
        a->parts.items[i].weight = i;
        memcpy(a->parts.items[i].tag, "p", 2);
    }
    return all;
}

static u8 every_type(void) {
    const YSTRUCT_DESC* desc = YSTRUCT_OF(ALL);
    expect_to_be_true(ystruct_check(desc));
    expect_should_be(YPROPERTY_TYPE_COUNT, desc->property_count);  // One more ENUM, but no NONE.
    const ALL first = all_make(0x55), same = all_make(0xAA), normal = ALL_DEFAULT;
    // Padding and everything else that isn't a value differs.
    expect_to_be_true(memcmp(&first, &same, sizeof(first)) != 0);
    expect_to_be_true(ystruct_equals(desc, &first, &same));

    b8 seen[YPROPERTY_TYPE_COUNT] = {0};
    for (u32 i = 0; i < desc->property_count; ++i) {
        const YPROPERTY_DESC* property = &desc->properties[i];
        seen[property->type] = true;
        expect_to_be_true(property_of(desc, property->name) == property);
        ALL all = normal;
        expect_to_be_true(yproperty_is_default(property, desc, &all));
        yproperty_set(property, &all, yproperty_get(property, &first));
        expect_to_be_false(yproperty_is_default(property, desc, &all));
        expect_to_be_true(yproperty_equals(property, yproperty_get(property, &all), yproperty_get(property, &same)));
        // Only this one.
        for (u32 k = 0; k < desc->property_count; ++k) {
            expect_to_be_true(k == i || yproperty_is_default(&desc->properties[k], desc, &all));
        }
        expect_should_be(5, all.not_in_the_table);
        yproperty_reset(property, desc, &all);
        expect_to_be_true(ystruct_equals(desc, &all, &normal));
    }
    for (u32 i = 1; i < YPROPERTY_TYPE_COUNT; ++i) expect_to_be_true(seen[i]);

    expect_to_be_true(property_of(desc, "number") == property_of(desc, "real"));
    expect_to_be_true(property_of(desc, "not_in_the_table") == 0 && property_of(desc, "") == 0);
    expect_to_be_true(property_of(desc, "small")->max == 5 && property_of(desc, "perks")->flags == (YPROP_ALL | YPROP_READONLY));
    return true;
}

static u8 what_is_equal(void) {
    const YSTRUCT_DESC* desc = YSTRUCT_OF(ALL);
    ALL a = all_make(0), b = a;
#define EXPECT_EQUAL(is_equal, field, value_a, value_b)                                                         \
    a = b = all_make(0);                                                                                        \
    a.field = value_a;                                                                                          \
    b.field = value_b;                                                                                          \
    expect_to_be_true(ystruct_equals(desc, &a, &b) == is_equal && ystruct_equals(desc, &b, &a) == is_equal)
    EXPECT_EQUAL(true, real, 0.0f, -0.0f);
    EXPECT_EQUAL(true, precise, 0.0, -0.0);
    EXPECT_EQUAL(true, real, NAN, -NAN);
    EXPECT_EQUAL(true, precise, NAN, -NAN);
    EXPECT_EQUAL(false, real, NAN, 0.0f);
    EXPECT_EQUAL(false, precise, 1.0, NAN);
    EXPECT_EQUAL(false, precise, 1.0, 1.0000000000000002);
    EXPECT_EQUAL(false, real, 1e-45f, 0.0f);
    EXPECT_EQUAL(true, v3.y, 0.0f, -0.0f);
    EXPECT_EQUAL(true, turn.w, NAN, NAN);
    EXPECT_EQUAL(false, color.a, NAN, 1.0f);
    EXPECT_EQUAL(true, grid[1][2], 0.0f, -0.0f);
    EXPECT_EQUAL(false, grid[1][2], 0.0f, 1.0f);
    EXPECT_EQUAL(false, huge, 1ULL << 40, 0);
    EXPECT_EQUAL(false, large, -1, 0xFFFFFFFFLL);
    EXPECT_EQUAL(false, asset.hi, 1, 2);
    EXPECT_EQUAL(false, asset.lo, 5, 2);
    EXPECT_EQUAL(false, entity.generation, 1, 2);
    EXPECT_EQUAL(false, entity.index, 1, 2);
    EXPECT_EQUAL(true, entity, ((ENTITY_HANDLE){1, 0}), ((ENTITY_HANDLE){2, 0}));  // Both are no entity.
    EXPECT_EQUAL(false, small_team, -1, 255);
    EXPECT_EQUAL(false, parts.count, 1, 2);
    EXPECT_EQUAL(false, parts.items[1].weight, 1, 2);
    EXPECT_EQUAL(true, parts.items[2].weight, 1, 2);  // Not in use.
    EXPECT_EQUAL(true, parts.count, 3, 4000000000U);  // More than fit.
    EXPECT_EQUAL(false, part.tag[0], 'a', 'b');
    EXPECT_EQUAL(true, text[7], 'a', 'b');  // Behind the end.
#undef EXPECT_EQUAL
    // A text without an end, and one that begins like another.
    memset(a.text, 'x', sizeof(a.text));
    b = a;
    expect_to_be_true(ystruct_equals(desc, &a, &b));
    b.text[7] = 0;
    expect_to_be_false(ystruct_equals(desc, &a, &b));
    // A bool that isn't 0 or 1 in memory.
    a = b = all_make(0);
    memset(&a.flag, 0x40, 1);
    expect_to_be_true(ystruct_equals(desc, &a, &b));
    yproperty_set(property_of(desc, "flag"), &b, &a.flag);
    u8 written;
    memcpy(&written, &b.flag, 1);
    expect_should_be(1, written);
    return true;
}

static u8 texts_numbers_and_items(void) {
    const YSTRUCT_DESC* desc = YSTRUCT_OF(ALL);
    ALL all = ALL_DEFAULT;
    const YPROPERTY_DESC* text = property_of(desc, "text");
    memset(all.text, 'z', sizeof(all.text));
    expect_to_be_true(yproperty_string_set(text, &all, "1234567") && strcmp(all.text, "1234567") == 0);
    expect_to_be_false(yproperty_string_set(text, &all, "12345678"));
    expect_to_be_true(strcmp(all.text, "1234567") == 0);
    // Not half of a character.
    expect_to_be_false(yproperty_string_set(text, &all, "12345\xE2\x82\xAC"));
    expect_to_be_true(memcmp(all.text, "12345\0\0\0", 8) == 0);
    expect_to_be_true(yproperty_string_set(text, &all, "1234\xE2\x82\xAC") && yproperty_string_set(text, &all, 0) && !all.text[0]);
    expect_to_be_false(yproperty_string_set(property_of(desc, "small"), &all, "1"));

    // Enums of any size, signed or not.
    const char* const teams[] = {"team", "small_team"};
    for (u32 i = 0; i < 2; ++i) {
        const YPROPERTY_DESC* team = property_of(desc, teams[i]);
        for (u32 k = 0; k < team->value_count; ++k) {
            yproperty_number_set(team, &all, team->values[k].value);
            expect_should_be(team->values[k].value, yproperty_number_get(team, yproperty_get(team, &all)));
            expect_to_be_true(yproperty_value_of(team, team->values[k].value) == &team->values[k]);
        }
        expect_to_be_true(yproperty_value_of(team, 3) == 0);
        expect_to_be_true(yproperty_value_find(team, yname_hash("crimson"))->value == TEAM_RED);
        expect_to_be_true(yproperty_value_find(team, yname_hash("green")) == 0);
    }
    const YPROPERTY_DESC* perks = property_of(desc, "perks");
    yproperty_number_set(perks, &all, PERK_LAST);
    expect_should_be(PERK_LAST, yproperty_number_get(perks, &all.perks));

    const YPROPERTY_DESC* parts = property_of(desc, "parts");
    const YPROPERTY_DESC* grid = property_of(desc, "grid");
    expect_should_be(3, yproperty_item_capacity(parts));
    expect_should_be(1, yproperty_item_count(parts, &all.parts));
    expect_to_be_true(yproperty_item(parts, &all.parts, 2) == &all.parts.items[2]);
    expect_should_be(2, yproperty_item_count(grid, &all.grid));
    expect_to_be_true(yproperty_item(grid->element, yproperty_item(grid, &all.grid, 1), 2) == &all.grid[1][2]);
    // Unused items are cleared, and a count that is too large isn't kept.
    ALL source = all_make(0x77);
    all.parts.items[2] = (PART){.kind = 1, .weight = 2};
    yproperty_set(parts, &all, &source.parts);
    expect_to_be_true(all.parts.count == 2 && all.parts.items[2].kind == 0 && all.parts.items[2].weight == 0);
    source.parts.count = 100;
    yproperty_set(parts, &all, &source.parts);
    expect_should_be(3, all.parts.count);
    return true;
}

// A table that a library had, which is gone now.
static u8 copied_tables(void) {
    const YSTRUCT_DESC* desc = YSTRUCT_OF(ALL);
    // Texts and structs that can be destroyed.
    char name[] = "real", label[] = "Real", value_name[] = "one", struct_name[] = "SOURCE";
    YENUM_VALUE values[] = {YENUM(value_name, 1, .label = label)};
    YPROPERTY_DESC element = YPROPERTY_F32(ALL, grid[0][0], 0);
    element.name = name;
    YPROPERTY_DESC properties[] = {YPROPERTY_F32(ALL, real, YPROP_ALL), YPROPERTY_ENUM(ALL, team, values, YPROP_ALL), YPROPERTY_LIST(ALL, parts, YPROPERTY_NESTED(ALL, parts.items[0], PART, 0), 0)};
    YSTRUCT_DESC nested = *YSTRUCT_OF(PART);
    PART nested_default = {.kind = 7};
    nested.default_value = &nested_default;
    YPROPERTY_DESC item = *properties[2].element;
    item.structure = &nested;
    properties[2].element = &item;
    properties[0].name = properties[0].old_name = name;
    properties[0].label = properties[0].tooltip = label;
    ALL normal = ALL_DEFAULT;
    YSTRUCT_DESC source = {.name = struct_name, .size = sizeof(ALL), .alignment = _Alignof(ALL), .property_count = 3, .properties = properties, .default_value = &normal};
    expect_to_be_true(ystruct_check(&source));

    ALLOCATOR allocator = {0};
    u64 size, full_size;
    YSTRUCT_DESC* copy = ystruct_copy(&source, &allocator, MEMORY_TAG_ENTITY, &size);
    expect_to_be_true(copy != 0);
    memset(name, 'x', 4), memset(label, 'x', 4), memset(value_name, 'x', 3), memset(struct_name, 'x', 6);
    memset(values, 0xDD, sizeof(values)), memset(properties, 0xDD, sizeof(properties)), memset(&nested, 0xDD, sizeof(nested));
    memset(&item, 0xDD, sizeof(item)), memset(&normal, 0xDD, sizeof(normal)), memset(&nested_default, 0xDD, sizeof(nested_default)), memset(&source, 0xDD, sizeof(source));
    expect_to_be_true(ystruct_check(copy) && strcmp(copy->name, "SOURCE") == 0);
    const YPROPERTY_DESC* real = property_of(copy, "real");
    expect_to_be_true(real && strcmp(real->old_name, "real") == 0 && strcmp(real->label, "Real") == 0 && strcmp(real->tooltip, "Real") == 0);
    expect_float_to_be(1.5f, *(const f32*)yproperty_default(real, copy));
    expect_to_be_true(strcmp(property_of(copy, "team")->values[0].name, "one") == 0 && strcmp(property_of(copy, "team")->values[0].label, "Real") == 0);
    expect_should_be(7, ((const PART*)property_of(copy, "parts")->element->structure->default_value)->kind);
    ystruct_free(copy, &allocator, size);

    copy = ystruct_copy(desc, &allocator, MEMORY_TAG_ENTITY, &full_size);
    expect_to_be_true(ystruct_check(copy) && ystruct_is_same(desc, copy) && ystruct_is_same(copy, desc) && full_size > size);
    expect_to_be_true(ystruct_equals(copy, copy->default_value, desc->default_value));
    ystruct_free(copy, &allocator, full_size);
    return true;
}

static u8 wrong_tables(void) {
    const YPROPERTY_DESC real = YPROPERTY_F32(ALL, real, 0), part = YPROPERTY_NESTED(ALL, part, PART, 0), team = YPROPERTY_ENUM(ALL, team, team_values, 0);
    const YPROPERTY_DESC grid = YPROPERTY_ARRAY(ALL, grid[0], YPROPERTY_F32(ALL, grid[0][0], 0), 0);
    const YPROPERTY_DESC list = YPROPERTY_LIST(ALL, parts, YPROPERTY_NESTED(ALL, parts.items[0], PART, 0), 0);
    const YENUM_VALUE twice[] = {YENUM("a", 1), YENUM("a", 2)};
    static const ALL normal;
    YPROPERTY_DESC properties[2] = {real, team};
    YSTRUCT_DESC desc = {.name = "ALL", .size = sizeof(ALL), .alignment = _Alignof(ALL), .property_count = 2, .properties = properties, .default_value = &normal};
    expect_to_be_true(ystruct_check(&desc));
#define EXPECT_WRONG(source, change)              \
    properties[0] = source;                       \
    properties[0].change;                         \
    expect_to_be_false(ystruct_check(&desc))
    EXPECT_WRONG(real, name = 0);
    EXPECT_WRONG(real, name = "");
    EXPECT_WRONG(real, name = "team");
    EXPECT_WRONG(real, type = YPROPERTY_TYPE_NONE);
    EXPECT_WRONG(real, type = YPROPERTY_TYPE_COUNT);
    EXPECT_WRONG(real, type = YPROPERTY_TYPE_F64);
    EXPECT_WRONG(real, offset = sizeof(ALL) - 2);
    EXPECT_WRONG(real, offset = 0xFFFFFFFEU);
    EXPECT_WRONG(real, size = 0);
    EXPECT_WRONG(part, structure = 0);
    EXPECT_WRONG(part, structure = &desc);
    EXPECT_WRONG(grid, element = 0);
    EXPECT_WRONG(grid, element = &real);
    EXPECT_WRONG(grid, size = 10);
    EXPECT_WRONG(list, element = &real);
    EXPECT_WRONG(list, count_offset = sizeof(((ALL*)0)->parts) - 2);
    EXPECT_WRONG(list, count_offset = 16);
    EXPECT_WRONG(((YPROPERTY_DESC)YPROPERTY_ENUM(ALL, small_team, team_values, 0)), size = 3);
    EXPECT_WRONG(((YPROPERTY_DESC)YPROPERTY_ENUM(ALL, small_team, team_values, 0)), value_count = 0);
    EXPECT_WRONG(((YPROPERTY_DESC)YPROPERTY_ENUM(ALL, small_team, twice, 0)), flags = 0);
#undef EXPECT_WRONG
    properties[0] = real;
    desc.default_value = 0;
    expect_to_be_false(ystruct_check(&desc));
    desc.default_value = &normal;
    desc.alignment = 3;
    expect_to_be_false(ystruct_check(&desc));
    desc.alignment = _Alignof(ALL);
    // One that is in itself.
    YPROPERTY_DESC endless = {.name = "e", .type = YPROPERTY_TYPE_STRUCT, .size = sizeof(ALL), .structure = &desc};
    desc.properties = &endless;
    desc.property_count = 1;
    expect_to_be_false(ystruct_check(&desc));
    return true;
}

// ---- Versions of a struct ----

typedef struct OLD {
    f32 a;
    i32 whole;
    f32 real;
    f64 big;
    u64 huge;
    u32 kind;
    u32 perks;
    TEAM team;
    TEAM gone;
    b8 flag;
    char text[12];
    char other[4];
    Vector3 v3;
    Color color;
    Quaternion turn;
    u32 numbers[4];
    YLIST(PART, 3) parts;
    PART part;
    u32 lost;
    i32 below;
    u32 above;
    f32 far_below;
} OLD;

typedef struct NEW_PART {
    char tag[3];
    f64 weight;
    f32 added;
} NEW_PART;

typedef struct NEW {
    _Alignas(32) NEW_PART part;
    YLIST(NEW_PART, 2) parts;
    f32 b;
    f32 whole;
    i32 real;
    f32 big;
    i32 huge;
    u8 kind;
    u8 perks;
    u8 team;
    u8 gone;
    f64 flag;
    char text[6];
    i32 other;
    Vector4 v3;
    Vector2 color;
    Color turn;
    YLIST(f32, 8) numbers;
    u32 added;
    u32 below;
    i32 above;
    u64 far_below;
} NEW;

static const YENUM_VALUE old_values[] = {YENUM("red", TEAM_RED), YENUM("blue", TEAM_BLUE), YENUM("none", TEAM_NONE)};
static const YENUM_VALUE new_values[] = {YENUM("azure", 40, .old_name = "blue"), YENUM("red", 41)};
static const YENUM_VALUE old_perks[] = {YENUM("all", 7), YENUM("fast", 1), YENUM("strong", 2), YENUM("gone", 4)};
static const YENUM_VALUE new_perks[] = {YENUM("strong", 1), YENUM("fast", 8), YENUM("all", 0x7F)};

YPROPERTY_STRUCT(OLD, ((OLD){0}), YPROPERTY_F32(OLD, a, 0), YPROPERTY_I32(OLD, whole, 0), YPROPERTY_F32(OLD, real, 0), YPROPERTY_F64(OLD, big, 0),
    YPROPERTY_U64(OLD, huge, 0), YPROPERTY_U32(OLD, kind, 0), YPROPERTY_FLAGS(OLD, perks, old_perks, 0), YPROPERTY_ENUM(OLD, team, old_values, 0),
    YPROPERTY_ENUM(OLD, gone, old_values, 0), YPROPERTY_BOOL(OLD, flag, 0), YPROPERTY_STRING(OLD, text, 0), YPROPERTY_STRING(OLD, other, 0), YPROPERTY_VEC3(OLD, v3, 0),
    YPROPERTY_COLOR(OLD, color, 0), YPROPERTY_QUAT(OLD, turn, 0), YPROPERTY_ARRAY(OLD, numbers, YPROPERTY_U32(OLD, numbers[0], 0), 0),
    YPROPERTY_LIST(OLD, parts, YPROPERTY_NESTED(OLD, parts.items[0], PART, 0), 0), YPROPERTY_NESTED(OLD, part, PART, 0), YPROPERTY_U32(OLD, lost, 0),
    YPROPERTY_I32(OLD, below, 0), YPROPERTY_U32(OLD, above, 0), YPROPERTY_F32(OLD, far_below, 0));
YPROPERTY_STRUCT(NEW_PART, ((NEW_PART){.added = 6}), YPROPERTY_STRING(NEW_PART, tag, 0), YPROPERTY_F64(NEW_PART, weight, 0), YPROPERTY_F32(NEW_PART, added, 0));
YPROPERTY_STRUCT(NEW, ((NEW){.gone = 41, .other = 12, .v3 = {{{9, 9, 9, 9}}}, .turn = {{{1, 1, 1, 1}}}, .added = 3, .part = {.added = 5}}),
    YPROPERTY_F32(NEW, b, 0, .old_name = "a"), YPROPERTY_F32(NEW, whole, 0), YPROPERTY_I32(NEW, real, 0), YPROPERTY_F32(NEW, big, 0),
    YPROPERTY_I32(NEW, huge, 0), YPROPERTY_ENUM(NEW, kind, new_values, 0), YPROPERTY_FLAGS(NEW, perks, new_perks, 0), YPROPERTY_ENUM(NEW, team, new_values, 0),
    YPROPERTY_ENUM(NEW, gone, new_values, 0), YPROPERTY_F64(NEW, flag, 0), YPROPERTY_STRING(NEW, text, 0), YPROPERTY_I32(NEW, other, 0), YPROPERTY_VEC4(NEW, v3, 0),
    YPROPERTY_VEC2(NEW, color, 0), YPROPERTY_COLOR(NEW, turn, 0), YPROPERTY_LIST(NEW, numbers, YPROPERTY_F32(NEW, numbers.items[0], 0), 0),
    YPROPERTY_LIST(NEW, parts, YPROPERTY_NESTED(NEW, parts.items[0], NEW_PART, 0), 0), YPROPERTY_NESTED(NEW, part, NEW_PART, 0), YPROPERTY_U32(NEW, added, 0),
    YPROPERTY_U32(NEW, below, 0), YPROPERTY_I32(NEW, above, 0), YPROPERTY_U64(NEW, far_below, 0));

static u8 converted_structs(void) {
    expect_to_be_true(ystruct_check(YSTRUCT_OF(OLD)) && ystruct_check(YSTRUCT_OF(NEW)));
    expect_to_be_false(ystruct_is_same(YSTRUCT_OF(OLD), YSTRUCT_OF(NEW)));
    ystruct_convert_log(YSTRUCT_OF(OLD), YSTRUCT_OF(NEW), "OLD");
    OLD old = {.a = 2.5f, .whole = -3, .real = -2.6f, .big = 1e300, .huge = ~0ULL, .kind = 40, .perks = 1 | 2 | 16, .team = TEAM_BLUE, .gone = TEAM_NONE, .flag = true,
               .text = "abcd\xC3\xA9", .other = "12", .v3 = {{{1, 2, 3}}}, .color = {{{4, 5, 6, 7}}}, .turn = {{{0, 0, 0, 1}}}, .numbers = {1, 2, 3, 4000000000U},
               .parts = {.count = 3, .items = {{.weight = 1, .tag = "one"}, {.weight = 2}, {.weight = 3}}}, .part = {.weight = 8, .tag = "t"}, .lost = 9,
               .below = -5, .above = 4000000000U, .far_below = -1e20f};
    NEW new;
    ystruct_convert(YSTRUCT_OF(OLD), &old, YSTRUCT_OF(NEW), &new);
    expect_to_be_true(new.b == 2.5f && new.whole == -3.0f && new.real == -3 && isinf(new.big) && new.huge == 2147483647);
    expect_should_be(40, new.kind);
    expect_should_be(1 | 8 | 16, new.perks);
    expect_should_be(40, new.team);
    expect_should_be(41, new.gone);  // "none" has no new value.
    expect_to_be_true(new.flag == 1.0 && strcmp(new.text, "abcd") == 0 && new.other == 12);
    expect_to_be_true(new.v3.x == 1 && new.v3.z == 3 && new.v3.w == 9 && new.color.x == 4 && new.color.y == 5);
    expect_to_be_true(new.turn.x == 1 && new.turn.w == 1);  // A rotation is no colour.
    expect_to_be_true(new.numbers.count == 4 && new.numbers.items[3] == 4e9f && new.numbers.items[4] == 0);
    expect_to_be_true(new.parts.count == 2 && new.parts.items[1].weight == 2 && new.parts.items[1].added == 6 && strcmp(new.parts.items[0].tag, "on") == 0);
    expect_to_be_true(new.part.weight == 8 && new.part.added == 5 && new.added == 3);
    // As near as possible.
    expect_to_be_true(new.below == 0 && new.above == 2147483647 && new.far_below == 0);

    // "all" of the old flags aren't "all" of the new ones, if each has a name.
    old.perks = 7;
    ystruct_convert(YSTRUCT_OF(OLD), &old, YSTRUCT_OF(NEW), &new);
    expect_should_be(1 | 8, new.perks);
    // A flag that is gone, a number without a name, and one that is none.
    old.perks = 4;
    old.kind = 3;  // No value of the new enum.
    old.real = NAN;
    ystruct_convert(YSTRUCT_OF(OLD), &old, YSTRUCT_OF(NEW), &new);
    expect_should_be(0, new.perks);
    expect_should_be(0, new.kind);
    expect_should_be(0, new.real);

    // And back.
    OLD back;
    ystruct_convert(YSTRUCT_OF(NEW), &new, YSTRUCT_OF(OLD), &back);
    expect_to_be_true(back.whole == -3 && back.flag && back.v3.z == 3 && back.numbers[2] == 3 && back.parts.count == 2 && back.parts.items[1].weight == 2);
    expect_to_be_true(back.huge == 2147483647ULL && back.a == 0 && back.lost == 0);

    // The same with other names, or without a line, needs no conversion. A line more does.
    YPROPERTY_DESC renamed[] = {YPROPERTY_F32(OLD, a, 0), YPROPERTY_I32(OLD, whole, 0)};
    renamed[0].name = "z";
    renamed[0].old_name = "a";
    const YSTRUCT_DESC fewer = {.name = "OLD", .size = sizeof(OLD), .alignment = _Alignof(OLD), .property_count = 2, .properties = renamed, .default_value = &old};
    expect_to_be_true(ystruct_is_same(YSTRUCT_OF(OLD), &fewer));
    expect_to_be_false(ystruct_is_same(&fewer, YSTRUCT_OF(OLD)));
    renamed[0].old_name = 0;
    expect_to_be_false(ystruct_is_same(YSTRUCT_OF(OLD), &fewer));
    // Two fields that change places, and an enum whose numbers change.
    renamed[0] = (YPROPERTY_DESC)YPROPERTY_F32(OLD, real, 0);
    expect_to_be_true(ystruct_is_same(YSTRUCT_OF(OLD), &fewer));
    renamed[0].name = "a";
    expect_to_be_false(ystruct_is_same(YSTRUCT_OF(OLD), &fewer));
    YENUM_VALUE values[] = {YENUM("red", TEAM_RED), YENUM("blue", TEAM_BLUE), YENUM("none", TEAM_NONE)};
    renamed[0] = (YPROPERTY_DESC)YPROPERTY_ENUM(OLD, team, values, 0);
    expect_to_be_true(ystruct_is_same(YSTRUCT_OF(OLD), &fewer));
    values[1].value = 3;
    expect_to_be_false(ystruct_is_same(YSTRUCT_OF(OLD), &fewer));
    return true;
}

void yreflect_register_tests(void) {
    test_manager_register_test(every_type, "Properties: every type is written, compared and reset");
    test_manager_register_test(what_is_equal, "Properties: values are compared by what they mean");
    test_manager_register_test(texts_numbers_and_items, "Properties: texts, enums, arrays and lists");
    test_manager_register_test(copied_tables, "Properties: a copied table doesn't need the first one");
    test_manager_register_test(wrong_tables, "Properties: wrong tables are refused");
    test_manager_register_test(converted_structs, "Properties: a struct becomes another version of itself");
}
