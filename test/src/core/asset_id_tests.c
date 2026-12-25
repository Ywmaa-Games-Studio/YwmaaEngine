#include "asset_id_tests.h"
#include "../test_manager.h"
#include "../expect.h"

#include <core/uuid.h>
#include <string.h>

#define SAMPLE "6f1e2c4a-9b3d-4e7f-8a1c-2d5e6f7a8b9c"

static u8 asset_id_reads_and_writes_text(void) {
    ASSET_ID id;
    expect_to_be_true(asset_id_from_string(SAMPLE, &id));
    expect_to_be_true(id.hi == 0x6f1e2c4a9b3d4e7fULL);
    expect_to_be_true(id.lo == 0x8a1c2d5e6f7a8b9cULL);
    char text[UUID_TEXT_SIZE];
    asset_id_to_string(id, text);
    expect_to_be_true(strcmp(text, SAMPLE) == 0);

    ASSET_ID upper;
    expect_to_be_true(asset_id_from_string("6F1E2C4A-9B3D-4E7F-8A1C-2D5E6F7A8B9C", &upper));
    expect_to_be_true(asset_id_equal(id, upper));

    // No asset is valid text, but not a valid ID.
    asset_id_to_string(ASSET_ID_NONE, text);
    expect_to_be_true(strcmp(text, "00000000-0000-0000-0000-000000000000") == 0);
    expect_to_be_true(asset_id_from_string(text, &id));
    expect_to_be_false(asset_id_is_valid(id));
    return true;
}

static u8 asset_id_refuses_wrong_text(void) {
    const char* wrong[] = {
        0, "", "6f1e2c4a", "6f1e2c4a-9b3d-4e7f-8a1c-2d5e6f7a8b9", SAMPLE "0", SAMPLE " ", " " SAMPLE, "{" SAMPLE "}",
        "6f1e2c4a9b3d4e7f8a1c2d5e6f7a8b9c", "6f1e2c4a-9b3d-4e7f-8a1c-2d5e6f7a8b9g", "6f1e2c4a-9b3d-4e7f-8a1c02d5e6f7a8b9c"};
    for (u32 i = 0; i < sizeof(wrong) / sizeof(wrong[0]); ++i) {
        ASSET_ID id = {1, 1};
        expect_to_be_false(asset_id_from_string(wrong[i], &id));
        expect_to_be_false(asset_id_is_valid(id));
    }
    return true;
}

static u8 asset_id_generates_different_ones(void) {
    ASSET_ID ids[256];
    for (u32 i = 0; i < 256; ++i) {
        ids[i] = asset_id_generate();
        expect_to_be_true(asset_id_is_valid(ids[i]));
        for (u32 j = 0; j < i; ++j) {
            expect_to_be_false(asset_id_equal(ids[i], ids[j]));
            expect_to_be_true(asset_id_hash(ids[i]) != asset_id_hash(ids[j]));
        }
        // A random UUID says so.
        char text[UUID_TEXT_SIZE];
        asset_id_to_string(ids[i], text);
        expect_should_be('4', text[14]);
        expect_to_be_true(strchr("89ab", text[19]) != 0);
        ASSET_ID again;
        expect_to_be_true(asset_id_from_string(text, &again));
        expect_to_be_true(asset_id_equal(ids[i], again));
    }

    // The order is that of the texts.
    for (u32 i = 1; i < 256; ++i) {
        char a[UUID_TEXT_SIZE], b[UUID_TEXT_SIZE];
        asset_id_to_string(ids[i - 1], a);
        asset_id_to_string(ids[i], b);
        expect_to_be_true((strcmp(a, b) < 0) == (asset_id_compare(ids[i - 1], ids[i]) < 0));
    }
    expect_should_be(0, asset_id_compare(ids[0], ids[0]));

    ASSET_ID from_text;
    expect_to_be_true(asset_id_from_string(uuid_generate().value, &from_text));
    expect_to_be_true(asset_id_is_valid(from_text));
    return true;
}

void asset_id_register_tests(void) {
    test_manager_register_test(asset_id_reads_and_writes_text, "Asset IDs are read from text and written back");
    test_manager_register_test(asset_id_refuses_wrong_text, "Asset IDs refuse wrong text");
    test_manager_register_test(asset_id_generates_different_ones, "New asset IDs differ, and are ordered as their texts");
}
