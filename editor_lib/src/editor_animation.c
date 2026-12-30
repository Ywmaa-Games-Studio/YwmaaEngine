#include "editor_animation.h"

#ifdef YUI_YWMAA
#include "editor_internal.h"

#include <core/engine.h>
#include <math/ymath.h>
#include <ui/ui_icons.h>
#include <ui/ui_widgets.h>

#include <stdio.h>

void editor_animation_scene_close(EDITOR* editor) {
    scene_animation_destroy(editor->animation.scene);
    editor->animation.scene = 0;
    editor->animation.entity = ENTITY_HANDLE_INVALID;
}

//START Looking at one
static const ANIMATOR_COMP* animator_get(const EDITOR* editor, ENTITY_HANDLE entity) {
    const SCENE_TREE* tree = editor->edit.tree;
    return tree ? yworld_get(tree->world, entity, tree->animator) : 0;
}

b8 editor_animation_can_show(const EDITOR* editor) {
    return editor->edit.tree && (!editor->edit.tree->animation || editor->edit.tree->animation == editor->animation.scene);
}

b8 editor_animation_show(EDITOR* editor, ENTITY_HANDLE entity) {
    EDITOR_ANIMATION* animation = &editor->animation;
    const ANIMATOR_COMP* animator = animator_get(editor, entity);
    if (!animator || !editor_animation_can_show(editor)) return false;
    if (!animation->scene) animation->scene = scene_animation_create(&(SCENE_ANIMATION_CONFIG){.tree = editor->edit.tree, .render_scene = editor->viewport.render_scene, .ignores_plays_at_start = true});
    if (!animation->scene) return false;
    editor_animation_hide(editor);
    if (asset_id_is_valid(animator->graph)) {
        // Ensure item exists and trigger loading; scene_animation_update drives the graph.
        scene_animation_pause(animation->scene, entity, false);
        scene_animation_update(animation->scene, 0.0f);
    } else if (!scene_animation_play(animation->scene, entity, 0, animator->is_looping, 0.0f)) {
        return false;
    }
    animation->entity = entity;
    animation->clip = animator->clip;
    animation->graph = animator->graph;
    animation->is_paused = false;
    clock_start(&animation->clock);
    engine_request_redraw();
    return true;
}

void editor_animation_hide(EDITOR* editor) {
    EDITOR_ANIMATION* animation = &editor->animation;
    if (!entity_handle_is_valid(animation->entity)) return;
    if (animation->scene) {
        scene_animation_stop(animation->scene, animation->entity, 0.0f);
        scene_animation_pause(animation->scene, animation->entity, false);
    }
    animation->entity = ENTITY_HANDLE_INVALID;
    animation->graph = ASSET_ID_NONE;
    animation->is_paused = false;
    engine_request_redraw();
}

b8 editor_animation_is_shown(const EDITOR* editor, ENTITY_HANDLE entity) {
    return entity_handle_is_valid(editor->animation.entity) && entity_handle_equals(editor->animation.entity, entity);
}

void editor_animation_step(EDITOR* editor, f32 seconds) {
    EDITOR_ANIMATION* animation = &editor->animation;
    if (!animation->scene) return;
    const ENTITY_HANDLE entity = animation->entity;
    const ANIMATOR_COMP* animator = entity_handle_is_valid(entity) ? animator_get(editor, entity) : 0;
    if (animator) {
        if (editor->edit.selection.count != 1 || !entity_handle_equals(editor->edit.selection.entities[0], entity)) editor_animation_hide(editor);
        else if (!asset_id_equal(animator->graph, animation->graph) || (!asset_id_is_valid(animator->graph) && animator->clip != animation->clip)) {
            if (!editor_animation_show(editor, entity)) editor_animation_hide(editor);
        }
        SCENE_ANIMATION_STATE state;
        if (editor_animation_is_shown(editor, entity) && scene_animation_state_get(animation->scene, entity, &state)) {
            if (asset_id_is_valid(animator->graph)) {
                scene_animation_pause(animation->scene, entity, animation->is_paused);
                if (!animation->is_paused) engine_request_redraw();
            } else {
                // It loops as its switch says now, also after it had come to its end.
                if (!state.is_loading && state.is_looping != animator->is_looping) {
                    scene_animation_play(animation->scene, entity, 0, animator->is_looping, 0.0f);
                    if (!state.has_ended) scene_animation_time_set(animation->scene, entity, state.time);
                    scene_animation_pause(animation->scene, entity, state.is_paused);
                }
                if (!state.is_paused && !state.has_ended) engine_request_redraw();
            }
        }
    } else {
        animation->entity = ENTITY_HANDLE_INVALID;  // it was removed
    }
    scene_animation_update(animation->scene, seconds);
}

void editor_animation_update(EDITOR* editor) {
    EDITOR_ANIMATION* animation = &editor->animation;
    if (!animation->scene) return;
    clock_update(&animation->clock);
    const f32 seconds = YMIN((f32)animation->clock.elapsed, 0.1f);  // it may have been idle
    clock_start(&animation->clock);
    editor_animation_step(editor, seconds);
}

static void graph_controls_build(EDITOR* editor, ENTITY_HANDLE entity, const YANIM_GRAPH* graph, const char* const* clip_names, u32 clip_count) {
    EDITOR_ANIMATION* animation = &editor->animation;
    // Active states for each state machine node.
    for (u32 i = 0; i < graph->node_count; ++i) {
        const YANIM_NODE* n = &graph->nodes[i];
        if (n->type != YANIM_NODE_STATE_MACHINE) continue;
        const yname st = scene_animation_graph_state_get(animation->scene, entity, yname_string(n->name));
        char label[160];
        snprintf(label, sizeof(label), "%s: %s", yname_string(n->name), st != YNAME_NONE ? yname_string(st) : "-");
        editor_muted(ui_label(label));
    }
    // Live parameters.
    for (u32 i = 0; i < graph->param_count; ++i) {
        const YANIM_PARAM_DESC* p = &graph->params[i];
        const char* pname = yname_string(p->name);
        ui_push_id_str(pname);
        UI_BOX* row = ui_row_begin("##graph_param");
        row->size[UI_AXIS_X] = UI_GROW(1);
        row->layout.gap = editor_sizes()->gap_small;
        row->layout.cross_align = UI_ALIGN_CENTER;
        ui_label(pname)->size[UI_AXIS_X] = UI_FIXED(editor_sizes()->font_size * 7.0f);
        if (p->type == YANIM_PARAM_FLOAT) {
            f32 v = scene_animation_float_get(animation->scene, entity, pname);
            b8 changed = (p->max > p->min) ? ui_slider("##val", &v, p->min, p->max) : ui_number_input("##val", &v, 0.05f, -1e9f, 1e9f);
            if (ui_last_box()) ui_last_box()->size[UI_AXIS_X] = UI_GROW(1);
            if (changed) {
                scene_animation_float_set(animation->scene, entity, pname, v);
                engine_request_redraw();
            }
        } else if (p->type == YANIM_PARAM_BOOL) {
            b8 v = scene_animation_bool_get(animation->scene, entity, pname);
            if (ui_checkbox("##val", &v)) {
                scene_animation_bool_set(animation->scene, entity, pname, v);
                engine_request_redraw();
            }
        } else if (p->type == YANIM_PARAM_INT) {
            f32 fv = (f32)scene_animation_int_get(animation->scene, entity, pname);
            if (ui_number_input("##val", &fv, 1.0f, -1e9f, 1e9f)) {
                scene_animation_int_set(animation->scene, entity, pname, (i32)fv);
                engine_request_redraw();
            }
            if (ui_last_box()) ui_last_box()->size[UI_AXIS_X] = UI_GROW(1);
        } else if (p->type == YANIM_PARAM_TRIGGER) {
            if (ui_button("Fire")) {
                scene_animation_trigger_set(animation->scene, entity, pname);
                engine_request_redraw();
            }
        }
        ui_row_end();
        ui_pop_id();
    }
    // Named one-shot / montage slots.
    if (clip_count) {
        u32 slot_ui = 0;
        for (u32 i = 0; i < graph->node_count && slot_ui < 8U; ++i) {
            const YANIM_NODE* n = &graph->nodes[i];
            if (n->type != YANIM_NODE_SLOT) continue;
            const char* sname = yname_string(n->slot.slot_name);
            ui_push_id_str(sname);
            UI_BOX* row = ui_row_begin("##graph_slot");
            row->size[UI_AXIS_X] = UI_GROW(1);
            row->layout.gap = editor_sizes()->gap_small;
            row->layout.cross_align = UI_ALIGN_CENTER;
            ui_label(sname)->size[UI_AXIS_X] = UI_FIXED(editor_sizes()->font_size * 7.0f);
            i32* sel = &animation->slot_clips[slot_ui++];
            if (*sel < 0 || (u32)*sel >= clip_count) *sel = 0;
            ui_combo("##slot_clip", sel, clip_names, clip_count);
            if (ui_last_box()) ui_last_box()->size[UI_AXIS_X] = UI_GROW(1);
            if (ui_button("Play")) {
                scene_animation_slot_play(animation->scene, entity, sname, clip_names[*sel], -1.0f, -1.0f, 1.0f);
                engine_request_redraw();
            }
            ui_row_end();
            ui_pop_id();
        }
    }
}

void editor_animation_build(EDITOR* editor) {
    if (editor->edit.selection.count != 1 || !editor_animation_can_show(editor)) return;
    EDITOR_ANIMATION* animation = &editor->animation;
    const ENTITY_HANDLE entity = editor->edit.selection.entities[0];
    const SCENE_TREE* tree = editor->edit.tree;
    const MESH_INSTANCE_COMP* mesh = yworld_get(tree->world, entity, tree->mesh_instance);
    const ANIMATOR_COMP* animator = animator_get(editor, entity);
    const char* const* names = 0;
    const u32 clip_count = mesh ? edit_clips(&editor->edit, mesh->mesh, &names) : 0;
    if (!mesh || !clip_count) {
        editor_muted(ui_paragraph(mesh ? "The model has no animations." : "It needs a MeshInstance with an animated model."));
        return;
    }
    const b8 uses_graph = animator && asset_id_is_valid(animator->graph);
    SCENE_ANIMATION_STATE state = {0};
    const b8 is_shown = editor_animation_is_shown(editor, entity) && scene_animation_state_get(animation->scene, entity, &state);
    const b8 is_moving = is_shown && (uses_graph ? !animation->is_paused : (!state.is_paused && !state.has_ended));
    UI_BOX* row = ui_row_begin("##animation_preview");
    row->size[UI_AXIS_X] = UI_GROW(1);
    row->layout.gap = editor_sizes()->gap_small;
    row->layout.cross_align = UI_ALIGN_CENTER;
    if (editor_icon_button("##preview_play", is_moving ? UI_ICON_PAUSE : UI_ICON_PLAY, is_moving ? "Pause" : "Show the animation here, without its sounds. The scene stays as it is")) {
        if (uses_graph) {
            if (!is_shown) {
                if (!editor_animation_show(editor, entity)) ui_toast(UI_TOAST_INFO, "The animation graph couldn't be loaded.", 0.0f);
            } else {
                animation->is_paused = !animation->is_paused;
                scene_animation_pause(animation->scene, entity, animation->is_paused);
            }
        } else {
            if (is_moving) scene_animation_pause(animation->scene, entity, true);
            else if (is_shown && !state.has_ended) scene_animation_pause(animation->scene, entity, false);
            else if (!editor_animation_show(editor, entity)) ui_toast(UI_TOAST_INFO, "The model doesn't have this animation, or can't be loaded.", 0.0f);
        }
        clock_start(&animation->clock);
        engine_request_redraw();
    }

    ui_accessible_name(is_moving ? "Pause the preview" : "Preview the animation");
    if (is_shown) {
        if (editor_icon_button("##preview_stop", UI_ICON_SQUARE, "End the preview")) editor_animation_hide(editor);
        if (!uses_graph && state.duration > 0.0f) {
            f32 time = state.time;
            if (ui_slider("##preview_time", &time, 0.0f, state.duration)) {
                scene_animation_pause(animation->scene, entity, true);
                scene_animation_time_set(animation->scene, entity, time);
                engine_request_redraw();
            }
            ui_last_box()->size[UI_AXIS_X] = UI_GROW(1);
            ui_accessible_name("Time in the animation");
            char text[48];
            snprintf(text, sizeof(text), "%.2f / %.2f s", (f64)state.time, (f64)state.duration);
            ui_label(text);
        } else if (uses_graph) {
            editor_muted(ui_label("Graph Preview"));
        }
    } else {
        editor_muted(ui_label("Preview"));
    }
    if (uses_graph && editor_icon_button("##edit_graph", UI_ICON_GIT_BRANCH, "Edit in Animation Graph")) {
        panel_anim_graph_open_id(editor, animator->graph);
    }
    ui_row_end();

    if (uses_graph && is_shown) {
        const YANIM_GRAPH* graph = scene_animation_graph_get(animation->scene, entity);
        if (graph) graph_controls_build(editor, entity, graph, names, clip_count);
    }
}
//END Looking at one
#endif  // YUI_YWMAA
