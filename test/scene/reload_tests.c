// A game's library is reloaded with other fields while entities have its component. See reload_library.c.

#include "reload_tests.h"
#include "expect.h"
#include "test_manager.h"

#include <scene/yworld.h>
#include <stdio.h>
#include <string.h>

#ifndef RELOAD_STATIC
#include <dlfcn.h>
#else
const COMPONENT_DESC* turret_desc_1(void);
const COMPONENT_DESC* turret_desc_2(void);
#endif

#define TURRETS 3000

typedef const COMPONENT_DESC* (*PFN_TURRET_DESC)(void);

static const char* library_files[2];

// Registers the type of a library, and unloads it again: from then on, whatever still points into it crashes.
static COMPONENT_ID register_from(u32 version, YWORLD* const* worlds, u32 world_count) {
    COMPONENT_ID id = COMPONENT_ID_INVALID;
#ifndef RELOAD_STATIC
    void* library = dlopen(library_files[version - 1], RTLD_NOW | RTLD_LOCAL);
    if (!library) {
        printf("%s\n", dlerror());
        return COMPONENT_ID_INVALID;
    }
    PFN_TURRET_DESC turret_desc;
    *(void**)&turret_desc = dlsym(library, "turret_desc");
#else
    PFN_TURRET_DESC turret_desc = version == 1 ? turret_desc_1 : turret_desc_2;
#endif
    for (u32 i = 0; i < world_count; ++i) id = yworld_component_register(worlds[i], turret_desc());
#ifndef RELOAD_STATIC
    dlclose(library);
    if (dlopen(library_files[version - 1], RTLD_NOW | RTLD_NOLOAD)) {
        printf("The library is still loaded, so this tests nothing.\n");
        return COMPONENT_ID_INVALID;
    }
#endif
    return id;
}

static const YPROPERTY_DESC* property_of(const YWORLD* world, COMPONENT_ID component, const char* name) {
    return ystruct_property_find(yworld_component_desc(world, component)->properties, yname_hash(name));
}

static const void* value_of(const YWORLD* world, ENTITY_HANDLE entity, COMPONENT_ID component, const char* name) {
    return yproperty_get(property_of(world, component, name), yworld_get(world, entity, component));
}

static const char* enum_name(const YPROPERTY_DESC* property, const void* value) {
    const YENUM_VALUE* found = yproperty_value_of(property, yproperty_number_get(property, value));
    return found ? found->name : "";
}

static u8 library_reloaded(void) {
    YWORLD* worlds[2] = {yworld_create(0), yworld_create(0)};
    const COMPONENT_ID turret = register_from(1, worlds, 2);
    expect_to_be_true(turret != COMPONENT_ID_INVALID);
    const COMPONENT_ID tag = yworld_component_register(worlds[0], &COMPONENT_DESC_TAG(TAG));
    YWORLD* world = worlds[0];
    static ENTITY_HANDLE entities[TURRETS];

    // Only with the table: the test doesn't know the struct.
    const YSTRUCT_DESC* table = yworld_component_desc(world, turret)->properties;
    const YPROPERTY_DESC* title = property_of(world, turret, "title");
    const YPROPERTY_DESC* team = property_of(world, turret, "team");
    const YPROPERTY_DESC* slots = property_of(world, turret, "slots");
    const YPROPERTY_DESC* amount = ystruct_property_find(slots->element->structure, yname_hash("amount"));
    const YPROPERTY_DESC* item = ystruct_property_find(slots->element->structure, yname_hash("item"));
    _Alignas(16) u8 value[256];
    expect_to_be_true(table->size <= sizeof(value));
    for (u32 i = 0; i < TURRETS; ++i) {
        memcpy(value, table->default_value, table->size);
        if (i % 4) {
            char text[8];
            snprintf(text, sizeof(text), "T%u", i);
            yproperty_string_set(title, value, text);
            yproperty_number_set(team, value, yproperty_value_find(team, yname_hash(i % 2 ? "red" : "blue"))->value);
            const u32 count = i % 5;
            memcpy(value + slots->offset + slots->count_offset, &count, sizeof(count));
            for (u32 k = 0; k < count; ++k) {
                void* slot = (void*)yproperty_item(slots, value + slots->offset, k);
                yproperty_set(amount, slot, &(u32){i + k});
                yproperty_number_set(item, slot, k % 2);
            }
        }
        entities[i] = yworld_spawn(world, (COMPONENT_VALUE[]){{turret, value}, {tag, 0}}, 1 + i % 2);
        expect_to_be_true(i % 4 == 0 || yworld_property_set(world, entities[i], turret, yname_hash("reach"), &(f32){(f32)i}));
        expect_to_be_true(i % 4 == 0 || yworld_property_set(world, entities[i], turret, yname_hash("ammo"), &(i32){-(i32)i}));
        expect_to_be_true(yworld_property_set(world, entities[i], turret, yname_hash("target"), &entities[i / 2]));
    }
    const ENTITY_HANDLE other = yworld_spawn(worlds[1], &(COMPONENT_VALUE){turret, 0}, 1);

    expect_to_be_true(register_from(2, worlds, 2) == turret);
    team = property_of(world, turret, "team");
    slots = property_of(world, turret, "slots");
    item = ystruct_property_find(slots->element->structure, yname_hash("item"));
    for (u32 i = 0; i < TURRETS; ++i) {
        const ENTITY_HANDLE entity = entities[i];
        expect_to_be_true(yworld_has(world, entity, tag) == (i % 2));
        expect_to_be_true(*(const f64*)value_of(world, entity, turret, "cooldown") == 0.5);
        expect_to_be_true(*(const f32*)value_of(world, entity, turret, "range") == (i % 4 ? (f32)i : 10.0f));
        expect_to_be_true(value_of(world, entity, turret, "reach") == value_of(world, entity, turret, "range"));
        expect_to_be_true(*(const f32*)value_of(world, entity, turret, "ammo") == (i % 4 ? -(f32)i : 0.0f));
        expect_to_be_true(strcmp(enum_name(team, value_of(world, entity, turret, "team")), i % 4 && i % 2 == 0 ? "blue" : "crimson") == 0);
        char text[8] = "Turret";
        if (i % 4) snprintf(text, sizeof(text), "T%u", i);
        expect_to_be_true(strcmp(value_of(world, entity, turret, "title"), text) == 0);
        expect_to_be_true(entity_handle_equals(*(const ENTITY_HANDLE*)value_of(world, entity, turret, "target"), entities[i / 2]));
        const void* list = value_of(world, entity, turret, "slots");
        expect_should_be(i % 4 ? i % 5 : 0, yproperty_item_count(slots, list));
        for (u32 k = 0; k < yproperty_item_count(slots, list); ++k) {
            const void* slot = yproperty_item(slots, list, k);
            expect_to_be_true(*(const f32*)yproperty_get(ystruct_property_find(slots->element->structure, yname_hash("amount")), slot) == (f32)(i + k));
            expect_to_be_true(*(const f32*)yproperty_get(ystruct_property_find(slots->element->structure, yname_hash("wear")), slot) == 1.0f);
            expect_to_be_true(strcmp(enum_name(item, yproperty_get(item, slot)), k % 2 ? "blue" : "crimson") == 0);
        }
    }
    expect_to_be_true(strcmp(property_of(world, turret, "cooldown")->tooltip, "Seconds between shots") == 0);
    expect_to_be_true(*(const f32*)value_of(worlds[1], other, turret, "range") == 10.0f);
    // New ones, and the reset button, have the new default.
    const ENTITY_HANDLE added = yworld_spawn(world, &(COMPONENT_VALUE){turret, 0}, 1);
    expect_to_be_true(strcmp(value_of(world, added, turret, "title"), "New turret") == 0 && *(const f32*)value_of(world, added, turret, "range") == 20.0f);
    expect_to_be_true(yworld_property_reset(world, entities[1], turret, yname_hash("range")) && *(const f32*)value_of(world, entities[1], turret, "range") == 20.0f);

    // And the first version again, which has no old name for "range".
    expect_to_be_true(register_from(1, worlds, 2) == turret);
    expect_to_be_true(*(const f32*)value_of(world, entities[2], turret, "reach") == 10.0f && *(const i32*)value_of(world, entities[2], turret, "ammo") == -2);
    expect_to_be_true(strcmp(value_of(world, entities[2], turret, "title"), "T2") == 0 && yproperty_item_count(property_of(world, turret, "slots"), value_of(world, entities[2], turret, "slots")) == 2);
    yworld_destroy(worlds[0]);
    yworld_destroy(worlds[1]);
    return true;
}

void reload_register_tests(const char* library_1, const char* library_2) {
    library_files[0] = library_1;
    library_files[1] = library_2;
    test_manager_register_test(library_reloaded, "Properties: a library is reloaded with other fields");
}
