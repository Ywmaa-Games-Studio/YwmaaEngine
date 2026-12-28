#include "editor_memory_overlay.h"

#include "editor_theme.h"

#include <core/ystring.h>
#include <renderer/renderer_frontend.h>
#include <ui/gui.h>

#ifdef YUI_YWMAA
#include <ui/ui_paint.h>
#include <ui/ui_widgets.h>
#endif
#ifdef YUI_IMGUI
#define CIMGUI_DEFINE_ENUMS_AND_STRUCTS
#include <cimgui.h>
#endif

static const char* format_bytes(u64 bytes, char* buf, u64 cap) {
    (void)cap;
    if (bytes >= GIBIBYTES(1)) {
        string_format(buf, "%.2f GiB", (f64)bytes / (f64)GIBIBYTES(1));
    } else if (bytes >= MEBIBYTES(1)) {
        string_format(buf, "%.2f MiB", (f64)bytes / (f64)MEBIBYTES(1));
    } else if (bytes >= KIBIBYTES(1)) {
        string_format(buf, "%.1f KiB", (f64)bytes / (f64)KIBIBYTES(1));
    } else {
        string_format(buf, "%llu B", (unsigned long long)bytes);
    }
    return buf;
}

void editor_memory_overlay_init(EDITOR_MEMORY_OVERLAY_STATE* overlay) {
    if (!overlay) return;
    yzero_memory(overlay, sizeof(*overlay));
    overlay->selected_tag = -1;
}

static void draw_history_graph(EDITOR_MEMORY_OVERLAY_STATE* overlay, u32 count, f32 max_val, u64 budget, const char* summary_label) {
    const f32 scale = editor_tool_scale();
    (void)scale;  // without a UI there is no graph
#ifdef YUI_YWMAA
    if (gui_is("ywmaa_ui")) {
        const f32 w = 400.0f * scale;
        const f32 h = 110.0f * scale;
        UI_PAINT_LIST* paint = ui_paint_list_begin(144);
        if (paint) {
            const UI_THEME* theme = ui_theme_get();
            Color bg = {{{0.08f, 0.09f, 0.12f, 0.95f}}};
            Color grid = {{{1.0f, 1.0f, 1.0f, 0.10f}}};
            Color line_col = {{{0.34f, 0.72f, 1.0f, 1.0f}}};
            Color budget_col = {{{0.95f, 0.32f, 0.30f, 0.90f}}};
            Color text_col = theme ? theme->text : (Color){{{0.92f, 0.94f, 0.98f, 1.0f}}};
            if (theme && theme->font_size_small > 0.0f) {
                bg = theme->input;
                grid = theme->input_border;
                line_col = theme->accent;
            }
            const f32 font_size = 12.0f * scale, below = font_size + 8.0f;  // the text is at the top
            ui_paint_rect(paint, 0.0f, 0.0f, w, h, 4.0f, bg);
            for (u32 g = 1; g < 4; ++g) {
                f32 gy = h * (f32)g * 0.25f;
                ui_paint_line(paint, 0.0f, gy, w, gy, 1.0f, grid);
            }
            if (budget > 0 && max_val > 0.0f) {
                f32 bf = (f32)budget / max_val;
                if (bf > 1.0f) bf = 1.0f;
                f32 by = h - 4.0f - bf * (h - below);
                ui_paint_line(paint, 0.0f, by, w, by, 1.5f, budget_col);
            }
            if (count == 1 && max_val > 0.0f) {
                f32 vf = overlay->plot_values[0] / max_val;
                f32 vy = h - 4.0f - vf * (h - below);
                ui_paint_line(paint, 2.0f, vy, w - 2.0f, vy, 2.0f, line_col);
            } else if (count > 1 && max_val > 0.0f) {
                f32 dx = (w - 4.0f) / (f32)(count - 1U);
                for (u32 i = 1; i < count; ++i) {
                    f32 v0 = overlay->plot_values[i - 1U] / max_val;
                    f32 v1 = overlay->plot_values[i] / max_val;
                    f32 x0 = 2.0f + (f32)(i - 1U) * dx;
                    f32 x1 = 2.0f + (f32)i * dx;
                    f32 y0 = h - 4.0f - v0 * (h - below);
                    f32 y1 = h - 4.0f - v1 * (h - below);
                    ui_paint_line(paint, x0, y0, x1, y1, 2.0f, line_col);
                }
            }
            ui_paint_text(paint, 6.0f, 4.0f, font_size, text_col, summary_label);
            ui_custom_canvas("mem_history_graph", "Memory History", w, h, paint);
            return;
        }
    }
#endif
#ifdef YUI_IMGUI
    if (gui_is("imgui_ui")) {
        igPlotLines_FloatPtr("##mem_hist", overlay->plot_values, (int)count, 0, summary_label, 0.0f, max_val, (ImVec2_c){0.0f, 110.0f * scale}, (int)sizeof(f32));
        return;
    }
#endif
    gui_label(summary_label);
}

void editor_memory_overlay_build(EDITOR_MEMORY_OVERLAY_STATE* overlay) {
    if (!overlay || !overlay->open) return;

    const f32 scale = editor_tool_scale();
    GUI_WINDOW_CONFIG cfg = {.position = {{{24.0f, 24.0f}}}, .size = {{{460.0f * scale, 540.0f * scale}}}};
    // A larger one is a window of its own: the UI keeps the size that a window had first.
    if (!gui_window_begin_key(scale > 1.0f ? "memory_overlay_large" : "memory_overlay", "Memory Overlay##mem_overlay", &cfg, &overlay->open)) {
        gui_window_end();
        return;
    }

    if (overlay->vram_poll_counter == 0 || (overlay->vram_poll_counter % 15U) == 0) {
        renderer_vram_budget_get(&overlay->vram_budget);
    }
    overlay->vram_poll_counter++;

    MEMORY_HEAP_STATS stats;
    ymemory_heap_stats(&stats);
    char b_used[32], b_peak[32], b_res[32], b_gpu[32], line[256];
    string_format(line, "Heap: %s / peak %s / res %s | reg:%u grow:%u allocs:%llu%s",
                  format_bytes(stats.used, b_used, sizeof(b_used)),
                  format_bytes(stats.used_peak, b_peak, sizeof(b_peak)),
                  format_bytes(stats.reserved, b_res, sizeof(b_res)),
                  stats.region_count, stats.growth_count,
                  (unsigned long long)get_memory_alloc_count(),
                  memory_system_is_locked() ? " [LOCKED]" : "");
    gui_label(line);

    if (overlay->vram_budget.valid) {
        f64 pct = overlay->vram_budget.budget_bytes > 0
            ? 100.0 * (f64)overlay->vram_budget.usage_bytes / (f64)overlay->vram_budget.budget_bytes
            : 0.0;
        string_format(line, "VRAM: %s / %s (%.0f%%) | local %s | GPU_LOCAL %s",
                      format_bytes(overlay->vram_budget.usage_bytes, b_used, sizeof(b_used)),
                      format_bytes(overlay->vram_budget.budget_bytes, b_peak, sizeof(b_peak)),
                      pct,
                      format_bytes(overlay->vram_budget.total_local_bytes, b_res, sizeof(b_res)),
                      format_bytes(ymemory_get_tag_usage(MEMORY_TAG_GPU_LOCAL), b_gpu, sizeof(b_gpu)));
    } else {
        string_format(line, "VRAM (tracked): GPU_LOCAL %s | VULKAN %s | TEXTURE %s",
                      format_bytes(ymemory_get_tag_usage(MEMORY_TAG_GPU_LOCAL), b_used, sizeof(b_used)),
                      format_bytes(ymemory_get_tag_usage(MEMORY_TAG_VULKAN), b_peak, sizeof(b_peak)),
                      format_bytes(ymemory_get_tag_usage(MEMORY_TAG_TEXTURE), b_res, sizeof(b_res)));
    }
    gui_label(line);

#if YMEMORY_DEBUG
    gui_label("Tracking: DEBUG (file:line, guards, 0xDD UAF quarantine)");
#else
    gui_label("Tracking: Release (aggregate stats only)");
#endif

    gui_row_begin();
    if (gui_button_key("mem_sample", "Sample")) {
        ymemory_history_record();
    }
    if (gui_button_key("mem_clear", "Clear")) {
        ymemory_history_clear();
    }
    if (gui_button_key("mem_check", "Check")) {
        overlay->last_check_ran = true;
        overlay->last_check_ok = ymemory_check();
    }
    if (gui_button_key("mem_cp", overlay->has_checkpoint ? "Reset CP" : "Checkpoint")) {
        overlay->checkpoint = ymemory_checkpoint_begin();
        overlay->has_checkpoint = true;
    }
#if YMEMORY_DEBUG
    if (gui_button_key("mem_flush_q", "Flush Q")) {
        ymemory_quarantine_flush();
    }
#endif
    if (scale > 1.0f) {  // no room beside them
        gui_row_end();
        gui_row_begin();
    }
    gui_checkbox_key("mem_show_empty", "All tags", &overlay->show_all_tags);
    gui_row_end();

    if (overlay->last_check_ran) {
        gui_label(overlay->last_check_ok ? "Heap check: OK" : "Heap check: CORRUPTION DETECTED (see log)");
    }

    if (overlay->has_checkpoint) {
        YMEMORY_LEAK_SUMMARY cp_sum;
        u32 cp_count = ymemory_checkpoint_diff(&overlay->checkpoint, &cp_sum, overlay->checkpoint_entries, 16);
        char b_cp[32];
        string_format(line, "Checkpoint: +%llu alloc(s), +%s surviving",
                      (unsigned long long)cp_sum.leak_count,
                      format_bytes(cp_sum.leak_bytes, b_cp, sizeof(b_cp)));
        gui_label(line);
        u32 show = cp_count < 8 ? cp_count : 8;
        for (u32 i = 0; i < show; ++i) {
            const YMEMORY_LEAK_ENTRY* e = &overlay->checkpoint_entries[i];
            string_format(line, "  %s %llu B @ %s:%u",
                          ymemory_tag_name((E_MEMORY_TAG)e->tag),
                          (unsigned long long)e->size,
                          e->file ? e->file : "<unknown>", e->line);
            gui_label(line);
        }
    }

    gui_separator();

    const char* series_items[MEMORY_TAG_MAX_TAGS + 1];
    series_items[0] = "Total Heap";
    for (u32 i = 0; i < MEMORY_TAG_MAX_TAGS; ++i) {
        series_items[i + 1U] = ymemory_tag_name((E_MEMORY_TAG)i);
    }
    i32 combo_idx = overlay->selected_tag + 1;
    if (combo_idx < 0 || combo_idx > MEMORY_TAG_MAX_TAGS) combo_idx = 0;
    if (gui_dropdown_key("mem_series", "Series", &combo_idx, series_items, MEMORY_TAG_MAX_TAGS + 1)) {
        overlay->selected_tag = combo_idx - 1;
    }

    u32 count = ymemory_history_copy(overlay->snapshots, EDITOR_MEMORY_OVERLAY_MAX_SAMPLES);
    f32 max_val = 1024.0f;
    u64 budget = 0;
    u64 cur_bytes = stats.used;
    u64 peak_bytes = stats.used_peak;
    if (overlay->selected_tag >= 0 && overlay->selected_tag < MEMORY_TAG_MAX_TAGS) {
        E_MEMORY_TAG tag = (E_MEMORY_TAG)overlay->selected_tag;
        budget = ymemory_get_tag_budget(tag);
        cur_bytes = ymemory_get_tag_usage(tag);
        peak_bytes = ymemory_get_tag_peak(tag);
    }
    if ((f32)cur_bytes > max_val) max_val = (f32)cur_bytes;
    if ((f32)peak_bytes > max_val) max_val = (f32)peak_bytes;
    if (budget > 0 && (f32)budget > max_val) max_val = (f32)budget;
    for (u32 i = 0; i < count; ++i) {
        u64 val = (overlay->selected_tag >= 0 && overlay->selected_tag < MEMORY_TAG_MAX_TAGS)
            ? overlay->snapshots[i].tag_used[overlay->selected_tag]
            : overlay->snapshots[i].total_used;
        overlay->plot_values[i] = (f32)val;
        if (overlay->plot_values[i] > max_val) max_val = overlay->plot_values[i];
    }
    max_val *= 1.1f;

    char b_cur[32], b_pk[32], b_bud[32], graph_label[160];
    if (budget > 0) {
        string_format(graph_label, "%s: %s (peak %s / budget %s, %u samples)",
                      series_items[combo_idx],
                      format_bytes(cur_bytes, b_cur, sizeof(b_cur)),
                      format_bytes(peak_bytes, b_pk, sizeof(b_pk)),
                      format_bytes(budget, b_bud, sizeof(b_bud)),
                      count);
    } else {
        string_format(graph_label, "%s: %s (peak %s, %u samples)",
                      series_items[combo_idx],
                      format_bytes(cur_bytes, b_cur, sizeof(b_cur)),
                      format_bytes(peak_bytes, b_pk, sizeof(b_pk)),
                      count);
    }
    draw_history_graph(overlay, count, max_val, budget, graph_label);

    gui_separator();
    gui_label("Tags (click to graph):");
    gui_scroll_begin("mem_tag_list", 210.0f * scale);
    for (u32 i = 0; i < MEMORY_TAG_MAX_TAGS; ++i) {
        u64 t_cur = ymemory_get_tag_usage((E_MEMORY_TAG)i);
        u64 t_peak = ymemory_get_tag_peak((E_MEMORY_TAG)i);
        u64 t_budget = ymemory_get_tag_budget((E_MEMORY_TAG)i);
        if (!overlay->show_all_tags && !t_cur && !t_peak && !t_budget) continue;

        gui_id_push((u64)i);
        gui_row_begin();
        char btn_label[48];
        string_format(btn_label, "%s%s", (overlay->selected_tag == (i32)i) ? "> " : "", ymemory_tag_name((E_MEMORY_TAG)i));
        if (gui_button_key("mem_tag_sel", btn_label)) {
            overlay->selected_tag = (i32)i;
        }
        char row_text[128];
        if (t_budget > 0) {
            f64 pct = 100.0 * (f64)t_cur / (f64)t_budget;
            string_format(row_text, "%s / pk %s / bud %s (%.0f%%)",
                          format_bytes(t_cur, b_cur, sizeof(b_cur)),
                          format_bytes(t_peak, b_pk, sizeof(b_pk)),
                          format_bytes(t_budget, b_bud, sizeof(b_bud)),
                          pct);
        } else {
            string_format(row_text, "%s / pk %s",
                          format_bytes(t_cur, b_cur, sizeof(b_cur)),
                          format_bytes(t_peak, b_pk, sizeof(b_pk)));
        }
        gui_label(row_text);
        gui_row_end();
        gui_id_pop();
    }
    gui_scroll_end();

    gui_window_end();
}
