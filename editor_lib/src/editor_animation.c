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
    if (!scene_animation_play(animation->scene, entity, 0, animator->is_looping, 0.0f)) return false;
    animation->entity = entity;
    animation->clip = animator->clip;
    clock_start(&animation->clock);
    engine_request_redraw();
    return true;
}

void editor_animation_hide(EDITOR* editor) {
    EDITOR_ANIMATION* animation = &editor->animation;
    if (!entity_handle_is_valid(animation->entity)) return;
    if (animation->scene) scene_animation_stop(animation->scene, animation->entity, 0.0f);
    animation->entity = ENTITY_HANDLE_INVALID;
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
        else if (animator->clip != animation->clip && !editor_animation_show(editor, entity)) editor_animation_hide(editor);
        SCENE_ANIMATION_STATE state;
        if (editor_animation_is_shown(editor, entity) && scene_animation_state_get(animation->scene, entity, &state)) {
            // It loops as its switch says now, also after it had come to its end.
            if (!state.is_loading && state.is_looping != animator->is_looping) {
                scene_animation_play(animation->scene, entity, 0, animator->is_looping, 0.0f);
                if (!state.has_ended) scene_animation_time_set(animation->scene, entity, state.time);
                scene_animation_pause(animation->scene, entity, state.is_paused);
            }
            if (!state.is_paused && !state.has_ended) engine_request_redraw();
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

void editor_animation_build(EDITOR* editor) {
    if (editor->edit.selection.count != 1 || !editor_animation_can_show(editor)) return;
    EDITOR_ANIMATION* animation = &editor->animation;
    const ENTITY_HANDLE entity = editor->edit.selection.entities[0];
    const SCENE_TREE* tree = editor->edit.tree;
    const MESH_INSTANCE_COMP* mesh = yworld_get(tree->world, entity, tree->mesh_instance);
    const char* const* names;
    if (!mesh || !edit_clips(&editor->edit, mesh->mesh, &names)) {
        editor_muted(ui_paragraph(mesh ? "The model has no animations." : "It needs a MeshInstance with an animated model."));
        return;
    }
    SCENE_ANIMATION_STATE state = {0};
    const b8 is_shown = editor_animation_is_shown(editor, entity) && scene_animation_state_get(animation->scene, entity, &state);
    const b8 is_moving = is_shown && !state.is_paused && !state.has_ended;
    UI_BOX* row = ui_row_begin("##animation_preview");
    row->size[UI_AXIS_X] = UI_GROW(1);
    row->layout.gap = editor_sizes()->gap_small;
    row->layout.cross_align = UI_ALIGN_CENTER;
    if (editor_icon_button("##preview_play", is_moving ? UI_ICON_PAUSE : UI_ICON_PLAY, is_moving ? "Pause" : "Show the animation here, without its sounds. The scene stays as it is")) {
        if (is_moving) scene_animation_pause(animation->scene, entity, true);
        else if (is_shown && !state.has_ended) scene_animation_pause(animation->scene, entity, false);
        else if (!editor_animation_show(editor, entity)) ui_toast(UI_TOAST_INFO, "The model doesn't have this animation, or can't be loaded.", 0.0f);
        clock_start(&animation->clock);
        engine_request_redraw();
    }

    ui_accessible_name(is_moving ? "Pause the preview" : "Preview the animation");
    if (is_shown) {
        if (editor_icon_button("##preview_stop", UI_ICON_SQUARE, "End the preview")) editor_animation_hide(editor);
        if (state.duration > 0.0f) {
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
        }
    } else {
        editor_muted(ui_label("Preview"));
    }
    ui_row_end();
}
//END Looking at one
#endif  // YUI_YWMAA
