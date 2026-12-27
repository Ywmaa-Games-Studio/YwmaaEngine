# The engine's components in code

The structs behind Transform, PointLight and the others.

```c
#include "scene/builtin_components.h"
```

The component types of every scene tree ([`scene_tree.h`](scene-tree.md)). They are plain data without pointers. The comment above each one starts with the name it is registered with, which is also its name in files. What files, the Inspector and undo know of them is in `builtin_components.c`. WorldTransform and Hierarchy aren't there: they are made while the program runs.

### TRANSFORM_COMP

```c
typedef struct TRANSFORM_COMP {
    Vector3 position;
    Quaternion rotation;
    Vector3 scale;
} TRANSFORM_COMP;
```

"Transform": where an entity is, relative to its parent. Without one, an entity isn't drawn, and its children are placed as if they were its parent's.

### WORLD_TRANSFORM_COMP

```c
typedef struct WORLD_TRANSFORM_COMP {
    _Alignas(16) Matrice4 matrix;
} WORLD_TRANSFORM_COMP;
```

"WorldTransform": where an entity with a Transform is in the world. [`scene_tree_update`](scene-tree.md#scene_tree_update) adds and writes it, so only read it. Spawning an entity with it (without a value) saves adding it later.

### HIERARCHY_COMP

```c
typedef struct HIERARCHY_COMP {
    ENTITY_HANDLE parent;  // ENTITY_HANDLE_INVALID for a root
    ENTITY_HANDLE first_child;
    ENTITY_HANDLE last_child;
    ENTITY_HANDLE next_sibling;
    ENTITY_HANDLE prev_sibling;
    u32 depth;  // 0 for a root
} HIERARCHY_COMP;
```

"Hierarchy": an entity's place in the tree. Entities without parent and children don't need it. Only read it: [`scene_tree_parent_set`](scene-tree.md#scene_tree_parent_set) and the like change it. If it is added by hand, then without a value.

### NAME_COMP

```c
typedef struct NAME_COMP {
    yname name;
} NAME_COMP;
```

"Name": what people call an entity. Several can have the same one.

### MESH_INSTANCE_COMP

```c
typedef struct MESH_INSTANCE_COMP {
    // A model file, or SCENE_BOX_MESH. A part of a model shows the whole file for now.
    ASSET_ID mesh;
    // A .y_material file for all of the model, or ASSET_ID_NONE for the model's own ones. MeshMaterials goes before it.
    ASSET_ID material_override;
    b8 is_hidden;
} MESH_INSTANCE_COMP;
```

"MeshInstance": shows a model where the entity is.

### MESH_MATERIALS_MAX

```c
#define MESH_MATERIALS_MAX 32
```

More than any model should have, as each costs a draw call.

### MESH_MATERIAL_SLOT

```c
typedef struct MESH_MATERIAL_SLOT {
    // What the model calls it: the key of the part, "mat:Fur", as in the .import file.
    yname slot;
    // A .y_material file. ASSET_ID_NONE: the model's own.
    ASSET_ID material;
} MESH_MATERIAL_SLOT;
```

### MESH_MATERIALS_COMP

```c
typedef struct MESH_MATERIALS_COMP {
    YLIST(MESH_MATERIAL_SLOT, MESH_MATERIALS_MAX) slots;
} MESH_MATERIALS_COMP;
```

"MeshMaterials": other materials for single parts of the entity's MeshInstance. Only entities that need it have one.

### SCENE_BOX_MESH

```c
#define SCENE_BOX_MESH ((ASSET_ID){.hi = 0x7e320c0aeb9e479eULL, .lo = 0x833f4b5c6c3ec864ULL})
```

A box with sides of length 1, which needs no file.

### DIRECTIONAL_LIGHT_COMP

```c
typedef struct DIRECTIONAL_LIGHT_COMP {
    Color color;
} DIRECTIONAL_LIGHT_COMP;
```

"DirectionalLight": the sun. It shines along the entity's -Z axis. If there are several, one is used until it is gone.

### POINT_LIGHT_COMP

```c
typedef struct POINT_LIGHT_COMP {
    Color color;
    // The light fades to nothing at this distance. A smaller range is faster to draw. 0: as far as it can be seen.
    f32 range;
    // The brightness at a distance d is 1 / (falloff_constant + falloff_linear * d + falloff_quadratic * d * d).
    f32 falloff_constant;
    f32 falloff_linear;
    f32 falloff_quadratic;
} POINT_LIGHT_COMP;
```

"PointLight": shines in all directions from where the entity is.

### CAMERA_COMP

```c
typedef struct CAMERA_COMP {
    // From the bottom to the top of the picture.
    f32 fov_degrees;
    f32 near_clip;
    f32 far_clip;
    // If several are active, one is used until it isn't anymore.
    b8 is_active;
} CAMERA_COMP;
```

"Camera": looks along the entity's -Z axis. The scale isn't used.

### SKY_COMP

```c
typedef struct SKY_COMP {
    // A .y_sky file (resources/loaders/sky_loader.h).
    ASSET_ID sky;
} SKY_COMP;
```

"Sky": what is behind everything, and the light that comes from it. If there are several, one is used until it is gone. It needs no Transform.

### TRANSFORM_COMP_DEFAULT

```c
#define TRANSFORM_COMP_DEFAULT ((TRANSFORM_COMP){.rotation = {{{0, 0, 0, 1}}}, .scale = {{{1, 1, 1}}}})
```

What the components have when they are added without a value, and what files leave out. Start with these when setting only some fields. The other components start with zeros.

### DIRECTIONAL_LIGHT_COMP_DEFAULT

```c
#define DIRECTIONAL_LIGHT_COMP_DEFAULT ((DIRECTIONAL_LIGHT_COMP){.color = {{{1, 1, 1, 1}}}})
```

### POINT_LIGHT_COMP_DEFAULT

```c
#define POINT_LIGHT_COMP_DEFAULT ((POINT_LIGHT_COMP){.color = {{{1, 1, 1, 1}}}, .falloff_constant = 1.0f, .falloff_linear = 0.35f, .falloff_quadratic = 0.44f})
```

### CAMERA_COMP_DEFAULT

```c
#define CAMERA_COMP_DEFAULT ((CAMERA_COMP){.fov_degrees = 45.0f, .near_clip = 0.1f, .far_clip = 1000.0f, .is_active = true})
```
