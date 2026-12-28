# Clips in code

Make animations, and copy and change those of models.

```c
#include "systems/animation_clip.h"
```

Making and changing clips in code, such as in a program that edits animations, or for movement that a game works out itself. Clips of models are read only, so copy one first:

```c
ANIMATION_CLIP wave;
animation_clip_init(&wave, "Wave");
const Quaternion up = Quaternion_from_axis_angle(Vector3_create(0, 0, 1), 1.0f, true);
animation_clip_key_set(&wave, animation_joint_find(skeleton, "Hand"), ANIMATION_PATH_ROTATION, 0.5f, up.elements);
animation_clip_event_add(&wave, &(ANIMATION_EVENT){.time = 0.5f, .volume = 1.0f, .name = "hello"});
...
animation_clip_free(&wave);
```

What shows them: [`systems/animation_system.h`](poses.md) without anything else, or [`scene/scene_animation.h`](animation.md) for entities.

### animation_joint_find

```c
u32 animation_joint_find(const SKELETON* skeleton, const char* name);
```

The number of a joint, or `INVALID_ID`.

### animation_clip_find

```c
i32 animation_clip_find(const SKELETON* skeleton, const char* name);
```

The number of a clip, or -1.

### animation_clip_init

```c
void animation_clip_init(ANIMATION_CLIP* out_clip, const char* name);
```

An empty clip.

### animation_clip_free

```c
void animation_clip_free(ANIMATION_CLIP* clip);
```

Gives back what the clip has, but not the clip.

### animation_clip_copy

```c
b8 animation_clip_copy(const ANIMATION_CLIP* clip, ANIMATION_CLIP* out_clip);
```

Another one with the same keys and events. False if there is no memory, and nothing to give back.

### animation_clip_key_set

```c
b8 animation_clip_key_set(ANIMATION_CLIP* clip, u32 joint, E_ANIMATION_PATH path, f32 time, const f32* value);
```

Puts a key at a time, or changes the one that is there. The clip gets longer if it has to.

- `value`: 3 numbers, or 4 for a rotation. In a cubic channel, a new key has flat tangents.

**Returns:** False if the time or a number can't be used, or there is no memory.

### animation_clip_key_remove

```c
b8 animation_clip_key_remove(ANIMATION_CLIP* clip, u32 channel, u32 key);
```

Removes a key of a channel, and the channel with its last one. The clip stays as long as it is.

### animation_clip_channel_find

```c
u32 animation_clip_channel_find(const ANIMATION_CLIP* clip, u32 joint, E_ANIMATION_PATH path);
```

The number of the channel, or `INVALID_ID`.

### animation_clip_event_add

```c
b8 animation_clip_event_add(ANIMATION_CLIP* clip, const ANIMATION_EVENT* event);
```

Adds an event where its time puts it. The clip gets longer if it has to.

### animation_clip_event_remove

```c
b8 animation_clip_event_remove(ANIMATION_CLIP* clip, u32 event);
```

### animation_socket_find

```c
u32 animation_socket_find(const SKELETON* skeleton, const char* name);
```

The number of a socket on a skeleton, or `INVALID_ID`.

### animation_socket_local_matrix

```c
Matrice4 animation_socket_local_matrix(const SKELETON_SOCKET* socket);
```

Local transform matrix of a socket relative to its joint (row-vector convention).

### animation_socket_add

```c
b8 animation_socket_add(SKELETON* skeleton, const SKELETON_SOCKET* socket);
```

Adds a socket to a skeleton (replacing any socket with the same name).
