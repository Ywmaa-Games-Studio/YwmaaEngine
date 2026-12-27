# Vectors and colors

`Vector3`, `Quaternion`, `Color` and the like.

```c
#include "math/math_types.h"
```

### Vector2

```c
typedef struct Vector2 {
    union {
        struct { f32 x, y; };
        struct { f32 r, g; };
        struct { f32 s, t; };
        struct { f32 u, v; };
        f32 elements[2];
    };
} Vector2;
```

### Vector3

```c
typedef struct Vector3 {
    union {
        struct { f32 x, y, z; };
        struct { f32 r, g, b; };
        struct { f32 s, t, p; };
        struct { f32 u, v, w; };
        f32 elements[3];
    };
} Vector3;
```

### Vector4

```c
typedef struct Vector4 {
    union {
        struct { f32 x, y, z, w; };
        struct { f32 r, g, b, a; };
        struct { f32 s, t, p, q; };
        f32 elements[4];
    };
} Vector4;
```

### Quaternion

```c
typedef Vector4 Quaternion;
```

### Color

```c
typedef Vector4 Color;
```

### Matrice4

```c
typedef union Matrice_u {
    f32 data[16];
} Matrice4;
```

### Extents2D

```c
typedef struct Extents2D {
    // The minimum extents of the object.
    Vector2 min;
    // The maximum extents of the object.
    Vector2 max;
} Extents2D;
```

Represents the extents of a 2d object.

### Extents3D

```c
typedef struct Extents3D {
    // The minimum extents of the object.
    Vector3 min;
    // The maximum extents of the object.
    Vector3 max;
} Extents3D;
```

Represents the extents of a 3d object.

### Plane3D

```c
typedef struct Plane3D {
    Vector3 normal;
    f32 distance;
} Plane3D;
```

### Frustum

```c
typedef struct Frustum {
    // Top, bottom, right, left, far, near
    Plane3D sides[6];
} Frustum;
```
