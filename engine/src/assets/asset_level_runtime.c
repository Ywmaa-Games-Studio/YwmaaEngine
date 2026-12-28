#include "assets/asset_memory_analyzer.h"

#include "core/ymemory.h"
#include "renderer/renderer_frontend.h"

void asset_level_budgets_query(LEVEL_MEMORY_BUDGETS* out_budgets) {
    if (!out_budgets) return;
    yzero_memory(out_budgets, sizeof(*out_budgets));

    const u64 scene_cap = ymemory_get_tag_budget(MEMORY_TAG_SCENE);
    const u64 linear_cap = ymemory_get_tag_budget(MEMORY_TAG_LINEAR_ALLOCATOR);
    if (scene_cap && linear_cap) out_budgets->scene_cpu_budget_bytes = YMIN(scene_cap, linear_cap);
    else out_budgets->scene_cpu_budget_bytes = scene_cap ? scene_cap : linear_cap;

    out_budgets->scratch_budget_bytes = ymemory_get_tag_budget(MEMORY_TAG_RESOURCE);

    RHI_VRAM_BUDGET vram = {0};
    if (renderer_vram_budget_get(&vram) && vram.valid && vram.budget_bytes > vram.usage_bytes) {
        out_budgets->has_vram_budget = true;
        out_budgets->vram_available_bytes = vram.budget_bytes - vram.usage_bytes;
    }

    out_budgets->max_geometries = LEVEL_MAX_GEOMETRIES_DEFAULT;
    out_budgets->max_lights = LEVEL_MAX_LIGHTS_DEFAULT;
}
