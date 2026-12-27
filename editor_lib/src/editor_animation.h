#pragma once
// Animations in the editor: which clips a model has, and a look at one in the Viewport without starting the game. The scene isn't
// changed by it, and nothing of it is saved.

#include <defines.h>
#include <assets/asset_registry.h>
#include <core/clock.h>
#include <core/yname.h>
#include <scene/scene_animation.h>

struct EDITOR;

typedef struct EDITOR_ANIMATION {
    //START Of the model that was asked for last, so that not all assets are looked at in every frame
    ASSET_ID mesh;
    u64 revision;
    const char** clips;  // darray
    //END Of the model that was asked for last

    SCENE_ANIMATION* scene;  // beside the editor's tree, from the first look on
    ENTITY_HANDLE entity;    // that is looked at, or none
    yname clip;              // what its Animator had chosen when it began
    native_clock clock;
} EDITOR_ANIMATION;

void editor_animation_destroy(EDITOR_ANIMATION* animation);
/** @brief Before the tree goes. */
void editor_animation_scene_close(struct EDITOR* editor);
/** @brief The names of a model's clips. @param out_names Until the next call. */
u32 editor_animation_clips(struct EDITOR* editor, ASSET_ID mesh, const char* const** out_names);

/** @brief False if the game itself runs in this tree, where the animations move already. */
b8 editor_animation_can_show(const struct EDITOR* editor);
/** @brief Plays the clip that the entity's Animator has. It ends when something else is selected. */
b8 editor_animation_show(struct EDITOR* editor, ENTITY_HANDLE entity);
void editor_animation_hide(struct EDITOR* editor);
b8 editor_animation_is_shown(const struct EDITOR* editor, ENTITY_HANDLE entity);
/** @brief Once per frame, after scene_tree_update. */
void editor_animation_update(struct EDITOR* editor);
/** @brief The same with a time of its own, for tests. */
void editor_animation_step(struct EDITOR* editor, f32 seconds);
/** @brief The buttons under the values of an Animator, for the one selected entity. */
void editor_animation_build(struct EDITOR* editor);
