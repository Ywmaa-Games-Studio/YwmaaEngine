# Performance

Show how fast the game runs.

```c
#include "systems/performance_overlay.h"
```

How fast the program runs, in a corner of its window: hidden, only the frame rate, or everything. The engine builds it by itself with whichever UI runs, so every program has it. F3 goes to the next one.

### E_PERFORMANCE_OVERLAY

```c
typedef enum E_PERFORMANCE_OVERLAY {
    PERFORMANCE_OVERLAY_HIDDEN = 0,
    PERFORMANCE_OVERLAY_FPS,
    PERFORMANCE_OVERLAY_DETAILED,
    PERFORMANCE_OVERLAY_COUNT
} E_PERFORMANCE_OVERLAY;
```

### performance_overlay_set

```c
void performance_overlay_set(E_PERFORMANCE_OVERLAY mode);
```

While it is shown, every frame is drawn, also with idle rendering: otherwise there would be nothing to measure.

### performance_overlay_get

```c
E_PERFORMANCE_OVERLAY performance_overlay_get(void);
```

### performance_overlay_next

```c
void performance_overlay_next(void);
```

Hidden, frame rate, detailed, and hidden again.

### performance_overlay_set_by_name

```c
b8 performance_overlay_set_by_name(const char* name);
```

"hidden", "fps" or "detailed", as for --performance=. False: it is none of them, and nothing changes.

### performance_overlay_name

```c
const char* performance_overlay_name(E_PERFORMANCE_OVERLAY mode);
```

### performance_overlay_key_set

```c
void performance_overlay_key_set(E_KEYS key);
```

The key for the next one, F3 if not called. 0: none, such as for a game that needs the key itself.

### performance_overlay_corner_set

```c
void performance_overlay_corner_set(E_UI_COMMON_CORNER corner);
```

At the top right if not called.

### performance_overlay_build

```c
void performance_overlay_build(void);
```

Builds it into the box or window that is being built, in place of the whole window. Call it every frame; in a frame without it, it is in the window again.

### PERFORMANCE_TIMES

```c
typedef struct PERFORMANCE_TIMES {
    f32 fps;         // of the last quarter of a second
    f32 frame_ms;    // the same as a time
    f32 low_fps;     // the slowest hundredth of the frames that are remembered
    f32 slowest_ms;  // of those
} PERFORMANCE_TIMES;
```

From the time between pictures, with all waiting. All 0 until something was measured.

### performance_overlay_times_get

```c
PERFORMANCE_TIMES performance_overlay_times_get(void);
```

Only measured while the overlay is shown.

## For the engine's loop
