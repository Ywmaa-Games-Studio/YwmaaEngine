/* PLATFORM GAMEPAD ANDROID.c
 * Gamepads. Gamepads.java tells which there are, platform_android.c hands over their events.
**/

#include "platform/platform_gamepad.h"

#if defined(YPLATFORM_ANDROID)

#include "core/logger.h"
#include "input/input.h"
#include "platform/android/gamepad_android.h"
#include "platform/android/platform_android.h"

#include <jni.h>
#include <pthread.h>
#include <stdio.h>
#include <string.h>

// How many numbers Gamepads.java sends for each: id, vendor, product, axes, can rumble.
#define DEVICE_NUMBERS 5
#define MAX_LISTED 16

typedef struct GAMEPAD_DEVICE {
    b8 open;
    i32 id;  // Android's, a new one each time it is plugged in
    b8 can_rumble;
    INPUT_GAMEPAD_INFO info;
    ANDROID_GAMEPAD gamepad;
} GAMEPAD_DEVICE;

// The gamepads Android has now. Written on its main thread, read on the input thread and the engine's.
static pthread_mutex_t listed_mutex = PTHREAD_MUTEX_INITIALIZER;
static GAMEPAD_DEVICE listed[MAX_LISTED];
static u32 listed_count;
static b8 listed_changed;

// The engine's thread only.
static b8 is_started;
static jclass gamepads_class;
static jmethodID method_stop;
static jmethodID method_rumble;
static GAMEPAD_DEVICE devices[INPUT_MAX_GAMEPADS];

static void JNICALL native_list(JNIEnv* env, jclass class, jintArray numbers, jobjectArray names) {
    (void)class;
    GAMEPAD_DEVICE list[MAX_LISTED] = {0};
    u32 count = (u32)(*env)->GetArrayLength(env, names);
    if (count > MAX_LISTED) count = MAX_LISTED;
    for (u32 i = 0; i < count; ++i) {
        jint values[DEVICE_NUMBERS];
        (*env)->GetIntArrayRegion(env, numbers, (jsize)(i * DEVICE_NUMBERS), DEVICE_NUMBERS, values);
        GAMEPAD_DEVICE* device = &list[i];
        device->open = true;
        device->id = values[0];
        device->info.vendor = (u16)values[1];
        device->info.product = (u16)values[2];
        android_gamepad_init((u32)values[3], &device->gamepad);
        device->can_rumble = values[4] != 0;
        jstring name = (jstring)(*env)->GetObjectArrayElement(env, names, (jsize)i);
        const char* text = name ? (*env)->GetStringUTFChars(env, name, 0) : 0;
        snprintf(device->info.name, sizeof(device->info.name), "%s", text ? text : "Gamepad");
        if (text) (*env)->ReleaseStringUTFChars(env, name, text);
        (*env)->DeleteLocalRef(env, name);
    }
    pthread_mutex_lock(&listed_mutex);
    memcpy(listed, list, sizeof(listed));
    listed_count = count;
    listed_changed = true;
    pthread_mutex_unlock(&listed_mutex);
}

b8 platform_android_gamepad_takes_key(i32 device, i32 key_code) {
    if (android_gamepad_only_key(key_code)) return true;
    if (!android_gamepad_has_key(key_code)) return false;
    // The arrows and Back: a gamepad's or a keyboard's.
    b8 found = false;
    pthread_mutex_lock(&listed_mutex);
    for (u32 i = 0; i < listed_count && !found; ++i) found = listed[i].id == device;
    pthread_mutex_unlock(&listed_mutex);
    return found;
}

static void start(void) {
    is_started = true;
    b8 attached;
    JNIEnv* env = platform_android_env_get(&attached);
    if (!env) return;
    void *vm, *activity;
    platform_android_jni_get(&vm, &activity);
    jclass class = platform_android_class_load(env, "com.ywmaa.ywmaaengine.Gamepads");
    jmethodID init = class ? (*env)->GetStaticMethodID(env, class, "start", "(Landroid/content/Context;)V") : 0;
    if (init) method_stop = (*env)->GetStaticMethodID(env, class, "stop", "()V");
    if (method_stop) method_rumble = (*env)->GetStaticMethodID(env, class, "rumble", "(IFFI)Z");
    const JNINativeMethod natives[] = {{"nativeList", "([I[Ljava/lang/String;)V", (void*)native_list}};
    if (method_rumble && (*env)->RegisterNatives(env, class, natives, 1) == JNI_OK) {
        (*env)->CallStaticVoidMethod(env, class, init, (jobject)activity);
        if (!(*env)->ExceptionCheck(env)) gamepads_class = (*env)->NewGlobalRef(env, class);
    }
    if (!gamepads_class) PRINT_ERROR("The app has no working Gamepads class: gamepads won't work.");
    platform_android_env_done(env, attached);
}

static GAMEPAD_DEVICE* device_find(i32 id) {
    for (u32 i = 0; i < INPUT_MAX_GAMEPADS; ++i) {
        if (devices[i].open && devices[i].id == id) return &devices[i];
    }
    return 0;
}

static void device_send(const GAMEPAD_DEVICE* device) {
    const u32 slot = (u32)(device - devices);
    input_process_gamepad_connected(slot, &device->info);
    input_process_gamepad(slot, device->gamepad.buttons, device->gamepad.axes);
}

// Takes over the list from Android, if it changed. Ones that stay keep their place.
static void devices_update(void) {
    GAMEPAD_DEVICE list[MAX_LISTED];
    pthread_mutex_lock(&listed_mutex);
    const b8 changed = listed_changed;
    const u32 count = listed_count;
    listed_changed = false;
    if (changed) memcpy(list, listed, sizeof(list));
    pthread_mutex_unlock(&listed_mutex);
    if (!changed) return;

    for (u32 i = 0; i < INPUT_MAX_GAMEPADS; ++i) {
        if (!devices[i].open) continue;
        b8 found = false;
        for (u32 l = 0; l < count && !found; ++l) found = list[l].id == devices[i].id;
        if (found) continue;
        PRINT_INFO("Gamepad %u disconnected: %s.", i, devices[i].info.name);
        devices[i] = (GAMEPAD_DEVICE){0};
        // Now, so one that takes its place this frame doesn't inherit held buttons.
        input_process_gamepad_disconnected(i);
    }
    for (u32 l = 0; l < count; ++l) {
        GAMEPAD_DEVICE* known = device_find(list[l].id);
        if (known) {
            if (known->gamepad.device_axes != list[l].gamepad.device_axes) known->gamepad = list[l].gamepad;
            known->can_rumble = list[l].can_rumble;
            continue;
        }
        for (u32 i = 0; i < INPUT_MAX_GAMEPADS; ++i) {
            if (devices[i].open) continue;
            devices[i] = list[l];
            PRINT_INFO("Gamepad %u connected: %s (%04x:%04x).", i, list[l].info.name, list[l].info.vendor, list[l].info.product);
            break;
        }
    }
}

void platform_android_gamepad_key(i32 device_id, i32 key_code, b8 pressed) {
    devices_update();
    GAMEPAD_DEVICE* device = device_find(device_id);
    if (!device) return;
    android_gamepad_key(&device->gamepad, key_code, pressed);
    device_send(device);  // each event on its own, so a tap within one frame isn't lost
}

void platform_android_gamepad_motion(i32 device_id, const f32* values) {
    devices_update();
    GAMEPAD_DEVICE* device = device_find(device_id);
    if (!device) return;
    android_gamepad_motion(&device->gamepad, values);
    device_send(device);
}

void platform_android_gamepads_release(void) {
    for (u32 i = 0; i < INPUT_MAX_GAMEPADS; ++i) {
        if (devices[i].open) android_gamepad_init(devices[i].gamepad.device_axes, &devices[i].gamepad);
    }
}

void platform_gamepads_update(void) {
    if (!is_started) start();
    devices_update();
    for (u32 i = 0; i < INPUT_MAX_GAMEPADS; ++i) {
        // Also the state as it is, for input that missed the changes (a replay, no focus).
        if (devices[i].open) device_send(&devices[i]);
        else input_process_gamepad_disconnected(i);
    }
}

void platform_gamepads_shutdown(void) {
    b8 attached;
    JNIEnv* env = gamepads_class ? platform_android_env_get(&attached) : 0;
    if (env) {
        (*env)->CallStaticVoidMethod(env, gamepads_class, method_stop);
        (*env)->DeleteGlobalRef(env, gamepads_class);
        platform_android_env_done(env, attached);
    }
    gamepads_class = 0;
    is_started = false;
    memset(devices, 0, sizeof(devices));
}

b8 platform_gamepad_rumble(u32 index, f32 low, f32 high, f32 seconds) {
    if (index >= INPUT_MAX_GAMEPADS || !devices[index].open || !devices[index].can_rumble || !gamepads_class) return false;
    b8 attached;
    JNIEnv* env = platform_android_env_get(&attached);
    if (!env) return false;
    const b8 done = (*env)->CallStaticBooleanMethod(env, gamepads_class, method_rumble, (jint)devices[index].id, low, high, (jint)(seconds * 1000.0f + 0.5f));
    platform_android_env_done(env, attached);
    return done;
}

#endif
