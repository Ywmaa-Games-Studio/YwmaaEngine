/* PLATFORM XR.c
 *   by Youssef Abdelkareem (ywmaa)
 *
 * Description:
 *   OpenXR Platform Layer (Linux PC VR and Android standalone headsets)
**/

#include "platform_xr.h"

#include "core/logger.h"
#include "core/version.h"
#include "core/event.h"
#include "core/ymemory.h"
#include "core/ystring.h"
#include "input/input.h"
#include "xr_hands.h"

static b8 xr_requested = false;

void platform_xr_request(void) {
    xr_requested = true;
}

b8 platform_xr_requested(void) {
    return xr_requested;
}

#if defined(YPLATFORM_LINUX)

#include <dlfcn.h>

#if defined(YPLATFORM_ANDROID)
#include <jni.h>
#define XR_USE_PLATFORM_ANDROID
#include <openxr/openxr_platform.h>
#include "platform/android/platform_android.h"
#define XR_LOADER_LIBRARY_NAMES {"libopenxr_loader.so"}
#else
#define XR_LOADER_LIBRARY_NAMES {"libopenxr_loader.so.1", "libopenxr_loader.so"}
#endif

// Loaded with xrGetInstanceProcAddr once the instance exists.
#define XR_INSTANCE_FUNCTIONS(X)              \
    X(xrDestroyInstance)                      \
    X(xrGetInstanceProperties)                \
    X(xrResultToString)                       \
    X(xrGetSystem)                            \
    X(xrGetSystemProperties)                  \
    X(xrEnumerateEnvironmentBlendModes)       \
    X(xrCreateSession)                        \
    X(xrDestroySession)                       \
    X(xrBeginSession)                         \
    X(xrEndSession)                           \
    X(xrPollEvent)                            \
    X(xrCreateReferenceSpace)                 \
    X(xrDestroySpace)                         \
    X(xrLocateSpace)                          \
    X(xrWaitFrame)                            \
    X(xrBeginFrame)                           \
    X(xrEndFrame)                             \
    X(xrLocateViews)                          \
    X(xrStringToPath)                         \
    X(xrCreateActionSet)                      \
    X(xrDestroyActionSet)                     \
    X(xrCreateAction)                         \
    X(xrSuggestInteractionProfileBindings)    \
    X(xrAttachSessionActionSets)              \
    X(xrSyncActions)                          \
    X(xrGetActionStateBoolean)                \
    X(xrGetActionStateFloat)                  \
    X(xrGetActionStateVector2f)               \
    X(xrGetActionStatePose)                   \
    X(xrGetCurrentInteractionProfile)         \
    X(xrCreateActionSpace)

#define XR_DECLARE_FUNCTION(name) static PFN_##name name = 0;
static PFN_xrGetInstanceProcAddr xrGetInstanceProcAddr = 0;
static PFN_xrEnumerateInstanceExtensionProperties xrEnumerateInstanceExtensionProperties = 0;
static PFN_xrCreateInstance xrCreateInstance = 0;
XR_INSTANCE_FUNCTIONS(XR_DECLARE_FUNCTION)
// Of XR_EXT_hand_tracking, 0 without it.
XR_DECLARE_FUNCTION(xrCreateHandTrackerEXT)
XR_DECLARE_FUNCTION(xrDestroyHandTrackerEXT)
XR_DECLARE_FUNCTION(xrLocateHandJointsEXT)
// Of XR_META_simultaneous_hands_and_controllers, 0 without it.
XR_DECLARE_FUNCTION(xrResumeSimultaneousHandsAndControllersTrackingMETA)

typedef enum E_XR_ACTION {
    XR_ACTION_GRIP_POSE,
    XR_ACTION_AIM_POSE,
    XR_ACTION_THUMBSTICK,
    XR_ACTION_TRIGGER,
    XR_ACTION_GRIP,
    XR_ACTION_PRIMARY,
    XR_ACTION_SECONDARY,
    XR_ACTION_THUMBSTICK_CLICK,
    XR_ACTION_MENU,
    XR_ACTION_DETACHED_POSE,  // of a controller that isn't held; only with has_detached
    XR_ACTION_COUNT
} E_XR_ACTION;

typedef struct XR_ACTION_INFO {
    const char* name;
    const char* localized_name;
    XrActionType type;
} XR_ACTION_INFO;

static const XR_ACTION_INFO action_infos[XR_ACTION_COUNT] = {
    {"grip_pose", "Grip Pose", XR_ACTION_TYPE_POSE_INPUT},
    {"aim_pose", "Aim Pose", XR_ACTION_TYPE_POSE_INPUT},
    {"thumbstick", "Thumbstick", XR_ACTION_TYPE_VECTOR2F_INPUT},
    {"trigger", "Trigger", XR_ACTION_TYPE_FLOAT_INPUT},
    {"grip", "Grip", XR_ACTION_TYPE_FLOAT_INPUT},
    {"primary_button", "Primary Button", XR_ACTION_TYPE_BOOLEAN_INPUT},
    {"secondary_button", "Secondary Button", XR_ACTION_TYPE_BOOLEAN_INPUT},
    {"thumbstick_click", "Thumbstick Click", XR_ACTION_TYPE_BOOLEAN_INPUT},
    {"menu_button", "Menu Button", XR_ACTION_TYPE_BOOLEAN_INPUT},
    {"detached_pose", "Detached Pose", XR_ACTION_TYPE_POSE_INPUT},
};

typedef struct XR_BINDING {
    E_XR_ACTION action;
    const char* path;
} XR_BINDING;

typedef struct PLATFORM_XR_STATE {
    void* loader_library;
    XrInstance instance;
    XrSystemId system_id;
    XrEnvironmentBlendMode blend_mode;
    u32 max_layers;

    XrSession session;
    XrSessionState session_state;
    b8 session_running;
    // The tracking space everything is located in, and the head inside it.
    XrSpace app_space;
    XrSpace view_space;

    XrActionSet action_set;
    XrAction actions[XR_ACTION_COUNT];
    XrPath hand_paths[XR_HAND_COUNT];
    XrSpace hand_spaces[XR_HAND_COUNT];
    XrSpace aim_spaces[XR_HAND_COUNT];

    // Tracked hands, all optional.
    b8 has_hand_tracking;
    b8 has_hand_aim;     // the runtime says where hands point and what pinches
    b8 has_hand_source;  // it can leave out hands made up from controllers
    b8 has_simultaneous;  // it can track a hand on one side and a controller on the other
    b8 has_detached;      // it tells controllers that aren't held apart
    b8 is_simultaneous;   // in this session
    b8 has_foveation;     // it draws less detail at the edge of view, with a Vulkan density map
    XrHandTrackerEXT hand_trackers[XR_HAND_COUNT];
    XR_HAND_KEEPER hand_keepers[XR_HAND_COUNT];
    XrTime input_time;  // of the last update
    XrPath simple_profile;
    b8 is_generic_controller[XR_HAND_COUNT];

    // Current frame.
    b8 frame_begun;
    b8 first_frame_submitted;
    b8 quads_refused;  // in this session
    XrTime predicted_display_time;
    u32 eye_count;
    XrView eyes[PLATFORM_XR_MAX_EYES];
} PLATFORM_XR_STATE;

static PLATFORM_XR_STATE* state_ptr = 0;

static b8 xr_check(XrResult result, const char* what) {
    if (XR_SUCCEEDED(result)) {
        return true;
    }
    char result_string[XR_MAX_RESULT_STRING_SIZE] = "unknown";
    if (xrResultToString && state_ptr && state_ptr->instance) {
        xrResultToString(state_ptr->instance, result, result_string);
    }
    PRINT_ERROR("OpenXR %s failed: %s (%d)", what, result_string, result);
    return false;
}

static b8 load_loader(void) {
    const char* names[] = XR_LOADER_LIBRARY_NAMES;
    for (u32 i = 0; i < sizeof(names) / sizeof(names[0]) && !state_ptr->loader_library; ++i) {
        state_ptr->loader_library = dlopen(names[i], RTLD_NOW | RTLD_LOCAL);
    }
    if (!state_ptr->loader_library) {
        PRINT_WARNING("OpenXR loader not found (%s).", dlerror());
        return false;
    }

    xrGetInstanceProcAddr = (PFN_xrGetInstanceProcAddr)dlsym(state_ptr->loader_library, "xrGetInstanceProcAddr");
    if (!xrGetInstanceProcAddr) {
        PRINT_ERROR("OpenXR loader has no xrGetInstanceProcAddr.");
        return false;
    }

#if defined(YPLATFORM_ANDROID)
    // The Android loader needs the JNI handles before anything else.
    PFN_xrInitializeLoaderKHR xrInitializeLoaderKHR = 0;
    xrGetInstanceProcAddr(XR_NULL_HANDLE, "xrInitializeLoaderKHR", (PFN_xrVoidFunction*)&xrInitializeLoaderKHR);
    if (!xrInitializeLoaderKHR) {
        PRINT_ERROR("OpenXR loader has no xrInitializeLoaderKHR.");
        return false;
    }
    void* vm = 0;
    void* activity = 0;
    platform_android_jni_get(&vm, &activity);
    XrLoaderInitInfoAndroidKHR loader_init = {XR_TYPE_LOADER_INIT_INFO_ANDROID_KHR};
    loader_init.applicationVM = vm;
    loader_init.applicationContext = activity;
    if (!xr_check(xrInitializeLoaderKHR((const XrLoaderInitInfoBaseHeaderKHR*)&loader_init), "xrInitializeLoaderKHR")) {
        return false;
    }
#endif

    xrGetInstanceProcAddr(XR_NULL_HANDLE, "xrEnumerateInstanceExtensionProperties", (PFN_xrVoidFunction*)&xrEnumerateInstanceExtensionProperties);
    xrGetInstanceProcAddr(XR_NULL_HANDLE, "xrCreateInstance", (PFN_xrVoidFunction*)&xrCreateInstance);
    return xrEnumerateInstanceExtensionProperties && xrCreateInstance;
}

static b8 extension_available(const XrExtensionProperties* extensions, u32 count, const char* name) {
    for (u32 i = 0; i < count; ++i) {
        if (strings_equal(extensions[i].extensionName, name)) {
            return true;
        }
    }
    return false;
}

static b8 create_instance(const char* application_name) {
    u32 extension_count = 0;
    if (!xr_check(xrEnumerateInstanceExtensionProperties(0, 0, &extension_count, 0), "xrEnumerateInstanceExtensionProperties")) {
        return false;
    }
    XrExtensionProperties* extensions = yallocate_aligned(sizeof(XrExtensionProperties) * extension_count, 8, MEMORY_TAG_ARRAY);
    for (u32 i = 0; i < extension_count; ++i) {
        extensions[i] = (XrExtensionProperties){XR_TYPE_EXTENSION_PROPERTIES};
    }
    xrEnumerateInstanceExtensionProperties(0, extension_count, &extension_count, extensions);

    const char* required_extensions[] = {
        // XR_KHR_VULKAN_ENABLE2_EXTENSION_NAME, the macro needs the Vulkan headers.
        "XR_KHR_vulkan_enable2",
#if defined(YPLATFORM_ANDROID)
        XR_KHR_ANDROID_CREATE_INSTANCE_EXTENSION_NAME,
#endif
    };
    u32 required_count = sizeof(required_extensions) / sizeof(required_extensions[0]);
    b8 all_found = true;
    for (u32 i = 0; i < required_count; ++i) {
        if (!extension_available(extensions, extension_count, required_extensions[i])) {
            PRINT_ERROR("OpenXR runtime is missing required extension: %s", required_extensions[i]);
            all_found = false;
        }
    }
    state_ptr->has_hand_tracking = extension_available(extensions, extension_count, XR_EXT_HAND_TRACKING_EXTENSION_NAME);
    state_ptr->has_hand_aim = state_ptr->has_hand_tracking && extension_available(extensions, extension_count, XR_FB_HAND_TRACKING_AIM_EXTENSION_NAME);
    state_ptr->has_hand_source = state_ptr->has_hand_tracking && extension_available(extensions, extension_count, XR_EXT_HAND_TRACKING_DATA_SOURCE_EXTENSION_NAME);
    state_ptr->has_simultaneous = state_ptr->has_hand_tracking && extension_available(extensions, extension_count, XR_META_SIMULTANEOUS_HANDS_AND_CONTROLLERS_EXTENSION_NAME);
    state_ptr->has_detached = state_ptr->has_simultaneous && extension_available(extensions, extension_count, XR_META_DETACHED_CONTROLLERS_EXTENSION_NAME);
    // XR_FB_FOVEATION_VULKAN_EXTENSION_NAME needs the Vulkan headers.
    const char* foveation_extensions[] = {XR_FB_SWAPCHAIN_UPDATE_STATE_EXTENSION_NAME, XR_FB_FOVEATION_EXTENSION_NAME, XR_FB_FOVEATION_CONFIGURATION_EXTENSION_NAME, "XR_FB_foveation_vulkan"};
    u32 foveation_count = sizeof(foveation_extensions) / sizeof(foveation_extensions[0]);
    state_ptr->has_foveation = true;
    for (u32 i = 0; i < foveation_count; ++i) {
        state_ptr->has_foveation = state_ptr->has_foveation && extension_available(extensions, extension_count, foveation_extensions[i]);
    }
    yfree(extensions);
    if (!all_found) {
        return false;
    }

    const char* enabled_extensions[sizeof(required_extensions) / sizeof(required_extensions[0]) + 5 + sizeof(foveation_extensions) / sizeof(foveation_extensions[0])];
    u32 enabled_count = 0;
    for (; enabled_count < required_count; ++enabled_count) enabled_extensions[enabled_count] = required_extensions[enabled_count];
    if (state_ptr->has_hand_tracking) enabled_extensions[enabled_count++] = XR_EXT_HAND_TRACKING_EXTENSION_NAME;
    if (state_ptr->has_hand_aim) enabled_extensions[enabled_count++] = XR_FB_HAND_TRACKING_AIM_EXTENSION_NAME;
    if (state_ptr->has_hand_source) enabled_extensions[enabled_count++] = XR_EXT_HAND_TRACKING_DATA_SOURCE_EXTENSION_NAME;
    if (state_ptr->has_simultaneous) enabled_extensions[enabled_count++] = XR_META_SIMULTANEOUS_HANDS_AND_CONTROLLERS_EXTENSION_NAME;
    if (state_ptr->has_detached) enabled_extensions[enabled_count++] = XR_META_DETACHED_CONTROLLERS_EXTENSION_NAME;
    for (u32 i = 0; i < foveation_count && state_ptr->has_foveation; ++i) enabled_extensions[enabled_count++] = foveation_extensions[i];

    XrInstanceCreateInfo create_info = {XR_TYPE_INSTANCE_CREATE_INFO};
    string_ncopy(create_info.applicationInfo.applicationName, application_name ? application_name : "Ywmaa Engine", XR_MAX_APPLICATION_NAME_SIZE - 1);
    create_info.applicationInfo.applicationVersion = 1;
    string_ncopy(create_info.applicationInfo.engineName, "Ywmaa Engine", XR_MAX_ENGINE_NAME_SIZE - 1);
    create_info.applicationInfo.engineVersion = yengine_version().packed;
    // 1.0 is the most widely supported, nothing newer is needed.
    create_info.applicationInfo.apiVersion = XR_API_VERSION_1_0;
    create_info.enabledExtensionCount = enabled_count;
    create_info.enabledExtensionNames = enabled_extensions;

#if defined(YPLATFORM_ANDROID)
    void* vm = 0;
    void* activity = 0;
    platform_android_jni_get(&vm, &activity);
    XrInstanceCreateInfoAndroidKHR android_info = {XR_TYPE_INSTANCE_CREATE_INFO_ANDROID_KHR};
    android_info.applicationVM = vm;
    android_info.applicationActivity = activity;
    create_info.next = &android_info;
#endif

    XrResult result = xrCreateInstance(&create_info, &state_ptr->instance);
    if (!XR_SUCCEEDED(result) && enabled_count > required_count) {
        PRINT_WARNING("OpenXR: trying again without hand tracking and foveation (%d).", result);
        state_ptr->has_hand_tracking = state_ptr->has_hand_aim = state_ptr->has_hand_source = false;
        state_ptr->has_simultaneous = state_ptr->has_detached = state_ptr->has_foveation = false;
        create_info.enabledExtensionCount = required_count;
        result = xrCreateInstance(&create_info, &state_ptr->instance);
    }
    if (!xr_check(result, "xrCreateInstance")) {
        return false;
    }

#define XR_LOAD_FUNCTION(name)                                                                        \
    if (!XR_SUCCEEDED(xrGetInstanceProcAddr(state_ptr->instance, #name, (PFN_xrVoidFunction*)&name))) { \
        PRINT_ERROR("Failed to load OpenXR function " #name);                                         \
        return false;                                                                                 \
    }
    XR_INSTANCE_FUNCTIONS(XR_LOAD_FUNCTION)
#undef XR_LOAD_FUNCTION

    if (state_ptr->has_hand_tracking) {
        xrGetInstanceProcAddr(state_ptr->instance, "xrCreateHandTrackerEXT", (PFN_xrVoidFunction*)&xrCreateHandTrackerEXT);
        xrGetInstanceProcAddr(state_ptr->instance, "xrDestroyHandTrackerEXT", (PFN_xrVoidFunction*)&xrDestroyHandTrackerEXT);
        xrGetInstanceProcAddr(state_ptr->instance, "xrLocateHandJointsEXT", (PFN_xrVoidFunction*)&xrLocateHandJointsEXT);
        state_ptr->has_hand_tracking = xrCreateHandTrackerEXT && xrDestroyHandTrackerEXT && xrLocateHandJointsEXT;
    }
    if (state_ptr->has_simultaneous) {
        xrGetInstanceProcAddr(state_ptr->instance, "xrResumeSimultaneousHandsAndControllersTrackingMETA", (PFN_xrVoidFunction*)&xrResumeSimultaneousHandsAndControllersTrackingMETA);
    }

    XrInstanceProperties properties = {XR_TYPE_INSTANCE_PROPERTIES};
    if (XR_SUCCEEDED(xrGetInstanceProperties(state_ptr->instance, &properties))) {
        PRINT_INFO("OpenXR runtime: %s %u.%u.%u", properties.runtimeName,
                   XR_VERSION_MAJOR(properties.runtimeVersion), XR_VERSION_MINOR(properties.runtimeVersion), XR_VERSION_PATCH(properties.runtimeVersion));
    }
    return true;
}

static b8 get_system(void) {
    XrSystemGetInfo system_info = {XR_TYPE_SYSTEM_GET_INFO};
    system_info.formFactor = XR_FORM_FACTOR_HEAD_MOUNTED_DISPLAY;
    XrResult result = xrGetSystem(state_ptr->instance, &system_info, &state_ptr->system_id);
    if (result == XR_ERROR_FORM_FACTOR_UNAVAILABLE) {
        PRINT_WARNING("OpenXR: no headset is connected.");
        return false;
    }
    if (!xr_check(result, "xrGetSystem")) {
        return false;
    }

    state_ptr->max_layers = XR_MIN_COMPOSITION_LAYERS_SUPPORTED;
    XrSystemProperties properties = {XR_TYPE_SYSTEM_PROPERTIES};
    XrSystemHandTrackingPropertiesEXT hand_properties = {XR_TYPE_SYSTEM_HAND_TRACKING_PROPERTIES_EXT};
    XrSystemSimultaneousHandsAndControllersPropertiesMETA simultaneous_properties = {XR_TYPE_SYSTEM_SIMULTANEOUS_HANDS_AND_CONTROLLERS_PROPERTIES_META};
    if (state_ptr->has_hand_tracking) properties.next = &hand_properties;
    if (state_ptr->has_simultaneous) hand_properties.next = &simultaneous_properties;
    if (XR_SUCCEEDED(xrGetSystemProperties(state_ptr->instance, state_ptr->system_id, &properties))) {
        PRINT_INFO("OpenXR headset: %s", properties.systemName);
        state_ptr->max_layers = YMIN(properties.graphicsProperties.maxLayerCount, PLATFORM_XR_MAX_LAYERS);
    }
    state_ptr->has_hand_tracking = state_ptr->has_hand_tracking && hand_properties.supportsHandTracking;
    state_ptr->has_simultaneous = state_ptr->has_simultaneous && state_ptr->has_hand_tracking && simultaneous_properties.supportsSimultaneousHandsAndControllers &&
                                  xrResumeSimultaneousHandsAndControllersTrackingMETA;
    state_ptr->has_detached = state_ptr->has_detached && state_ptr->has_simultaneous;
    PRINT_INFO("OpenXR hand tracking: %s.", state_ptr->has_simultaneous ? "yes, also with one controller" : (state_ptr->has_hand_tracking ? "yes" : "no"));

    // Use the runtime's preferred blend mode (opaque for VR headsets).
    u32 blend_mode_count = 0;
    XrEnvironmentBlendMode blend_modes[8];
    state_ptr->blend_mode = XR_ENVIRONMENT_BLEND_MODE_OPAQUE;
    if (XR_SUCCEEDED(xrEnumerateEnvironmentBlendModes(state_ptr->instance, state_ptr->system_id, XR_VIEW_CONFIGURATION_TYPE_PRIMARY_STEREO, 8, &blend_mode_count, blend_modes)) && blend_mode_count > 0) {
        state_ptr->blend_mode = blend_modes[0];
    }
    return true;
}

static XrPath path_get(const char* path_string) {
    XrPath path = XR_NULL_PATH;
    xrStringToPath(state_ptr->instance, path_string, &path);
    return path;
}

static b8 suggest_bindings(const char* profile, const XR_BINDING* bindings, u32 count) {
    XrActionSuggestedBinding suggested[32];
    for (u32 i = 0; i < count; ++i) {
        suggested[i].action = state_ptr->actions[bindings[i].action];
        suggested[i].binding = path_get(bindings[i].path);
    }

    XrInteractionProfileSuggestedBinding info = {XR_TYPE_INTERACTION_PROFILE_SUGGESTED_BINDING};
    info.interactionProfile = path_get(profile);
    info.suggestedBindings = suggested;
    info.countSuggestedBindings = count;
    XrResult result = xrSuggestInteractionProfileBindings(state_ptr->instance, &info);
    if (!XR_SUCCEEDED(result)) {
        // Not fatal, the runtime may not know this profile.
        PRINT_WARNING("OpenXR bindings for %s were rejected (%d).", profile, result);
        return false;
    }
    return true;
}

static b8 create_actions(void) {
    XrActionSetCreateInfo set_info = {XR_TYPE_ACTION_SET_CREATE_INFO};
    string_ncopy(set_info.actionSetName, "gameplay", XR_MAX_ACTION_SET_NAME_SIZE - 1);
    string_ncopy(set_info.localizedActionSetName, "Gameplay", XR_MAX_LOCALIZED_ACTION_SET_NAME_SIZE - 1);
    if (!xr_check(xrCreateActionSet(state_ptr->instance, &set_info, &state_ptr->action_set), "xrCreateActionSet")) {
        return false;
    }

    state_ptr->hand_paths[XR_HAND_LEFT] = path_get("/user/hand/left");
    state_ptr->hand_paths[XR_HAND_RIGHT] = path_get("/user/hand/right");

    const XrPath detached_paths[XR_HAND_COUNT] = {path_get("/user/detached_controller_meta/left"), path_get("/user/detached_controller_meta/right")};

    for (u32 i = 0; i < XR_ACTION_COUNT; ++i) {
        if (i == XR_ACTION_DETACHED_POSE && !state_ptr->has_detached) continue;
        XrActionCreateInfo action_info = {XR_TYPE_ACTION_CREATE_INFO};
        action_info.actionType = action_infos[i].type;
        string_ncopy(action_info.actionName, action_infos[i].name, XR_MAX_ACTION_NAME_SIZE - 1);
        string_ncopy(action_info.localizedActionName, action_infos[i].localized_name, XR_MAX_LOCALIZED_ACTION_NAME_SIZE - 1);
        action_info.countSubactionPaths = XR_HAND_COUNT;
        action_info.subactionPaths = i == XR_ACTION_DETACHED_POSE ? detached_paths : state_ptr->hand_paths;
        if (!xr_check(xrCreateAction(state_ptr->action_set, &action_info, &state_ptr->actions[i]), "xrCreateAction")) {
            return false;
        }
    }

    // Meta Quest (Touch controllers).
    const XR_BINDING oculus_touch[] = {
        {XR_ACTION_GRIP_POSE, "/user/hand/left/input/grip/pose"},
        {XR_ACTION_GRIP_POSE, "/user/hand/right/input/grip/pose"},
        {XR_ACTION_AIM_POSE, "/user/hand/left/input/aim/pose"},
        {XR_ACTION_AIM_POSE, "/user/hand/right/input/aim/pose"},
        {XR_ACTION_THUMBSTICK, "/user/hand/left/input/thumbstick"},
        {XR_ACTION_THUMBSTICK, "/user/hand/right/input/thumbstick"},
        {XR_ACTION_TRIGGER, "/user/hand/left/input/trigger/value"},
        {XR_ACTION_TRIGGER, "/user/hand/right/input/trigger/value"},
        {XR_ACTION_GRIP, "/user/hand/left/input/squeeze/value"},
        {XR_ACTION_GRIP, "/user/hand/right/input/squeeze/value"},
        {XR_ACTION_PRIMARY, "/user/hand/left/input/x/click"},
        {XR_ACTION_PRIMARY, "/user/hand/right/input/a/click"},
        {XR_ACTION_SECONDARY, "/user/hand/left/input/y/click"},
        {XR_ACTION_SECONDARY, "/user/hand/right/input/b/click"},
        {XR_ACTION_THUMBSTICK_CLICK, "/user/hand/left/input/thumbstick/click"},
        {XR_ACTION_THUMBSTICK_CLICK, "/user/hand/right/input/thumbstick/click"},
        {XR_ACTION_MENU, "/user/hand/left/input/menu/click"},
        // Last, as they need has_detached. Nothing reads them, but a controller that is put down then has its profile here
        // instead of in the hand.
        {XR_ACTION_DETACHED_POSE, "/user/detached_controller_meta/left/input/grip/pose"},
        {XR_ACTION_DETACHED_POSE, "/user/detached_controller_meta/right/input/grip/pose"},
    };
    const u32 oculus_touch_count = sizeof(oculus_touch) / sizeof(oculus_touch[0]);
    if (!state_ptr->has_detached || !suggest_bindings("/interaction_profiles/oculus/touch_controller", oculus_touch, oculus_touch_count)) {
        suggest_bindings("/interaction_profiles/oculus/touch_controller", oculus_touch, oculus_touch_count - 2);
    }

    // Valve Index.
    const XR_BINDING valve_index[] = {
        {XR_ACTION_GRIP_POSE, "/user/hand/left/input/grip/pose"},
        {XR_ACTION_GRIP_POSE, "/user/hand/right/input/grip/pose"},
        {XR_ACTION_AIM_POSE, "/user/hand/left/input/aim/pose"},
        {XR_ACTION_AIM_POSE, "/user/hand/right/input/aim/pose"},
        {XR_ACTION_THUMBSTICK, "/user/hand/left/input/thumbstick"},
        {XR_ACTION_THUMBSTICK, "/user/hand/right/input/thumbstick"},
        {XR_ACTION_TRIGGER, "/user/hand/left/input/trigger/value"},
        {XR_ACTION_TRIGGER, "/user/hand/right/input/trigger/value"},
        {XR_ACTION_GRIP, "/user/hand/left/input/squeeze/value"},
        {XR_ACTION_GRIP, "/user/hand/right/input/squeeze/value"},
        {XR_ACTION_PRIMARY, "/user/hand/left/input/a/click"},
        {XR_ACTION_PRIMARY, "/user/hand/right/input/a/click"},
        {XR_ACTION_SECONDARY, "/user/hand/left/input/b/click"},
        {XR_ACTION_SECONDARY, "/user/hand/right/input/b/click"},
        {XR_ACTION_THUMBSTICK_CLICK, "/user/hand/left/input/thumbstick/click"},
        {XR_ACTION_THUMBSTICK_CLICK, "/user/hand/right/input/thumbstick/click"},
    };
    suggest_bindings("/interaction_profiles/valve/index_controller", valve_index, sizeof(valve_index) / sizeof(valve_index[0]));

    // HTC Vive wands: the trackpad stands in for the thumbstick.
    const XR_BINDING htc_vive[] = {
        {XR_ACTION_GRIP_POSE, "/user/hand/left/input/grip/pose"},
        {XR_ACTION_GRIP_POSE, "/user/hand/right/input/grip/pose"},
        {XR_ACTION_AIM_POSE, "/user/hand/left/input/aim/pose"},
        {XR_ACTION_AIM_POSE, "/user/hand/right/input/aim/pose"},
        {XR_ACTION_THUMBSTICK, "/user/hand/left/input/trackpad"},
        {XR_ACTION_THUMBSTICK, "/user/hand/right/input/trackpad"},
        {XR_ACTION_TRIGGER, "/user/hand/left/input/trigger/value"},
        {XR_ACTION_TRIGGER, "/user/hand/right/input/trigger/value"},
        {XR_ACTION_GRIP, "/user/hand/left/input/squeeze/click"},
        {XR_ACTION_GRIP, "/user/hand/right/input/squeeze/click"},
        {XR_ACTION_THUMBSTICK_CLICK, "/user/hand/left/input/trackpad/click"},
        {XR_ACTION_THUMBSTICK_CLICK, "/user/hand/right/input/trackpad/click"},
        {XR_ACTION_MENU, "/user/hand/left/input/menu/click"},
        {XR_ACTION_MENU, "/user/hand/right/input/menu/click"},
    };
    suggest_bindings("/interaction_profiles/htc/vive_controller", htc_vive, sizeof(htc_vive) / sizeof(htc_vive[0]));

    // Windows Mixed Reality, also what Monado's simulator pretends to be. No buttons besides the menu.
    const XR_BINDING mixed_reality[] = {
        {XR_ACTION_GRIP_POSE, "/user/hand/left/input/grip/pose"},
        {XR_ACTION_GRIP_POSE, "/user/hand/right/input/grip/pose"},
        {XR_ACTION_AIM_POSE, "/user/hand/left/input/aim/pose"},
        {XR_ACTION_AIM_POSE, "/user/hand/right/input/aim/pose"},
        {XR_ACTION_THUMBSTICK, "/user/hand/left/input/thumbstick"},
        {XR_ACTION_THUMBSTICK, "/user/hand/right/input/thumbstick"},
        {XR_ACTION_TRIGGER, "/user/hand/left/input/trigger/value"},
        {XR_ACTION_TRIGGER, "/user/hand/right/input/trigger/value"},
        {XR_ACTION_GRIP, "/user/hand/left/input/squeeze/click"},
        {XR_ACTION_GRIP, "/user/hand/right/input/squeeze/click"},
        {XR_ACTION_THUMBSTICK_CLICK, "/user/hand/left/input/thumbstick/click"},
        {XR_ACTION_THUMBSTICK_CLICK, "/user/hand/right/input/thumbstick/click"},
        {XR_ACTION_MENU, "/user/hand/left/input/menu/click"},
        {XR_ACTION_MENU, "/user/hand/right/input/menu/click"},
    };
    suggest_bindings("/interaction_profiles/microsoft/motion_controller", mixed_reality, sizeof(mixed_reality) / sizeof(mixed_reality[0]));

    state_ptr->simple_profile = path_get("/interaction_profiles/khr/simple_controller");
    // Generic fallback every runtime supports.
    const XR_BINDING simple_controller[] = {
        {XR_ACTION_GRIP_POSE, "/user/hand/left/input/grip/pose"},
        {XR_ACTION_GRIP_POSE, "/user/hand/right/input/grip/pose"},
        {XR_ACTION_AIM_POSE, "/user/hand/left/input/aim/pose"},
        {XR_ACTION_AIM_POSE, "/user/hand/right/input/aim/pose"},
        {XR_ACTION_TRIGGER, "/user/hand/left/input/select/click"},
        {XR_ACTION_TRIGGER, "/user/hand/right/input/select/click"},
        {XR_ACTION_MENU, "/user/hand/left/input/menu/click"},
        {XR_ACTION_MENU, "/user/hand/right/input/menu/click"},
    };
    suggest_bindings("/interaction_profiles/khr/simple_controller", simple_controller, sizeof(simple_controller) / sizeof(simple_controller[0]));

    return true;
}

static void cleanup(void) {
    platform_xr_session_destroy();
    if (state_ptr->action_set) {
        xrDestroyActionSet(state_ptr->action_set);
        state_ptr->action_set = XR_NULL_HANDLE;
    }
    if (state_ptr->instance) {
        xrDestroyInstance(state_ptr->instance);
        state_ptr->instance = XR_NULL_HANDLE;
    }
    if (state_ptr->loader_library) {
        dlclose(state_ptr->loader_library);
        state_ptr->loader_library = 0;
    }
}

b8 platform_xr_system_startup(u64* memory_requirement, void* state, void* config) {
    *memory_requirement = sizeof(PLATFORM_XR_STATE);
    if (state == 0) {
        return true;
    }

    state_ptr = (PLATFORM_XR_STATE*)state;
    yzero_memory(state_ptr, sizeof(PLATFORM_XR_STATE));

    // Not finding a runtime or headset isn't fatal, the engine just runs without XR.
    if (!load_loader() || !create_instance((const char*)config) || !get_system() || !create_actions()) {
        PRINT_WARNING("OpenXR is not available, continuing without XR.");
        cleanup();
        return true;
    }

    PRINT_INFO("OpenXR initialized.");
    return true;
}

void platform_xr_system_shutdown(void* state) {
    if (state_ptr) {
        cleanup();
        state_ptr = 0;
    }
}

b8 platform_xr_available(void) {
    return state_ptr && state_ptr->instance && state_ptr->system_id != XR_NULL_SYSTEM_ID;
}

b8 platform_xr_session_running(void) {
    return state_ptr && state_ptr->session_running;
}

XrInstance platform_xr_instance_get(void) {
    return state_ptr ? state_ptr->instance : XR_NULL_HANDLE;
}

XrSystemId platform_xr_system_id_get(void) {
    return state_ptr ? state_ptr->system_id : XR_NULL_SYSTEM_ID;
}

XrSession platform_xr_session_get(void) {
    return state_ptr ? state_ptr->session : XR_NULL_HANDLE;
}

b8 platform_xr_has_foveation(void) {
    return state_ptr && state_ptr->has_foveation;
}

PFN_xrGetInstanceProcAddr platform_xr_get_instance_proc_addr(void) {
    return xrGetInstanceProcAddr;
}

// Without them, XR goes on with controllers only.
static void create_hand_trackers(void) {
    if (!state_ptr->has_hand_tracking) return;
    for (u32 hand = 0; hand < XR_HAND_COUNT; ++hand) {
        XrHandTrackerCreateInfoEXT info = {XR_TYPE_HAND_TRACKER_CREATE_INFO_EXT};
        info.hand = hand == XR_HAND_LEFT ? XR_HAND_LEFT_EXT : XR_HAND_RIGHT_EXT;
        info.handJointSet = XR_HAND_JOINT_SET_DEFAULT_EXT;
        // Only hands that are seen. Otherwise some runtimes make one up from how a controller is held.
        XrHandTrackingDataSourceEXT sources[] = {XR_HAND_TRACKING_DATA_SOURCE_UNOBSTRUCTED_EXT};
        XrHandTrackingDataSourceInfoEXT source_info = {XR_TYPE_HAND_TRACKING_DATA_SOURCE_INFO_EXT};
        source_info.requestedDataSourceCount = 1;
        source_info.requestedDataSources = sources;
        if (state_ptr->has_hand_source) info.next = &source_info;
        if (!xr_check(xrCreateHandTrackerEXT(state_ptr->session, &info, &state_ptr->hand_trackers[hand]), "xrCreateHandTrackerEXT")) {
            state_ptr->hand_trackers[hand] = XR_NULL_HANDLE;
        }
    }
}

// Which kind of controller each hand holds.
static void update_profiles(void) {
    for (u32 hand = 0; hand < XR_HAND_COUNT; ++hand) {
        XrInteractionProfileState profile = {XR_TYPE_INTERACTION_PROFILE_STATE};
        const XrResult result = xrGetCurrentInteractionProfile(state_ptr->session, state_ptr->hand_paths[hand], &profile);
        state_ptr->is_generic_controller[hand] = !XR_SUCCEEDED(result) || profile.interactionProfile == XR_NULL_PATH || profile.interactionProfile == state_ptr->simple_profile;
    }
}

// One side can then use a hand and the other a controller. It is off when a session begins, and may be again after a break.
static void resume_simultaneous(void) {
    state_ptr->is_simultaneous = false;
    if (!state_ptr->has_simultaneous) return;
    const XrSimultaneousHandsAndControllersTrackingResumeInfoMETA info = {XR_TYPE_SIMULTANEOUS_HANDS_AND_CONTROLLERS_TRACKING_RESUME_INFO_META};
    const XrResult result = xrResumeSimultaneousHandsAndControllersTrackingMETA(state_ptr->session, &info);
    state_ptr->is_simultaneous = XR_SUCCEEDED(result);
    if (!state_ptr->is_simultaneous) PRINT_WARNING("OpenXR: hands and controllers only one at a time (%d).", result);
}

b8 platform_xr_session_create(const void* graphics_binding) {
    if (!platform_xr_available()) {
        return false;
    }

    state_ptr->quads_refused = false;
    XrSessionCreateInfo session_info = {XR_TYPE_SESSION_CREATE_INFO};
    session_info.next = graphics_binding;
    session_info.systemId = state_ptr->system_id;
    if (!xr_check(xrCreateSession(state_ptr->instance, &session_info, &state_ptr->session), "xrCreateSession")) {
        return false;
    }

    // LOCAL: the origin is where the head was when the app started, so the engine camera is the player's head.
    XrReferenceSpaceCreateInfo space_info = {XR_TYPE_REFERENCE_SPACE_CREATE_INFO};
    space_info.referenceSpaceType = XR_REFERENCE_SPACE_TYPE_LOCAL;
    space_info.poseInReferenceSpace.orientation.w = 1.0f;
    if (!xr_check(xrCreateReferenceSpace(state_ptr->session, &space_info, &state_ptr->app_space), "xrCreateReferenceSpace(LOCAL)")) {
        return false;
    }
    space_info.referenceSpaceType = XR_REFERENCE_SPACE_TYPE_VIEW;
    if (!xr_check(xrCreateReferenceSpace(state_ptr->session, &space_info, &state_ptr->view_space), "xrCreateReferenceSpace(VIEW)")) {
        return false;
    }

    for (u32 hand = 0; hand < XR_HAND_COUNT; ++hand) {
        XrActionSpaceCreateInfo action_space_info = {XR_TYPE_ACTION_SPACE_CREATE_INFO};
        action_space_info.action = state_ptr->actions[XR_ACTION_GRIP_POSE];
        action_space_info.subactionPath = state_ptr->hand_paths[hand];
        action_space_info.poseInActionSpace.orientation.w = 1.0f;
        if (!xr_check(xrCreateActionSpace(state_ptr->session, &action_space_info, &state_ptr->hand_spaces[hand]), "xrCreateActionSpace")) {
            return false;
        }
        action_space_info.action = state_ptr->actions[XR_ACTION_AIM_POSE];
        if (!xr_check(xrCreateActionSpace(state_ptr->session, &action_space_info, &state_ptr->aim_spaces[hand]), "xrCreateActionSpace")) {
            return false;
        }
    }

    XrSessionActionSetsAttachInfo attach_info = {XR_TYPE_SESSION_ACTION_SETS_ATTACH_INFO};
    attach_info.countActionSets = 1;
    attach_info.actionSets = &state_ptr->action_set;
    if (!xr_check(xrAttachSessionActionSets(state_ptr->session, &attach_info), "xrAttachSessionActionSets")) {
        return false;
    }

    create_hand_trackers();
    update_profiles();
    PRINT_INFO("OpenXR session created.");
    return true;
}

void platform_xr_session_destroy(void) {
    if (!state_ptr || !state_ptr->session) {
        return;
    }
    if (state_ptr->session_running) {
        xrEndSession(state_ptr->session);
        state_ptr->session_running = false;
    }
    for (u32 hand = 0; hand < XR_HAND_COUNT; ++hand) {
        if (state_ptr->hand_trackers[hand]) {
            xrDestroyHandTrackerEXT(state_ptr->hand_trackers[hand]);
            state_ptr->hand_trackers[hand] = XR_NULL_HANDLE;
        }
        state_ptr->hand_keepers[hand] = (XR_HAND_KEEPER){0};
        if (state_ptr->hand_spaces[hand]) {
            xrDestroySpace(state_ptr->hand_spaces[hand]);
            state_ptr->hand_spaces[hand] = XR_NULL_HANDLE;
        }
        if (state_ptr->aim_spaces[hand]) {
            xrDestroySpace(state_ptr->aim_spaces[hand]);
            state_ptr->aim_spaces[hand] = XR_NULL_HANDLE;
        }
    }
    if (state_ptr->view_space) {
        xrDestroySpace(state_ptr->view_space);
        state_ptr->view_space = XR_NULL_HANDLE;
    }
    if (state_ptr->app_space) {
        xrDestroySpace(state_ptr->app_space);
        state_ptr->app_space = XR_NULL_HANDLE;
    }
    xrDestroySession(state_ptr->session);
    state_ptr->session = XR_NULL_HANDLE;
    input_process_xr_active(false);
}

static void handle_session_state(XrSessionState new_state) {
    state_ptr->session_state = new_state;
    switch (new_state) {
        case XR_SESSION_STATE_READY: {
            XrSessionBeginInfo begin_info = {XR_TYPE_SESSION_BEGIN_INFO};
            begin_info.primaryViewConfigurationType = XR_VIEW_CONFIGURATION_TYPE_PRIMARY_STEREO;
            if (xr_check(xrBeginSession(state_ptr->session, &begin_info), "xrBeginSession")) {
                state_ptr->session_running = true;
                yzero_memory(state_ptr->hand_keepers, sizeof(state_ptr->hand_keepers));
                resume_simultaneous();
                PRINT_INFO("OpenXR session started.");
            }
        } break;
        case XR_SESSION_STATE_STOPPING:
            xrEndSession(state_ptr->session);
            state_ptr->session_running = false;
            input_process_xr_active(false);
            PRINT_INFO("OpenXR session stopped.");
            break;
        case XR_SESSION_STATE_EXITING:
        case XR_SESSION_STATE_LOSS_PENDING:
            // The runtime (or the user, from the headset's menu) is closing the app.
            PRINT_INFO("OpenXR session is ending, shutting down.");
            event_fire(EVENT_CODE_APPLICATION_QUIT, 0, (EVENT_CONTEXT){0});
            break;
        default:
            break;
    }
}

static void poll_events(void) {
    XrEventDataBuffer event = {XR_TYPE_EVENT_DATA_BUFFER};
    while (xrPollEvent(state_ptr->instance, &event) == XR_SUCCESS) {
        switch (event.type) {
            case XR_TYPE_EVENT_DATA_SESSION_STATE_CHANGED: {
                const XrEventDataSessionStateChanged* changed = (const XrEventDataSessionStateChanged*)&event;
                if (changed->session == state_ptr->session) {
                    handle_session_state(changed->state);
                }
            } break;
            case XR_TYPE_EVENT_DATA_INTERACTION_PROFILE_CHANGED:
                if (state_ptr->session) update_profiles();
                break;
            case XR_TYPE_EVENT_DATA_INSTANCE_LOSS_PENDING:
                PRINT_WARNING("OpenXR instance is being lost, shutting down.");
                event_fire(EVENT_CODE_APPLICATION_QUIT, 0, (EVENT_CONTEXT){0});
                break;
            default:
                break;
        }
        event = (XrEventDataBuffer){XR_TYPE_EVENT_DATA_BUFFER};
    }
}

static void pose_get(XrPosef pose, Vector3* out_position, Quaternion* out_orientation) {
    *out_position = (Vector3){{{pose.position.x, pose.position.y, pose.position.z}}};
    *out_orientation = (Quaternion){{{pose.orientation.x, pose.orientation.y, pose.orientation.z, pose.orientation.w}}};
}

static b8 locate(XrSpace space, Vector3* out_position, Quaternion* out_orientation) {
    XrSpaceLocation location = {XR_TYPE_SPACE_LOCATION};
    if (!XR_SUCCEEDED(xrLocateSpace(space, state_ptr->app_space, state_ptr->predicted_display_time, &location))) {
        return false;
    }
    const XrSpaceLocationFlags required = XR_SPACE_LOCATION_POSITION_VALID_BIT | XR_SPACE_LOCATION_ORIENTATION_VALID_BIT;
    if ((location.locationFlags & required) != required) {
        return false;
    }
    pose_get(location.pose, out_position, out_orientation);
    return true;
}

static b8 action_boolean_get(E_XR_ACTION action, u32 hand) {
    XrActionStateGetInfo info = {XR_TYPE_ACTION_STATE_GET_INFO};
    info.action = state_ptr->actions[action];
    info.subactionPath = state_ptr->hand_paths[hand];
    XrActionStateBoolean value = {XR_TYPE_ACTION_STATE_BOOLEAN};
    return XR_SUCCEEDED(xrGetActionStateBoolean(state_ptr->session, &info, &value)) && value.isActive && value.currentState;
}

static f32 action_float_get(E_XR_ACTION action, u32 hand) {
    XrActionStateGetInfo info = {XR_TYPE_ACTION_STATE_GET_INFO};
    info.action = state_ptr->actions[action];
    info.subactionPath = state_ptr->hand_paths[hand];
    XrActionStateFloat value = {XR_TYPE_ACTION_STATE_FLOAT};
    if (XR_SUCCEEDED(xrGetActionStateFloat(state_ptr->session, &info, &value)) && value.isActive) {
        return value.currentState;
    }
    return 0.0f;
}

static Vector2 action_vector2_get(E_XR_ACTION action, u32 hand) {
    XrActionStateGetInfo info = {XR_TYPE_ACTION_STATE_GET_INFO};
    info.action = state_ptr->actions[action];
    info.subactionPath = state_ptr->hand_paths[hand];
    XrActionStateVector2f value = {XR_TYPE_ACTION_STATE_VECTOR2F};
    if (XR_SUCCEEDED(xrGetActionStateVector2f(state_ptr->session, &info, &value)) && value.isActive) {
        return (Vector2){{{value.currentState.x, value.currentState.y}}};
    }
    return (Vector2){0};
}

// Fills what the report says about the hand.
static b8 locate_hand(E_XR_HAND side, b8 head_tracked, Vector3 head_position, Quaternion head_orientation, INPUT_XR_HAND* out_hand, XR_HAND_REPORT* report) {
    *out_hand = (INPUT_XR_HAND){0};
    if (!state_ptr->hand_trackers[side]) {
        return false;
    }
    XrHandJointLocationEXT joints[XR_JOINT_COUNT] = {0};
    XrHandJointLocationsEXT locations = {XR_TYPE_HAND_JOINT_LOCATIONS_EXT};
    locations.jointCount = XR_JOINT_COUNT;
    locations.jointLocations = joints;
    XrHandTrackingAimStateFB aim = {XR_TYPE_HAND_TRACKING_AIM_STATE_FB};
    XrHandTrackingDataSourceStateEXT source = {XR_TYPE_HAND_TRACKING_DATA_SOURCE_STATE_EXT};
    if (state_ptr->has_hand_aim) {
        aim.next = locations.next;
        locations.next = &aim;
    }
    if (state_ptr->has_hand_source) {
        source.next = locations.next;
        locations.next = &source;
    }
    XrHandJointsLocateInfoEXT info = {XR_TYPE_HAND_JOINTS_LOCATE_INFO_EXT};
    info.baseSpace = state_ptr->app_space;
    info.time = state_ptr->predicted_display_time;
    if (!XR_SUCCEEDED(xrLocateHandJointsEXT(state_ptr->hand_trackers[side], &info, &locations)) || !locations.isActive) {
        return false;
    }
    const XrSpaceLocationFlags required = XR_SPACE_LOCATION_POSITION_VALID_BIT | XR_SPACE_LOCATION_ORIENTATION_VALID_BIT;
    for (u32 i = 0; i < XR_JOINT_COUNT; ++i) {
        if ((joints[i].locationFlags & required) != required) return false;
        pose_get(joints[i].pose, &out_hand->joints[i].position, &out_hand->joints[i].orientation);
        out_hand->joints[i].radius = joints[i].radius;
    }
    out_hand->active = true;
    report->hand_is_seen = state_ptr->has_hand_source && source.isActive && source.dataSource == XR_HAND_TRACKING_DATA_SOURCE_UNOBSTRUCTED_EXT;

    if (state_ptr->has_hand_aim && (aim.status & XR_HAND_TRACKING_AIM_COMPUTED_BIT_FB)) {
        const f32 strengths[XR_FINGER_COUNT] = {aim.pinchStrengthIndex, aim.pinchStrengthMiddle, aim.pinchStrengthRing, aim.pinchStrengthLittle};
        const XrHandTrackingAimFlagsFB pinching[XR_FINGER_COUNT] = {XR_HAND_TRACKING_AIM_INDEX_PINCHING_BIT_FB, XR_HAND_TRACKING_AIM_MIDDLE_PINCHING_BIT_FB,
                                                                    XR_HAND_TRACKING_AIM_RING_PINCHING_BIT_FB, XR_HAND_TRACKING_AIM_LITTLE_PINCHING_BIT_FB};
        for (u32 finger = 0; finger < XR_FINGER_COUNT; ++finger) {
            out_hand->pinch[finger] = strengths[finger];
            out_hand->pinching[finger] = (aim.status & pinching[finger]) != 0;
        }
        // With the palm to the face, a pinch opens the headset's menu.
        report->hand_is_gesturing = (aim.status & XR_HAND_TRACKING_AIM_SYSTEM_GESTURE_BIT_FB) != 0;
        out_hand->aim_active = (aim.status & XR_HAND_TRACKING_AIM_VALID_BIT_FB) && !report->hand_is_gesturing;
        if (out_hand->aim_active) pose_get(aim.aimPose, &out_hand->aim_position, &out_hand->aim_orientation);
    } else {
        xr_hand_pinch_from_joints(out_hand, state_ptr->hand_keepers[side].hand.pinching);
        xr_hand_aim_from_joints(side, out_hand, head_tracked, head_position, head_orientation);
    }
    return true;
}

static void update_input(void) {
    // Only focused sessions get input, sync anyway (returns XR_SESSION_NOT_FOCUSED otherwise).
    XrActiveActionSet active_set = {state_ptr->action_set, XR_NULL_PATH};
    XrActionsSyncInfo sync_info = {XR_TYPE_ACTIONS_SYNC_INFO};
    sync_info.countActiveActionSets = 1;
    sync_info.activeActionSets = &active_set;
    xrSyncActions(state_ptr->session, &sync_info);

    input_process_xr_active(true);

    // Poses need a time, so they start with the first frame.
    if (state_ptr->predicted_display_time == 0) {
        return;
    }

    Vector3 head_position = {0};
    Quaternion head_orientation = {0};
    b8 head_tracked = locate(state_ptr->view_space, &head_position, &head_orientation);
    input_process_xr_head(head_tracked, head_position, head_orientation);

    const f32 seconds = state_ptr->input_time ? (f32)((f64)(state_ptr->predicted_display_time - state_ptr->input_time) * 1.0e-9) : 0.0f;
    state_ptr->input_time = state_ptr->predicted_display_time;
    for (u32 hand = 0; hand < XR_HAND_COUNT; ++hand) {
        INPUT_XR_CONTROLLER controller = {0};
        controller.active = locate(state_ptr->hand_spaces[hand], &controller.position, &controller.orientation);
        controller.aim_active = locate(state_ptr->aim_spaces[hand], &controller.aim_position, &controller.aim_orientation);
        controller.thumbstick = action_vector2_get(XR_ACTION_THUMBSTICK, hand);
        controller.trigger = action_float_get(XR_ACTION_TRIGGER, hand);
        controller.grip = action_float_get(XR_ACTION_GRIP, hand);
        controller.primary_button = action_boolean_get(XR_ACTION_PRIMARY, hand);
        controller.secondary_button = action_boolean_get(XR_ACTION_SECONDARY, hand);
        controller.thumbstick_click = action_boolean_get(XR_ACTION_THUMBSTICK_CLICK, hand);
        controller.menu_button = action_boolean_get(XR_ACTION_MENU, hand);

        INPUT_XR_HAND tracked;
        XR_HAND_REPORT report = {.controller_active = controller.active || controller.aim_active, .controller_is_generic = state_ptr->is_generic_controller[hand],
                                 .is_simultaneous = state_ptr->is_simultaneous};
        report.hand_active = locate_hand((E_XR_HAND)hand, head_tracked, head_position, head_orientation, &tracked, &report);
        const E_XR_HAND_DEVICE before = state_ptr->hand_keepers[hand].device, device = xr_hand_keep(&state_ptr->hand_keepers[hand], report, seconds, &tracked);
        // Hands also move generic controllers, which would press everything twice.
        if (device == XR_HAND_DEVICE_TRACKED) controller = (INPUT_XR_CONTROLLER){0};
        if (device != before) {
            static const char* const names[] = {"nothing", "a controller", "the hand itself"};
            PRINT_INFO("OpenXR: the %s hand uses %s (controller %s, hand %s).", hand == XR_HAND_LEFT ? "left" : "right", names[device],
                       !report.controller_active ? "away" : (report.controller_is_generic ? "generic" : "held"), !report.hand_active ? "away" : (report.hand_is_seen ? "seen" : "guessed"));
        }
        input_process_xr_controller((E_XR_HAND)hand, &controller);
        input_process_xr_hand((E_XR_HAND)hand, &tracked);
    }
}

b8 platform_xr_system_update(void* state, const struct FRAME_DATA* p_frame_data) {
    if (!platform_xr_available()) {
        return true;
    }

    poll_events();
    if (state_ptr->session_running) {
        update_input();
    }
    return true;
}

E_PLATFORM_XR_FRAME_RESULT platform_xr_frame_begin(void) {
    if (!state_ptr || !state_ptr->session_running) {
        return PLATFORM_XR_FRAME_SKIPPED;
    }

    // Blocks to pace the app to the headset's display.
    XrFrameWaitInfo wait_info = {XR_TYPE_FRAME_WAIT_INFO};
    XrFrameState frame_state = {XR_TYPE_FRAME_STATE};
    if (!xr_check(xrWaitFrame(state_ptr->session, &wait_info, &frame_state), "xrWaitFrame")) {
        return PLATFORM_XR_FRAME_SKIPPED;
    }

    XrFrameBeginInfo begin_info = {XR_TYPE_FRAME_BEGIN_INFO};
    if (!xr_check(xrBeginFrame(state_ptr->session, &begin_info), "xrBeginFrame")) {
        return PLATFORM_XR_FRAME_SKIPPED;
    }
    state_ptr->frame_begun = true;
    state_ptr->predicted_display_time = frame_state.predictedDisplayTime;
    state_ptr->eye_count = 0;

    if (!frame_state.shouldRender) {
        return PLATFORM_XR_FRAME_NO_RENDER;
    }

    XrViewLocateInfo locate_info = {XR_TYPE_VIEW_LOCATE_INFO};
    locate_info.viewConfigurationType = XR_VIEW_CONFIGURATION_TYPE_PRIMARY_STEREO;
    locate_info.displayTime = frame_state.predictedDisplayTime;
    locate_info.space = state_ptr->app_space;
    XrViewState view_state = {XR_TYPE_VIEW_STATE};
    for (u32 i = 0; i < PLATFORM_XR_MAX_EYES; ++i) {
        state_ptr->eyes[i] = (XrView){XR_TYPE_VIEW};
    }
    u32 eye_count = 0;
    if (!xr_check(xrLocateViews(state_ptr->session, &locate_info, &view_state, PLATFORM_XR_MAX_EYES, &eye_count, state_ptr->eyes), "xrLocateViews")) {
        return PLATFORM_XR_FRAME_NO_RENDER;
    }
    if ((view_state.viewStateFlags & XR_VIEW_STATE_ORIENTATION_VALID_BIT) == 0) {
        // Not tracking (e.g. headset off), nothing meaningful to render.
        return PLATFORM_XR_FRAME_NO_RENDER;
    }

    state_ptr->eye_count = eye_count;
    return PLATFORM_XR_FRAME_RENDER;
}

u32 platform_xr_max_quad_layers_get(void) {
    return state_ptr && !state_ptr->quads_refused && state_ptr->max_layers ? state_ptr->max_layers - 1 : 0;
}

b8 platform_xr_frame_end(XrSwapchain eyes_swapchain, u32 width, u32 height, const PLATFORM_XR_QUAD_LAYER* quads, u32 quad_count) {
    if (!state_ptr || !state_ptr->frame_begun) {
        return true;
    }
    state_ptr->frame_begun = false;

    XrCompositionLayerProjectionView projection_views[PLATFORM_XR_MAX_EYES];
    XrCompositionLayerProjection projection_layer = {XR_TYPE_COMPOSITION_LAYER_PROJECTION};
    XrCompositionLayerQuad quad_layers[PLATFORM_XR_MAX_LAYERS];
    const XrCompositionLayerBaseHeader* layers[PLATFORM_XR_MAX_LAYERS] = {(const XrCompositionLayerBaseHeader*)&projection_layer};

    XrFrameEndInfo end_info = {XR_TYPE_FRAME_END_INFO};
    end_info.displayTime = state_ptr->predicted_display_time;
    end_info.environmentBlendMode = state_ptr->blend_mode;

    if (eyes_swapchain != XR_NULL_HANDLE && state_ptr->eye_count > 0) {
        for (u32 i = 0; i < state_ptr->eye_count; ++i) {
            projection_views[i] = (XrCompositionLayerProjectionView){XR_TYPE_COMPOSITION_LAYER_PROJECTION_VIEW};
            projection_views[i].pose = state_ptr->eyes[i].pose;
            projection_views[i].fov = state_ptr->eyes[i].fov;
            projection_views[i].subImage.swapchain = eyes_swapchain;
            projection_views[i].subImage.imageArrayIndex = i;
            projection_views[i].subImage.imageRect.extent.width = (i32)width;
            projection_views[i].subImage.imageRect.extent.height = (i32)height;
        }
        projection_layer.space = state_ptr->app_space;
        projection_layer.viewCount = state_ptr->eye_count;
        projection_layer.views = projection_views;
        end_info.layerCount = 1;
        end_info.layers = layers;

        for (u32 i = 0; i < quad_count && i < platform_xr_max_quad_layers_get(); ++i) {
            const PLATFORM_XR_QUAD_LAYER* quad = &quads[i];
            XrCompositionLayerQuad* layer = &quad_layers[i];
            *layer = (XrCompositionLayerQuad){XR_TYPE_COMPOSITION_LAYER_QUAD};
            layer->layerFlags = XR_COMPOSITION_LAYER_BLEND_TEXTURE_SOURCE_ALPHA_BIT;
            if (quad->straight_alpha) {
                layer->layerFlags |= XR_COMPOSITION_LAYER_UNPREMULTIPLIED_ALPHA_BIT;
            }
            layer->space = state_ptr->app_space;
            layer->eyeVisibility = XR_EYE_VISIBILITY_BOTH;
            layer->subImage.swapchain = quad->swapchain;
            layer->subImage.imageRect = (XrRect2Di){{quad->x, quad->y}, {quad->width, quad->height}};
            layer->pose.position = (XrVector3f){quad->position.x, quad->position.y, quad->position.z};
            layer->pose.orientation = (XrQuaternionf){quad->orientation.x, quad->orientation.y, quad->orientation.z, quad->orientation.w};
            layer->size = (XrExtent2Df){quad->size.x, quad->size.y};
            layers[end_info.layerCount++] = (const XrCompositionLayerBaseHeader*)layer;
        }
    }

    XrResult result = xrEndFrame(state_ptr->session, &end_info);
    if (!XR_SUCCEEDED(result) && end_info.layerCount > 1) {
        // Go on without quad layers. The frame may count as ended, then a second try is out of order.
        xr_check(result, "xrEndFrame with quad layers");
        state_ptr->quads_refused = true;
        end_info.layerCount = 1;
        result = xrEndFrame(state_ptr->session, &end_info);
        if (result == XR_ERROR_CALL_ORDER_INVALID) {
            return true;
        }
    }
    if (!xr_check(result, "xrEndFrame")) {
        return false;
    }
    if (end_info.layerCount > 0 && !state_ptr->first_frame_submitted) {
        state_ptr->first_frame_submitted = true;
        PRINT_INFO("OpenXR: first frame submitted to the compositor.");
    }
    return true;
}

u32 platform_xr_eye_count(void) {
    return state_ptr ? state_ptr->eye_count : 0;
}

b8 platform_xr_eye_get(u32 eye, PLATFORM_XR_EYE* out_eye) {
    if (!state_ptr || eye >= state_ptr->eye_count) {
        return false;
    }
    const XrView* view = &state_ptr->eyes[eye];
    out_eye->position = (Vector3){{{view->pose.position.x, view->pose.position.y, view->pose.position.z}}};
    out_eye->orientation = (Quaternion){{{view->pose.orientation.x, view->pose.orientation.y, view->pose.orientation.z, view->pose.orientation.w}}};
    out_eye->angle_left = view->fov.angleLeft;
    out_eye->angle_right = view->fov.angleRight;
    out_eye->angle_up = view->fov.angleUp;
    out_eye->angle_down = view->fov.angleDown;
    return true;
}

#else

// TODO: OpenXR on Windows and macOS. Until then, XR is reported as unavailable.

b8 platform_xr_system_startup(u64* memory_requirement, void* state, void* config) {
    *memory_requirement = 0;
    if (state) {
        PRINT_WARNING("OpenXR is not supported on this platform yet, continuing without XR.");
    }
    return true;
}
void platform_xr_system_shutdown(void* state) {}
b8 platform_xr_system_update(void* state, const struct FRAME_DATA* p_frame_data) { return true; }
b8 platform_xr_available(void) { return false; }
b8 platform_xr_session_running(void) { return false; }
XrInstance platform_xr_instance_get(void) { return XR_NULL_HANDLE; }
XrSystemId platform_xr_system_id_get(void) { return XR_NULL_SYSTEM_ID; }
XrSession platform_xr_session_get(void) { return XR_NULL_HANDLE; }
PFN_xrGetInstanceProcAddr platform_xr_get_instance_proc_addr(void) { return 0; }
b8 platform_xr_has_foveation(void) { return false; }
b8 platform_xr_session_create(const void* graphics_binding) { return false; }
void platform_xr_session_destroy(void) {}
E_PLATFORM_XR_FRAME_RESULT platform_xr_frame_begin(void) { return PLATFORM_XR_FRAME_SKIPPED; }
b8 platform_xr_frame_end(XrSwapchain eyes_swapchain, u32 width, u32 height, const PLATFORM_XR_QUAD_LAYER* quads, u32 quad_count) { return true; }
u32 platform_xr_max_quad_layers_get(void) { return 0; }
u32 platform_xr_eye_count(void) { return 0; }
b8 platform_xr_eye_get(u32 eye, PLATFORM_XR_EYE* out_eye) { return false; }

#endif // defined(YPLATFORM_LINUX)
