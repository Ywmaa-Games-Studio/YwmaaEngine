#include "collider_lines.h"

#include "collider_shapes.h"
#include "core/ymemory.h"
#include "math/ymath.h"
#include "scene_bodies.h"

#define SHAPES_MAX 1024U
#define LINES_MAX 20000U  // For one Collider. A large model has more, and debug lines have a limit.

struct COLLIDER_LINES {
    COLLIDER_SHAPES shapes;
    b8 was_tried;
    b8 has_world;
    COLLIDER_SHAPE* used[2][SHAPES_MAX];  // In this frame, and in the last one.
    u32 used_count[2];
    u32 now;
};

typedef struct LINE_CONTEXT {
    const DEBUG_LINE_STYLE* style;
    u32 left;
} LINE_CONTEXT;

COLLIDER_LINES* collider_lines_create(void) {
    COLLIDER_LINES* lines = yallocate(sizeof(COLLIDER_LINES), MEMORY_TAG_PHYSICS);
    if (lines) yzero_memory(lines, sizeof(*lines));
    return lines;
}

static void frame_forget(COLLIDER_LINES* lines, u32 frame) {
    for (u32 i = 0; i < lines->used_count[frame]; ++i) collider_shape_release(&lines->shapes, lines->used[frame][i]);
    lines->used_count[frame] = 0;
}

void collider_lines_destroy(COLLIDER_LINES* lines) {
    if (!lines) return;
    frame_forget(lines, 0);
    frame_forget(lines, 1);
    if (lines->has_world) yphysics_world_destroy(lines->shapes.world);
    yfree(lines);
}

void collider_lines_begin(COLLIDER_LINES* lines) {
    lines->now ^= 1U;
    frame_forget(lines, lines->now);
}

b8 collider_lines_is_area(const SCENE_TREE* tree, ENTITY_HANDLE entity) {
    const ENTITY_HANDLE owner = collider_owner_get(tree, entity);
    return yworld_has(tree->world, owner, tree->trigger_area) && !yworld_has(tree->world, owner, tree->rigid_body);
}

static void line_draw(void* context, Vector3 from, Vector3 to, E_YPHYS_LINE_KIND kind) {
    LINE_CONTEXT* line = context;
    (void)kind;
    if (!line->left) return;
    --line->left;
    debug_line(from, to, line->style);
}

// Its own Collider, or the capsule of a character, whose Colliders aren't used.
static b8 piece_get(const SCENE_TREE* tree, ENTITY_HANDLE entity, COLLIDER_PIECE* out_piece) {
    Matrice4 place;
    if (!scene_tree_matrix_get(tree, entity, true, &place)) return false;
    const CHARACTER_CONTROLLER_COMP* character = yworld_get(tree->world, entity, tree->character_controller);
    if (character && yworld_has(tree->world, entity, tree->transform)) {
        f32 height, radius;
        character_size_get(character, &place, &height, &radius);
        const Vector3 up = character_up_get(character);
        const Vector3 feet = {{{place.data[12], place.data[13], place.data[14]}}};
        // The half turn between Y and `up`: around the middle of the two.
        const Vector3 middle = Vector3_add(up, (Vector3){{{0, 1, 0}}});
        const Quaternion turn = Vector3_length_squared(middle) > 0.0001f ? Quaternion_normalize((Quaternion){middle.x, middle.y, middle.z, 0.0f}) : (Quaternion){1, 0, 0, 0};
        const b8 is_ball = height * 0.5f - radius < 0.001f;
        *out_piece = (COLLIDER_PIECE){.shape = is_ball ? COLLIDER_SPHERE : COLLIDER_CAPSULE, .size = {{{radius, is_ball ? 0.0f : height * 0.5f - radius, 0.0f}}},
                                      .density = 1000.0f, .position = Vector3_add(feet, Vector3_multiply_scalar(up, height * 0.5f)), .rotation = turn};
        return true;
    }
    const COLLIDER_COMP* collider = yworld_get(tree->world, entity, tree->collider);
    const ENTITY_HANDLE owner = collider_owner_get(tree, entity);
    if (!collider || (yworld_has(tree->world, owner, tree->character_controller) && yworld_has(tree->world, owner, tree->transform))) return false;
    const RIGID_BODY_COMP* rigid = yworld_get(tree->world, owner, tree->rigid_body);
    const b8 has_no_meshes = collider_lines_is_area(tree, entity) || (rigid && rigid->type == RIGID_BODY_DYNAMIC);
    u32 flags;
    return collider_piece_create(collider, yworld_get(tree->world, entity, tree->mesh_instance), &place, has_no_meshes, out_piece, &flags);
}

void collider_lines_draw(COLLIDER_LINES* lines, const SCENE_TREE* tree, ENTITY_HANDLE entity, const DEBUG_LINE_STYLE* style) {
    COLLIDER_PIECE piece;
    if (lines->used_count[lines->now] == SHAPES_MAX || !piece_get(tree, entity, &piece)) return;
    // Only when there is something to show, as it loads the library.
    if (!lines->was_tried && yphysics_is_available()) lines->has_world = yphysics_world_create(&(YPHYSICS_WORLD_CONFIG){.max_bodies = 1, .max_shapes = SHAPES_MAX * 4U, .single_threaded = true}, &lines->shapes.world);
    lines->was_tried = true;
    if (!lines->has_world) return;
    // Moving it needs no other shape.
    const Vector3 position = piece.position;
    const Quaternion rotation = piece.rotation;
    piece.position = Vector3_zero();
    piece.rotation = Quaternion_identity();
    COLLIDER_SHAPE* shape = collider_shape_take(&lines->shapes, &piece, 1);
    if (!shape) return;
    lines->used[lines->now][lines->used_count[lines->now]++] = shape;
    if (!shape->shape.generation) return;
    LINE_CONTEXT context = {style, LINES_MAX};
    yphysics_shape_lines_get(lines->shapes.world, shape->shape, position, rotation, 0, line_draw, &context);
}
