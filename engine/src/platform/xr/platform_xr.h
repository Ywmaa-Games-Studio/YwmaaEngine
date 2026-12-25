#pragma once

/**
 * OpenXR platform layer.
 *
 * Owns the OpenXR loader, instance, session, frame timing, head/eye poses and controller
 * input (fed into the input system). The renderer plugin owns everything graphics-API specific:
 * it creates its device through OpenXR, creates the session with its graphics binding
 * (platform_xr_session_create), and owns the swapchains it renders the eyes into.
 *
 * XR is optional: request it with platform_xr_request() before the engine starts. When no
 * OpenXR loader/runtime/headset is available, the engine keeps running in desktop/phone mode.
 */

#include "defines.h"
#include "math/math_types.h"

// Function pointers are loaded at runtime (the loader is optional), never linked.
#ifndef XR_NO_PROTOTYPES
#define XR_NO_PROTOTYPES
#endif
#include <openxr/openxr.h>

#define PLATFORM_XR_MAX_EYES 2
// The eyes, and quad layers over them.
#define PLATFORM_XR_MAX_LAYERS 32

struct FRAME_DATA;

typedef struct PLATFORM_XR_EYE {
    /** @brief Eye pose in the XR tracking space (meters). */
    Vector3 position;
    Quaternion orientation;
    /** @brief Field of view angles in radians (left/down are negative). */
    f32 angle_left;
    f32 angle_right;
    f32 angle_up;
    f32 angle_down;
} PLATFORM_XR_EYE;

/** @brief A picture on a rectangle in the tracking space, which the compositor draws over the eyes. Shown only from its front, +Z. */
typedef struct PLATFORM_XR_QUAD_LAYER {
    XrSwapchain swapchain;
    /** @brief The part of the swapchain's image to show, in pixels from its top left. */
    i32 x, y, width, height;
    /** @brief The centre, in meters. */
    Vector3 position;
    Quaternion orientation;
    /** @brief In meters. */
    Vector2 size;
    /** @brief False: the colours have their alpha multiplied in. */
    b8 straight_alpha;
} PLATFORM_XR_QUAD_LAYER;

typedef enum E_PLATFORM_XR_FRAME_RESULT {
    /** @brief No frame was started (session not running). Don't render and don't end the frame. */
    PLATFORM_XR_FRAME_SKIPPED,
    /** @brief A frame was started but nothing should be rendered; end it right away without layers. */
    PLATFORM_XR_FRAME_NO_RENDER,
    /** @brief A frame was started and eye views were located: render the eyes, then end the frame. */
    PLATFORM_XR_FRAME_RENDER
} E_PLATFORM_XR_FRAME_RESULT;

/**
 * @brief Asks the engine to run in XR. Must be called before the engine starts.
 */
YAPI void platform_xr_request(void);
YAPI b8 platform_xr_requested(void);

// XR system, registered by the systems manager when XR is requested.
b8 platform_xr_system_startup(u64* memory_requirement, void* state, void* config);
void platform_xr_system_shutdown(void* state);
b8 platform_xr_system_update(void* state, const struct FRAME_DATA* p_frame_data);

/** @brief True when an XR instance and headset are available, i.e. the renderer should render in XR. */
YAPI b8 platform_xr_available(void);
/** @brief True while the session is running (frames should be submitted). */
YAPI b8 platform_xr_session_running(void);

// For the renderer plugin.
YAPI XrInstance platform_xr_instance_get(void);
YAPI XrSystemId platform_xr_system_id_get(void);
YAPI XrSession platform_xr_session_get(void);
YAPI PFN_xrGetInstanceProcAddr platform_xr_get_instance_proc_addr(void);
/** @brief True if the runtime can say where the eyes see less detail, as a Vulkan density map (XR_FB_foveation and what it needs). */
YAPI b8 platform_xr_has_foveation(void);

/**
 * @brief Creates the session once the renderer has its device.
 *
 * @param graphics_binding The graphics API binding struct, e.g. XrGraphicsBindingVulkan2KHR.
 * @return True on success; otherwise false.
 */
YAPI b8 platform_xr_session_create(const void* graphics_binding);
/** @brief Destroys the session, must be called before the renderer destroys its device. */
YAPI void platform_xr_session_destroy(void);

/**
 * @brief Waits for and begins the next XR frame, and locates the eyes for it.
 */
YAPI E_PLATFORM_XR_FRAME_RESULT platform_xr_frame_begin(void);
/**
 * @brief Ends the frame started by platform_xr_frame_begin.
 *
 * @param eyes_swapchain The images that were rendered into, with a layer for each eye, or XR_NULL_HANDLE to submit no layers.
 * @param width The width of the rendered eye images.
 * @param height The height of the rendered eye images.
 * @param quads Drawn over the eyes, the first one at the bottom. Can be 0.
 * @param quad_count At most platform_xr_max_quad_layers_get().
 */
YAPI b8 platform_xr_frame_end(XrSwapchain eyes_swapchain, u32 width, u32 height, const PLATFORM_XR_QUAD_LAYER* quads, u32 quad_count);

/** @brief How many quad layers a frame can have. 0 if the runtime refused some in this session. */
YAPI u32 platform_xr_max_quad_layers_get(void);

/** @brief The number of eyes located for the current frame. */
YAPI u32 platform_xr_eye_count(void);
YAPI b8 platform_xr_eye_get(u32 eye, PLATFORM_XR_EYE* out_eye);
