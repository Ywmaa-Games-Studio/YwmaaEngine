#include "game_assets_table.h"

#ifdef YUI_YWMAA
#include <core/ystring.h>
#include <stdlib.h>

#include <ui/ui_icons.h>

typedef struct ASSET_KIND {
    const char *name, *icon, *extension;
} ASSET_KIND;

typedef struct ASSET {
    u32 kind, size_kb, triangles;
    char name[48];
} ASSET;

static const ASSET_KIND g_kinds[] = {{"Texture", UI_ICON_IMAGE, "png"}, {"Mesh", UI_ICON_BOX, "ymesh"}, {"Sound", UI_ICON_MUSIC, "ogg"}, {"Shader", UI_ICON_FILE, "wgsl"}};

static ASSET asset_get(u32 index) {
    static const char* const words[] = {"Rock", "Wall", "Tree", "Door", "Lamp", "River", "Bridge", "Grass", "Tower", "Cloud", "Barrel", "Stone"};
    u32 random = (index + 1) * 2654435761u;
    random ^= random >> 13;
    ASSET asset = {.kind = random % 4, .size_kb = 4 + (random >> 8) % 24000};
    asset.triangles = asset.kind == 1 ? 12 + (random >> 5) % 90000 : 0;
    string_format(asset.name, "%s %u.%s", words[(random >> 4) % 12], index, g_kinds[asset.kind].extension);
    return asset;
}

static const UI_TABLE_STATE* g_sorting;  // qsort has no room for it

static i32 text_compare(const char* a, const char* b) {
    while (*a && *a == *b) a++, b++;
    return (i32)(u8)*a - (i32)(u8)*b;
}

static int asset_compare(const void* left, const void* right) {
    const u32 a = *(const u32*)left, b = *(const u32*)right;
    const ASSET x = asset_get(a), y = asset_get(b);
    i32 result = 0;
    switch (g_sorting->sort_column) {
        case 0: result = text_compare(x.name, y.name); break;
        case 1: result = text_compare(g_kinds[x.kind].name, g_kinds[y.kind].name); break;
        case 2: result = (x.size_kb > y.size_kb) - (x.size_kb < y.size_kb); break;
        case 3: result = (x.triangles > y.triangles) - (x.triangles < y.triangles); break;
        default: break;
    }
    if (g_sorting->is_descending) result = -result;
    return result ? result : (a > b) - (a < b);
}

void game_assets_table_build(GAME_ASSETS_TABLE_STATE* state, f32 height) {
    if (!state->initialized) {
        for (u32 i = 0; i < GAME_ASSET_COUNT; ++i) state->order[i] = i;
        state->selected = -1;
        state->initialized = true;
    }
    static const UI_TABLE_COLUMN columns[] = {
        {"Name", 170.0f, true, UI_TEXT_ALIGN_START},
        {"Type", 100.0f, true, UI_TEXT_ALIGN_START},
        {"Size", 90.0f, true, UI_TEXT_ALIGN_END},
        {"Triangles", 100.0f, true, UI_TEXT_ALIGN_END},
        {"Path", 220.0f, false, UI_TEXT_ALIGN_START}};
    UI_VLIST_RANGE rows = ui_table_begin("Assets##assets", &state->table, columns, 5, GAME_ASSET_COUNT, height);
    if (state->table.sort_changed) {
        g_sorting = &state->table;
        qsort(state->order, GAME_ASSET_COUNT, sizeof(u32), asset_compare);
    }
    for (u32 i = rows.first; i < rows.last; ++i) {
        const u32 index = state->order[i];
        const ASSET asset = asset_get(index);
        char text[96];
        if (ui_table_row_begin(index, state->selected == (i32)index).clicked) state->selected = (i32)index;
        string_format(text, "%s %s", g_kinds[asset.kind].icon, asset.name);
        ui_table_cell(text);
        ui_table_cell(g_kinds[asset.kind].name);
        if (asset.size_kb < 1024) string_format(text, "%u KB", asset.size_kb);
        else string_format(text, "%.1f MB", (f64)asset.size_kb / 1024.0);
        ui_table_cell(text);
        string_format(text, "%u", asset.triangles);
        ui_table_cell(asset.triangles ? text : "");
        string_format(text, "assets/level_%u/%s", index % 7, asset.name);
        ui_table_cell(text);
        ui_table_row_end();
    }
    ui_table_end();
}
#endif  // YUI_YWMAA
