# Lines for finding mistakes

Draw lines, boxes and arrows in the world for one frame.

```c
#include "renderer/debug_lines.h"
```

Lines and simple shapes in the world, for tools and to see what code does: boxes, ranges, paths, gizmos. They only last for one frame: whoever wants to see them adds them again in every update. Only for the main thread. Their colours are exactly as given, without light, tonemapping or bloom, and their width is in pixels. UI panels in the world are always in front of them.

### DEBUG_LINE_STYLE

```c
typedef struct DEBUG_LINE_STYLE {
    // As on the screen (sRGB), 0 to 1. With alpha.
    Vector4 color;
    // In pixels, up to 64. 0: 1.5 pixels.
    f32 width;
    // Shown over everything. Otherwise the world hides what is behind it.
    b8 overlay;
} DEBUG_LINE_STYLE;
```

### debug_line

```c
void debug_line(Vector3 from, Vector3 to, const DEBUG_LINE_STYLE* style);
```

If more than `DEBUG_LINES_MAX` are added in a frame, the rest is left out, with a warning.

### debug_box

```c
void debug_box(Extents3D box, const Matrice4* transform, const DEBUG_LINE_STYLE* style);
```


- `transform`: Of the box. Can be null.

### debug_circle

```c
void debug_circle(Vector3 center, Vector3 normal, f32 radius, const DEBUG_LINE_STYLE* style);
```


- `normal`: The direction the circle faces. Doesn't have to be normalized.

### debug_sphere

```c
void debug_sphere(Vector3 center, f32 radius, const DEBUG_LINE_STYLE* style);
```

Three circles.

### debug_arrow

```c
void debug_arrow(Vector3 from, Vector3 to, const DEBUG_LINE_STYLE* style);
```

### debug_axes

```c
void debug_axes(const Matrice4* transform, f32 length, const DEBUG_LINE_STYLE* style);
```

Arrows for x (red), y (green) and z (blue). Only the style's width and overlay count.

### debug_grid

```c
void debug_grid(Vector3 center, f32 cell_size, u32 cells_per_side, const DEBUG_LINE_STYLE* style);
```

Squares on the ground (x and z) around a center, with `cells_per_side` of them in each direction.

### DEBUG_LINE_STYLE_OVERLAY_BIT

```c
#define DEBUG_LINE_STYLE_OVERLAY_BIT 0x10000u
```
