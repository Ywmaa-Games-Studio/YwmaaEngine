/* PLATFORM ANDROID.c
 *   by Youssef Abdelkareem (ywmaa)
 *
 * Description:
 *   Android Platform Layer (NativeActivity + android_native_app_glue)
**/

#include "../platform.h"
#include "../platform_window.h"
#include "platform_android.h"

#if defined(YPLATFORM_ANDROID)

#include "core/logger.h"
#include "core/engine.h"
#include "core/event.h"
#include "input/input.h"
#include "core/ythread.h"
#include "core/ymutex.h"
#include "core/ymemory.h"
#include "core/ystring.h"
#include "math/ysim_math.h"
#include "platform/platform_clipboard.h"
#include "platform/platform_pen.h"
#include "platform/platform_touch.h"
#include "platform/android/gamepad_android.h"
#include "platform/xr/platform_xr.h"

#include <android_native_app_glue.h>
#include <jni.h>
#include <android/log.h>
#include <android/asset_manager.h>
#include <android/native_window.h>

#include <string.h>
#include <stdio.h>
#include <stdlib.h>
#include <time.h>

#include <pthread.h>
#include <errno.h>
#include <sys/stat.h>
#include <unistd.h>

// Generated at build time (see build.zig). First line is the build version, the rest are
// the asset paths relative to the APK's assets root, one per line.
#define ASSET_MANIFEST_NAME "asset_manifest.txt"
// APK assets are extracted under this directory, inside the app's internal storage.
#define ASSET_EXTRACT_DIR "assets"

typedef struct ANDROID_HANDLE_INFO {
    ANativeWindow* window;
} ANDROID_HANDLE_INFO;

// Max input events buffered between two frames.
#define INPUT_EVENT_BUFFER_SIZE 512

// What a pen's event says about touching the screen.
typedef enum E_PEN_CONTACT {
    PEN_CONTACT_SAME,  // only its buttons changed
    PEN_CONTACT_UP,
    PEN_CONTACT_DOWN,
    PEN_CONTACT_CANCELLED
} E_PEN_CONTACT;

// A copy of the parts of an AInputEvent the engine uses. Android events are only
// valid until they're finished, and they're finished on the input thread.
typedef struct BUFFERED_INPUT_EVENT {
    i32 type;
    i32 source;
    i32 action;
    i32 key_code;
    i32 device;
    i32 meta_state;
    i32 button_state;
    f32 scroll_x, scroll_y;
    b8 is_gamepad;
    b8 is_pen;
    E_PEN_CONTACT pen_contact;
    u32 pointer_count;
    union {
        INPUT_TOUCH pointers[INPUT_MAX_TOUCHES];
        f32 gamepad_axes[ANDROID_GAMEPAD_AXIS_COUNT];
        INPUT_PEN_SAMPLE pen;
    };
} BUFFERED_INPUT_EVENT;

typedef struct PLATFORM_STATE {
    struct android_app* app;
    ANDROID_HANDLE_INFO handle;
    i32 width;
    i32 height;
    // Mouse buttons held during the last mouse motion event, to detect press/release changes.
    i32 mouse_button_state;

    // Android input is read on its own thread and acknowledged right away, so a long frame
    // (e.g. loading a scene) can't make Android report the app as not responding.
    pthread_t input_thread;
    ALooper* input_looper;
    volatile b8 input_thread_running;
    pthread_mutex_t input_mutex;
    pthread_cond_t input_looper_ready;
    u32 input_event_count;
    BUFFERED_INPUT_EVENT input_events[INPUT_EVENT_BUFFER_SIZE];
} PLATFORM_STATE;

// Set from android_main before the engine starts.
static struct android_app* android_app_ptr = 0;
static PLATFORM_STATE* state_ptr = 0;

// Android destroys the input queue on its own thread, perhaps while the input thread reads it.
static pthread_mutex_t queue_mutex = PTHREAD_MUTEX_INITIALIZER;
static AInputQueue* gone_queue;
static void (*queue_destroyed)(ANativeActivity*, AInputQueue*);  // the glue's

static void pump_looper(i32 timeout_ms);
static void handle_app_cmd(struct android_app* app, int32_t cmd);
static b8 input_thread_start(void);
static void input_thread_stop(void);
static int input_queue_callback(int fd, int events, void* data);
static void process_buffered_input(void);
static b8 extract_assets(AAssetManager* asset_manager);

void platform_android_set_app(void* app) {
    android_app_ptr = (struct android_app*)app;

    // Run from internal storage, so that relative paths like console.log and assets/ are writable.
    if (chdir(android_app_ptr->activity->internalDataPath) != 0) {
        __android_log_print(ANDROID_LOG_ERROR, "YwmaaEngine", "Failed to chdir to '%s' (errno=%i)", android_app_ptr->activity->internalDataPath, errno);
    }
}

b8 platform_android_extract_game_pak(void) {
    if (!android_app_ptr || !android_app_ptr->activity || !android_app_ptr->activity->assetManager) return false;
    AAsset* asset = AAssetManager_open(android_app_ptr->activity->assetManager, "game.ypak", AASSET_MODE_STREAMING);
    if (!asset) return false;
    const off64_t expected_len = AAsset_getLength64(asset);
    u8 apk_head[128] = {0};
    const i32 head_read = AAsset_read(asset, apk_head, sizeof(apk_head));

    FILE* existing = fopen("game.ypak", "rb");
    if (existing) {
        fseeko(existing, 0, SEEK_END);
        const off_t cur_len = ftello(existing);
        u8 cur_head[128] = {0};
        fseeko(existing, 0, SEEK_SET);
        const size_t cur_read = fread(cur_head, 1, sizeof(cur_head), existing);
        fclose(existing);
        if (cur_len == (off_t)expected_len && head_read > 0 && cur_read == (size_t)head_read && memcmp(cur_head, apk_head, (size_t)head_read) == 0) {
            AAsset_close(asset);
            return true;
        }
    }

    FILE* out = fopen("game.ypak", "wb");
    if (!out) {
        AAsset_close(asset);
        return false;
    }
    b8 ok = (head_read <= 0) || (fwrite(apk_head, 1, (size_t)head_read, out) == (size_t)head_read);
    const size_t buf_sz = 1024u * 1024u;
    void* buf = malloc(buf_sz);
    if (!buf) ok = false;
    while (ok) {
        const i32 n = AAsset_read(asset, buf, buf_sz);
        if (n < 0) {
            ok = false;
            break;
        }
        if (n == 0) break;
        if (fwrite(buf, 1, (size_t)n, out) != (size_t)n) ok = false;
    }
    free(buf);
    fclose(out);
    AAsset_close(asset);
    return ok;
}

void platform_android_jni_get(void** out_vm, void** out_activity) {
    *out_vm = android_app_ptr ? android_app_ptr->activity->vm : 0;
    *out_activity = android_app_ptr ? android_app_ptr->activity->clazz : 0;
}

b8 platform_android_get_launch_extra(const char* name, char* out_value, u32 out_size) {
    if (!android_app_ptr || !name || !out_value || out_size == 0) {
        return false;
    }

    ANativeActivity* activity = android_app_ptr->activity;
    JNIEnv* env = 0;
    if ((*activity->vm)->AttachCurrentThread(activity->vm, &env, 0) != JNI_OK) {
        return false;
    }

    // activity.getIntent().getStringExtra(name)
    b8 found = false;
    jclass activity_class = (*env)->GetObjectClass(env, activity->clazz);
    jmethodID get_intent = (*env)->GetMethodID(env, activity_class, "getIntent", "()Landroid/content/Intent;");
    jobject intent = get_intent ? (*env)->CallObjectMethod(env, activity->clazz, get_intent) : 0;
    if (intent && !(*env)->ExceptionCheck(env)) {
        jclass intent_class = (*env)->GetObjectClass(env, intent);
        jmethodID get_string_extra = (*env)->GetMethodID(env, intent_class, "getStringExtra", "(Ljava/lang/String;)Ljava/lang/String;");
        jstring key = (*env)->NewStringUTF(env, name);
        jstring value = get_string_extra ? (jstring)(*env)->CallObjectMethod(env, intent, get_string_extra, key) : 0;
        if (value && !(*env)->ExceptionCheck(env)) {
            const char* chars = (*env)->GetStringUTFChars(env, value, 0);
            strncpy(out_value, chars, out_size - 1);
            out_value[out_size - 1] = 0;
            (*env)->ReleaseStringUTFChars(env, value, chars);
            (*env)->DeleteLocalRef(env, value);
            found = true;
        }
        (*env)->DeleteLocalRef(env, key);
        (*env)->DeleteLocalRef(env, intent_class);
        (*env)->DeleteLocalRef(env, intent);
    }
    if ((*env)->ExceptionCheck(env)) {
        (*env)->ExceptionClear(env);
    }
    (*env)->DeleteLocalRef(env, activity_class);

    (*activity->vm)->DetachCurrentThread(activity->vm);
    return found;
}

//START Android JNI
void* platform_android_env_get(b8* out_attached) {
    *out_attached = false;
    if (!android_app_ptr) return 0;
    JavaVM* vm = android_app_ptr->activity->vm;
    JNIEnv* env = 0;
    if ((*vm)->GetEnv(vm, (void**)&env, JNI_VERSION_1_6) == JNI_OK) return env;
    if ((*vm)->AttachCurrentThread(vm, &env, 0) != JNI_OK) return 0;
    *out_attached = true;
    return env;
}

void platform_android_env_done(void* jni_env, b8 attached) {
    JNIEnv* env = jni_env;
    if ((*env)->ExceptionCheck(env)) (*env)->ExceptionClear(env);
    if (attached) {
        JavaVM* vm = android_app_ptr->activity->vm;
        (*vm)->DetachCurrentThread(vm);
    }
}

void* platform_android_class_load(void* jni_env, const char* name) {
    JNIEnv* env = jni_env;
    jobject activity = android_app_ptr->activity->clazz;
    jclass activity_class = (*env)->GetObjectClass(env, activity);
    jmethodID get_loader = (*env)->GetMethodID(env, activity_class, "getClassLoader", "()Ljava/lang/ClassLoader;");
    jobject loader = get_loader ? (*env)->CallObjectMethod(env, activity, get_loader) : 0;
    jclass loader_class = loader ? (*env)->GetObjectClass(env, loader) : 0;
    jmethodID load = loader_class ? (*env)->GetMethodID(env, loader_class, "loadClass", "(Ljava/lang/String;)Ljava/lang/Class;") : 0;
    jstring class_name = load ? (*env)->NewStringUTF(env, name) : 0;
    jobject class = class_name ? (*env)->CallObjectMethod(env, loader, load, class_name) : 0;
    return (*env)->ExceptionCheck(env) ? 0 : class;
}
//END Android JNI

//START Android clipboard

// activity.getSystemService("clipboard")
static jobject android_clipboard_manager(JNIEnv* env) {
    jobject activity = android_app_ptr->activity->clazz;
    jclass activity_class = (*env)->GetObjectClass(env, activity);
    jmethodID get_service = (*env)->GetMethodID(env, activity_class, "getSystemService", "(Ljava/lang/String;)Ljava/lang/Object;");
    jstring name = (*env)->NewStringUTF(env, "clipboard");
    jobject manager = get_service ? (*env)->CallObjectMethod(env, activity, get_service, name) : 0;
    (*env)->DeleteLocalRef(env, name);
    (*env)->DeleteLocalRef(env, activity_class);
    if ((*env)->ExceptionCheck(env)) return 0;
    return manager;
}

// new String(bytes, "UTF-8"). (NewStringUTF takes modified UTF-8, which mangles emoji.)
static jstring android_string_from_utf8(JNIEnv* env, const char* text, u32 length) {
    jbyteArray bytes = (*env)->NewByteArray(env, (jsize)length);
    if (!bytes) return 0;
    (*env)->SetByteArrayRegion(env, bytes, 0, (jsize)length, (const jbyte*)text);
    jclass string_class = (*env)->FindClass(env, "java/lang/String");
    jmethodID init = (*env)->GetMethodID(env, string_class, "<init>", "([BLjava/lang/String;)V");
    jstring charset = (*env)->NewStringUTF(env, "UTF-8");
    jstring result = (jstring)(*env)->NewObject(env, string_class, init, bytes, charset);
    (*env)->DeleteLocalRef(env, charset);
    (*env)->DeleteLocalRef(env, string_class);
    (*env)->DeleteLocalRef(env, bytes);
    return (*env)->ExceptionCheck(env) ? 0 : result;
}

void platform_cursor_set(E_PLATFORM_CURSOR cursor) {
    (void)cursor;
}

b8 platform_mouse_lock(b8 lock) {
    (void)lock;
    return false;
}

void platform_clipboard_set_text(const char* text, u32 length) {
    clipboard_own_set(text, length);
    b8 attached;
    JNIEnv* env = platform_android_env_get(&attached);
    if (!env) return;
    jobject manager = android_clipboard_manager(env);
    jstring value = manager ? android_string_from_utf8(env, text ? text : "", text ? length : 0) : 0;
    if (value) {
        // manager.setPrimaryClip(ClipData.newPlainText("text", value))
        jclass clip_data_class = (*env)->FindClass(env, "android/content/ClipData");
        jmethodID new_plain_text = (*env)->GetStaticMethodID(env, clip_data_class, "newPlainText",
            "(Ljava/lang/CharSequence;Ljava/lang/CharSequence;)Landroid/content/ClipData;");
        jstring label = (*env)->NewStringUTF(env, "text");
        jobject clip = (*env)->CallStaticObjectMethod(env, clip_data_class, new_plain_text, label, value);
        if (clip && !(*env)->ExceptionCheck(env)) {
            jclass manager_class = (*env)->GetObjectClass(env, manager);
            jmethodID set_primary = (*env)->GetMethodID(env, manager_class, "setPrimaryClip", "(Landroid/content/ClipData;)V");
            if (set_primary) (*env)->CallVoidMethod(env, manager, set_primary, clip);
            (*env)->DeleteLocalRef(env, manager_class);
            (*env)->DeleteLocalRef(env, clip);
        }
        (*env)->DeleteLocalRef(env, label);
        (*env)->DeleteLocalRef(env, clip_data_class);
        (*env)->DeleteLocalRef(env, value);
    }
    if (manager) (*env)->DeleteLocalRef(env, manager);
    platform_android_env_done(env, attached);
}

void platform_clipboard_request_text(void) {
    b8 attached;
    JNIEnv* env = platform_android_env_get(&attached);
    if (!env) {
        clipboard_deliver_own();
        return;
    }
    b8 delivered = false;
    jobject manager = android_clipboard_manager(env);
    if (manager) {
        // manager.getPrimaryClip().getItemAt(0).coerceToText(activity).toString().getBytes("UTF-8")
        jclass manager_class = (*env)->GetObjectClass(env, manager);
        jmethodID get_primary = (*env)->GetMethodID(env, manager_class, "getPrimaryClip", "()Landroid/content/ClipData;");
        jobject clip = get_primary ? (*env)->CallObjectMethod(env, manager, get_primary) : 0;
        if (clip && !(*env)->ExceptionCheck(env)) {
            jclass clip_class = (*env)->GetObjectClass(env, clip);
            jmethodID item_count = (*env)->GetMethodID(env, clip_class, "getItemCount", "()I");
            jmethodID item_at = (*env)->GetMethodID(env, clip_class, "getItemAt", "(I)Landroid/content/ClipData$Item;");
            jobject item = (item_count && item_at && (*env)->CallIntMethod(env, clip, item_count) > 0)
                ? (*env)->CallObjectMethod(env, clip, item_at, 0) : 0;
            if (item && !(*env)->ExceptionCheck(env)) {
                jclass item_class = (*env)->GetObjectClass(env, item);
                jmethodID coerce = (*env)->GetMethodID(env, item_class, "coerceToText", "(Landroid/content/Context;)Ljava/lang/CharSequence;");
                jobject chars = coerce ? (*env)->CallObjectMethod(env, item, coerce, android_app_ptr->activity->clazz) : 0;
                if (chars && !(*env)->ExceptionCheck(env)) {
                    jclass object_class = (*env)->FindClass(env, "java/lang/Object");
                    jmethodID to_string = (*env)->GetMethodID(env, object_class, "toString", "()Ljava/lang/String;");
                    jstring string = (jstring)(*env)->CallObjectMethod(env, chars, to_string);
                    if (string && !(*env)->ExceptionCheck(env)) {
                        jclass string_class = (*env)->GetObjectClass(env, string);
                        jmethodID get_bytes = (*env)->GetMethodID(env, string_class, "getBytes", "(Ljava/lang/String;)[B");
                        jstring charset = (*env)->NewStringUTF(env, "UTF-8");
                        jbyteArray bytes = (jbyteArray)(*env)->CallObjectMethod(env, string, get_bytes, charset);
                        if (bytes && !(*env)->ExceptionCheck(env)) {
                            jsize length = (*env)->GetArrayLength(env, bytes);
                            char* text = malloc((size_t)length + 1);
                            if (text) {
                                (*env)->GetByteArrayRegion(env, bytes, 0, length, (jbyte*)text);
                                text[length] = 0;
                                clipboard_deliver(text, (u32)length);
                                delivered = true;
                                free(text);
                            }
                            (*env)->DeleteLocalRef(env, bytes);
                        }
                        (*env)->DeleteLocalRef(env, charset);
                        (*env)->DeleteLocalRef(env, string_class);
                        (*env)->DeleteLocalRef(env, string);
                    }
                    (*env)->DeleteLocalRef(env, object_class);
                    (*env)->DeleteLocalRef(env, chars);
                }
                (*env)->DeleteLocalRef(env, item_class);
                (*env)->DeleteLocalRef(env, item);
            }
            (*env)->DeleteLocalRef(env, clip_class);
            (*env)->DeleteLocalRef(env, clip);
        }
        (*env)->DeleteLocalRef(env, manager_class);
        (*env)->DeleteLocalRef(env, manager);
    }
    platform_android_env_done(env, attached);
    if (!delivered) clipboard_deliver("", 0);
}
//END Android clipboard

b8 platform_system_startup(u64* memory_requirement, void* state, void* config) {
    *memory_requirement = sizeof(PLATFORM_STATE);
    if (state == 0) {
        return true;
    }

    if (!android_app_ptr) {
        PRINT_ERROR("platform_android_set_app must be called before the engine starts.");
        return false;
    }

    platform_windows_start(0);
    state_ptr = (PLATFORM_STATE*)state;
    yzero_memory(state_ptr, sizeof(PLATFORM_STATE));
    state_ptr->app = android_app_ptr;
    state_ptr->app->userData = state_ptr;
    state_ptr->app->onAppCmd = handle_app_cmd;

    // The input queue is moved onto this thread when Android provides it (APP_CMD_INPUT_CHANGED).
    if (!input_thread_start()) {
        return false;
    }

    if (!extract_assets(state_ptr->app->activity->assetManager)) {
        PRINT_ERROR("Failed to extract APK assets.");
        return false;
    }

    platform_android_dialogs_resume();

    // The renderer needs a window to create its surface, and Android hands it over asynchronously.
    PRINT_INFO("Waiting for the native window...");
    while (!state_ptr->handle.window) {
        pump_looper(-1);
        if (state_ptr->app->destroyRequested) {
            PRINT_ERROR("Activity destroyed before a native window was created.");
            return false;
        }
    }

    return true;
}

void platform_system_shutdown(void* platform_state) {
    platform_windows_stop();
    if (!state_ptr) {
        return;
    }

    struct android_app* app = state_ptr->app;

    // If the engine decided to quit by itself, tell Android to close the activity,
    // then wait until it's actually torn down before android_main returns.
    if (!app->destroyRequested) {
        ANativeActivity_finish(app->activity);
        while (!app->destroyRequested) {
            pump_looper(-1);
        }
    }

    if (app->inputQueue) {
        AInputQueue_detachLooper(app->inputQueue);
    }
    input_thread_stop();

    app->onAppCmd = 0;
    app->userData = 0;
    state_ptr = 0;
}

b8 platform_pump_messages(void) {
    if (!state_ptr) {
        return false;
    }

    // Without a window there is nothing to draw. Android wakes this when something happens; answers from other threads,
    // such as of a file dialog, wait until the time is over.
    const b8 is_waiting = !state_ptr->handle.window && !platform_xr_available();
    pump_looper(is_waiting ? 100 : 0);
    process_buffered_input();
    platform_android_text_update();

    return !state_ptr->app->destroyRequested;
}

void* platform_allocate(u64 size, b8 aligned) {
    return malloc(size);
}
void platform_free(void* block, b8 aligned) {
    free(block);
}
void* platform_zero_memory(void* block, u64 size) {
    return memset(block, 0, size);
}
void* platform_copy_memory(void* dest, const void* source, u64 size) {
    return memcpy(dest, source, size);
}
void* platform_set_memory(void* dest, i32 value, u64 size) {
    return memset(dest, value, size);
}

void platform_console_write(const char* message, u8 color) {
    // ERROR,WARN,INFO,DEBUG,TRACE
    const android_LogPriority priorities[] = {ANDROID_LOG_ERROR, ANDROID_LOG_WARN, ANDROID_LOG_INFO, ANDROID_LOG_DEBUG, ANDROID_LOG_VERBOSE};
    __android_log_write(priorities[color], "YwmaaEngine", message);
}

f64 platform_get_absolute_time(void) {
    ysim_tick_guard_check("platform_get_absolute_time", "the fixed tick index or fixed_dt");
    struct timespec now;
    clock_gettime(CLOCK_MONOTONIC, &now);
    return now.tv_sec + now.tv_nsec * 0.000000001;
}

void platform_sleep(u64 ms) {
    struct timespec ts;
    ts.tv_sec = ms / 1000;
    ts.tv_nsec = (ms % 1000) * 1000 * 1000;
    nanosleep(&ts, 0);
}

i32 platform_get_processor_count(void) {
    i32 processor_count = (i32)sysconf(_SC_NPROCESSORS_CONF);
    i32 processors_available = (i32)sysconf(_SC_NPROCESSORS_ONLN);
    PRINT_INFO("%i processor cores detected, %i cores available.", processor_count, processors_available);
    return processors_available;
}

void platform_get_handle_info(u64* out_size, void* memory) {
    *out_size = sizeof(ANDROID_HANDLE_INFO);
    if (!memory) {
        return;
    }

    ycopy_memory(memory, &state_ptr->handle, *out_size);
}

const char* platform_dynamic_library_extension(void) {
    return ".so";
}

const char* platform_dynamic_library_prefix(void) {
    // Bare library names are resolved from the APK's native library directory.
    return "lib";
}

// The APK's native library directory is read-only, so there's nothing to copy or hot-reload.
E_PLATFORM_ERROR_CODE platform_copy_file(const char* source, const char* dest, b8 overwrite_if_exists) {
    return PLATFORM_ERROR_UNSUPPORTED;
}

b8 platform_watch_file(const char* file_path, u32* out_watch_id) {
    if (out_watch_id) *out_watch_id = INVALID_ID;
    return false;
}

b8 platform_unwatch_file(u32 watch_id) {
    return false;
}

static void pump_looper(i32 timeout_ms) {
    for (;;) {
        i32 events = 0;
        struct android_poll_source* source = 0;
        i32 ident = ALooper_pollOnce(timeout_ms, 0, &events, (void**)&source);
        if (ident < 0) {
            // Timed out, woken up or errored: nothing else is queued.
            break;
        }

        if (source) {
            source->process(android_app_ptr, source);
        }

        if (android_app_ptr->destroyRequested) {
            break;
        }

        // Drain whatever else is queued without blocking.
        timeout_ms = 0;
    }
}

static void fire_resize_if_changed(void) {
    if (!state_ptr->handle.window) {
        return;
    }

    i32 width = ANativeWindow_getWidth(state_ptr->handle.window);
    i32 height = ANativeWindow_getHeight(state_ptr->handle.window);
    if (width <= 0 || height <= 0 || (width == state_ptr->width && height == state_ptr->height)) {
        return;
    }

    state_ptr->width = width;
    state_ptr->height = height;

    platform_window_resized(0, (u32)width, (u32)height, platform_display_scale_get());
}

static void handle_app_cmd(struct android_app* app, int32_t cmd) {
    switch (cmd) {
        case APP_CMD_INIT_WINDOW:
            PRINT_INFO("Native window created.");
            state_ptr->handle.window = app->window;
            platform_android_display_update();
            fire_resize_if_changed();
            break;
        case APP_CMD_TERM_WINDOW:
            state_ptr->handle.window = 0;
            // In XR nothing is drawn to it, and headsets take it away while they start, pause and resume an app. OpenXR says when to quit.
            if (platform_xr_available()) {
                PRINT_INFO("Native window destroyed, going on in XR.");
                break;
            }
            // The app went to the background, or another one covers it, such as a file dialog.
            PRINT_INFO("Native window destroyed, waiting for the next one.");
            state_ptr->width = state_ptr->height = 0;
            engine_window_lost();
            break;
        case APP_CMD_WINDOW_RESIZED:
        case APP_CMD_CONTENT_RECT_CHANGED:
        case APP_CMD_CONFIG_CHANGED:
            platform_android_display_update();
            fire_resize_if_changed();
            break;
        case APP_CMD_INPUT_CHANGED:
            // The glue attached the new queue to this thread's looper, move it to the input thread.
            if (app->inputQueue) {
                pthread_mutex_lock(&queue_mutex);
                gone_queue = 0;  // a new one can be at the old one's address
                pthread_mutex_unlock(&queue_mutex);
                AInputQueue_detachLooper(app->inputQueue);
                AInputQueue_attachLooper(app->inputQueue, state_ptr->input_looper, ALOOPER_POLL_CALLBACK, input_queue_callback, app->inputQueue);
            }
            break;
        case APP_CMD_LOST_FOCUS:
            state_ptr->mouse_button_state = 0;
            platform_android_gamepads_release();  // what happens to them now isn't sent here
            platform_window_focus_changed(0, false);
            input_process_focus_lost();
            break;
        case APP_CMD_GAINED_FOCUS:
            platform_window_focus_changed(0, true);
            input_process_focus_gained();
            break;
        case APP_CMD_LOW_MEMORY:
            PRINT_WARNING("Android reported low memory.");
            break;
        case APP_CMD_DESTROY:
            PRINT_INFO("Activity destroy requested.");
            break;
        default:
            break;
    }
}

static void process_mouse_buttons(i32 button_state) {
    i32 changed = button_state ^ state_ptr->mouse_button_state;
    state_ptr->mouse_button_state = button_state;

    if (changed & AMOTION_EVENT_BUTTON_PRIMARY) {
        input_process_button(BUTTON_LEFT, (button_state & AMOTION_EVENT_BUTTON_PRIMARY) != 0);
    }
    if (changed & AMOTION_EVENT_BUTTON_SECONDARY) {
        input_process_button(BUTTON_RIGHT, (button_state & AMOTION_EVENT_BUTTON_SECONDARY) != 0);
    }
    if (changed & AMOTION_EVENT_BUTTON_TERTIARY) {
        input_process_button(BUTTON_MIDDLE, (button_state & AMOTION_EVENT_BUTTON_TERTIARY) != 0);
    }
}

static void process_touch_event(const BUFFERED_INPUT_EVENT* event, i32 action) {
    // Every event carries all fingers on the screen.
    for (u32 i = 0; i < event->pointer_count; ++i) {
        platform_touch_moved(event->pointers[i].id, event->pointers[i].x, event->pointers[i].y);
    }
    // Only the finger at the action index went down or up.
    u32 index = (event->action & AMOTION_EVENT_ACTION_POINTER_INDEX_MASK) >> AMOTION_EVENT_ACTION_POINTER_INDEX_SHIFT;
    switch (action) {
        case AMOTION_EVENT_ACTION_DOWN:
        case AMOTION_EVENT_ACTION_POINTER_DOWN:
            if (index < event->pointer_count) platform_touch_pressed(event->pointers[index].id, event->pointers[index].x, event->pointers[index].y);
            break;
        case AMOTION_EVENT_ACTION_UP:
        case AMOTION_EVENT_ACTION_POINTER_UP:
            if (index < event->pointer_count) platform_touch_released(event->pointers[index].id);
            break;
        case AMOTION_EVENT_ACTION_CANCEL:
            for (u32 i = 0; i < event->pointer_count; ++i) platform_touch_cancelled(event->pointers[i].id);
            break;
        default:
            break;
    }
}

static void process_pen_event(const BUFFERED_INPUT_EVENT* event) {
    if (event->pen_contact == PEN_CONTACT_CANCELLED) {
        platform_pen_cancelled();
        return;
    }
    if (event->pen_contact != PEN_CONTACT_SAME) platform_pen_sample(&event->pen);
    // Some pens still send the mouse's buttons.
    platform_pen_buttons((event->button_state & (AMOTION_EVENT_BUTTON_STYLUS_PRIMARY | AMOTION_EVENT_BUTTON_SECONDARY)) != 0,
                         (event->button_state & (AMOTION_EVENT_BUTTON_STYLUS_SECONDARY | AMOTION_EVENT_BUTTON_TERTIARY)) != 0);
}

// Runs on the game thread, feeds a buffered event to the input system.
static void process_buffered_input_event(const BUFFERED_INPUT_EVENT* event) {
    if (event->is_gamepad) {
        if (event->type == AINPUT_EVENT_TYPE_KEY) platform_android_gamepad_key(event->device, event->key_code, event->action == AKEY_EVENT_ACTION_DOWN);
        else platform_android_gamepad_motion(event->device, event->gamepad_axes);
        return;
    }
    if (event->is_pen) {
        process_pen_event(event);
        return;
    }
    if (event->type == AINPUT_EVENT_TYPE_KEY) {
        input_process_key(platform_android_translate_keycode(event->key_code), event->action == AKEY_EVENT_ACTION_DOWN);
        if (event->action == AKEY_EVENT_ACTION_DOWN) platform_android_text_key(event->device, event->key_code, event->meta_state);
        return;
    }

    i32 action = event->action & AMOTION_EVENT_ACTION_MASK;
    if (action == AMOTION_EVENT_ACTION_SCROLL) {
        // Right and up are positive, same as the other platforms.
        input_process_mouse_wheel(event->scroll_x, event->scroll_y);
    } else if ((event->source & AINPUT_SOURCE_MOUSE) == AINPUT_SOURCE_MOUSE) {
        if (event->pointer_count > 0) {
            input_process_mouse_move(event->pointers[0].x, event->pointers[0].y);
        }
        process_mouse_buttons(event->button_state);
    } else {
        process_touch_event(event, action);
    }
}

static void process_buffered_input(void) {
    // Copy the events out, so the input thread isn't blocked while the engine handles them.
    static BUFFERED_INPUT_EVENT events[INPUT_EVENT_BUFFER_SIZE];
    pthread_mutex_lock(&state_ptr->input_mutex);
    u32 count = state_ptr->input_event_count;
    ycopy_memory(events, state_ptr->input_events, sizeof(BUFFERED_INPUT_EVENT) * count);
    state_ptr->input_event_count = 0;
    pthread_mutex_unlock(&state_ptr->input_mutex);

    for (u32 i = 0; i < count; ++i) {
        process_buffered_input_event(&events[i]);
    }
}

static void input_event_push(const BUFFERED_INPUT_EVENT* event) {
    pthread_mutex_lock(&state_ptr->input_mutex);
    const u32 count = state_ptr->input_event_count;
    BUFFERED_INPUT_EVENT* last = count ? &state_ptr->input_events[count - 1] : 0;
    // Sticks move many times a frame: keep the newest, so they can't fill the buffer while a scene
    // loads. Not if the directional pad changed, or a tap would be lost.
    if (last && last->is_gamepad && event->is_gamepad && last->type == AINPUT_EVENT_TYPE_MOTION && event->type == AINPUT_EVENT_TYPE_MOTION &&
        last->device == event->device &&
        last->gamepad_axes[AMOTION_EVENT_AXIS_HAT_X] == event->gamepad_axes[AMOTION_EVENT_AXIS_HAT_X] &&
        last->gamepad_axes[AMOTION_EVENT_AXIS_HAT_Y] == event->gamepad_axes[AMOTION_EVENT_AXIS_HAT_Y]) {
        *last = *event;
    } else if (last && count > INPUT_EVENT_BUFFER_SIZE / 2 && last->is_pen && event->is_pen && last->pen_contact == event->pen_contact &&
               last->button_state == event->button_state) {
        // The same for a pen, but only when the game is far behind: its strokes need all samples.
        *last = *event;
    } else if (count < INPUT_EVENT_BUFFER_SIZE) {
        state_ptr->input_events[state_ptr->input_event_count++] = *event;
    }
    pthread_mutex_unlock(&state_ptr->input_mutex);
}

// Android can put several movements in one event: the older ones come first, as its history.
static void buffer_gamepad_motion(const AInputEvent* event) {
    BUFFERED_INPUT_EVENT buffered = {.type = AINPUT_EVENT_TYPE_MOTION, .is_gamepad = true, .device = AInputEvent_getDeviceId(event)};
    const size_t history = AMotionEvent_getHistorySize(event);
    for (size_t h = 0; h <= history; ++h) {
        for (i32 axis = 0; axis < ANDROID_GAMEPAD_AXIS_COUNT; ++axis) {
            if (!((ANDROID_GAMEPAD_AXES >> axis) & 1u)) continue;
            buffered.gamepad_axes[axis] = h < history ? AMotionEvent_getHistoricalAxisValue(event, axis, 0, h) : AMotionEvent_getAxisValue(event, axis, 0);
        }
        input_event_push(&buffered);
    }
}

static b8 is_pen_tool(const AInputEvent* event, size_t pointer) {
    const i32 tool = AMotionEvent_getToolType(event, pointer);
    return tool == AMOTION_EVENT_TOOL_TYPE_STYLUS || tool == AMOTION_EVENT_TOOL_TYPE_ERASER;
}

static void buffer_pen_motion(const AInputEvent* event, size_t pointer) {
    const i32 action = AMotionEvent_getAction(event) & AMOTION_EVENT_ACTION_MASK;
    const size_t changed = (size_t)((AMotionEvent_getAction(event) & AMOTION_EVENT_ACTION_POINTER_INDEX_MASK) >> AMOTION_EVENT_ACTION_POINTER_INDEX_SHIFT);
    BUFFERED_INPUT_EVENT buffered = {.type = AINPUT_EVENT_TYPE_MOTION, .is_pen = true, .button_state = AMotionEvent_getButtonState(event)};
    switch (action) {
        case AMOTION_EVENT_ACTION_DOWN:
        case AMOTION_EVENT_ACTION_MOVE: buffered.pen_contact = PEN_CONTACT_DOWN; break;
        case AMOTION_EVENT_ACTION_UP:
        case AMOTION_EVENT_ACTION_HOVER_ENTER:
        case AMOTION_EVENT_ACTION_HOVER_MOVE: buffered.pen_contact = PEN_CONTACT_UP; break;
        // With a finger from the same device: only the pointer at the index changed.
        case AMOTION_EVENT_ACTION_POINTER_DOWN: buffered.pen_contact = PEN_CONTACT_DOWN; break;
        case AMOTION_EVENT_ACTION_POINTER_UP: buffered.pen_contact = changed == pointer ? PEN_CONTACT_UP : PEN_CONTACT_DOWN; break;
        case AMOTION_EVENT_ACTION_CANCEL: buffered.pen_contact = PEN_CONTACT_CANCELLED; break;
        default: buffered.pen_contact = PEN_CONTACT_SAME; break;
    }
    buffered.pen.is_down = buffered.pen_contact == PEN_CONTACT_DOWN;
    buffered.pen.is_eraser = AMotionEvent_getToolType(event, pointer) == AMOTION_EVENT_TOOL_TYPE_ERASER;

    // Older movements first, as for gamepads.
    const size_t history = AMotionEvent_getHistorySize(event);
    for (size_t h = 0; h <= history; ++h) {
        const b8 is_old = h < history;
        INPUT_PEN_SAMPLE* pen = &buffered.pen;
        pen->position.x = is_old ? AMotionEvent_getHistoricalX(event, pointer, h) : AMotionEvent_getX(event, pointer);
        pen->position.y = is_old ? AMotionEvent_getHistoricalY(event, pointer, h) : AMotionEvent_getY(event, pointer);
        pen->pressure = is_old ? AMotionEvent_getHistoricalPressure(event, pointer, h) : AMotionEvent_getPressure(event, pointer);
        pen->tilt = platform_pen_tilt(
            is_old ? AMotionEvent_getHistoricalAxisValue(event, AMOTION_EVENT_AXIS_TILT, pointer, h) : AMotionEvent_getAxisValue(event, AMOTION_EVENT_AXIS_TILT, pointer),
            is_old ? AMotionEvent_getHistoricalOrientation(event, pointer, h) : AMotionEvent_getOrientation(event, pointer));
        pen->timestamp = (f64)(is_old ? AMotionEvent_getHistoricalEventTime(event, h) : AMotionEvent_getEventTime(event)) * 0.000000001;
        input_event_push(&buffered);
    }
}

// Runs on the input thread: copies what the engine needs, the event itself is
// finished right after. Returns whether the event is handled (unknown keys go to the system).
static b8 buffer_input_event(const AInputEvent* event) {
    BUFFERED_INPUT_EVENT buffered = {0};
    buffered.type = AInputEvent_getType(event);
    buffered.source = AInputEvent_getSource(event);

    if (buffered.type == AINPUT_EVENT_TYPE_KEY) {
        buffered.action = AKeyEvent_getAction(event);
        buffered.key_code = AKeyEvent_getKeyCode(event);
        buffered.device = AInputEvent_getDeviceId(event);
        buffered.meta_state = AKeyEvent_getMetaState(event);
        buffered.is_gamepad = platform_android_gamepad_takes_key(buffered.device, buffered.key_code);
        // Let the system handle keys we don't know about (volume, etc).
        if (buffered.action == AKEY_EVENT_ACTION_MULTIPLE ||
            (!buffered.is_gamepad && platform_android_translate_keycode(buffered.key_code) == KEYS_MAX_KEYS)) {
            return false;
        }
        // The engine times repeats itself.
        if (buffered.action == AKEY_EVENT_ACTION_DOWN && AKeyEvent_getRepeatCount(event) > 0) {
            return true;
        }
    } else if (buffered.type == AINPUT_EVENT_TYPE_MOTION && (buffered.source & AINPUT_SOURCE_JOYSTICK) == AINPUT_SOURCE_JOYSTICK) {
        buffer_gamepad_motion(event);
        return true;
    } else if (buffered.type == AINPUT_EVENT_TYPE_MOTION) {
        buffered.action = AMotionEvent_getAction(event);
        buffered.button_state = AMotionEvent_getButtonState(event);
        buffered.scroll_x = AMotionEvent_getAxisValue(event, AMOTION_EVENT_AXIS_HSCROLL, 0);
        buffered.scroll_y = AMotionEvent_getAxisValue(event, AMOTION_EVENT_AXIS_VSCROLL, 0);
        const u32 changed = (u32)(buffered.action & AMOTION_EVENT_ACTION_POINTER_INDEX_MASK) >> AMOTION_EVENT_ACTION_POINTER_INDEX_SHIFT;
        const size_t pointer_count = AMotionEvent_getPointerCount(event);
        i32 pen = -1;
        for (size_t i = 0; i < pointer_count; ++i) {
            if (is_pen_tool(event, i)) {
                if (pen < 0) pen = (i32)i;
                // A finger from the same device can be in the same event. For it, the pen's coming and going is nothing.
                if (i == changed && (buffered.action & AMOTION_EVENT_ACTION_MASK) != AMOTION_EVENT_ACTION_CANCEL) buffered.action = AMOTION_EVENT_ACTION_MOVE;
                continue;
            }
            if (buffered.pointer_count == INPUT_MAX_TOUCHES) break;
            INPUT_TOUCH* pointer = &buffered.pointers[buffered.pointer_count];
            pointer->id = (u32)AMotionEvent_getPointerId(event, i);
            pointer->x = (i16)AMotionEvent_getX(event, i);
            pointer->y = (i16)AMotionEvent_getY(event, i);
            // Its index is another one without the pen.
            if (i == changed) buffered.action = (buffered.action & ~AMOTION_EVENT_ACTION_POINTER_INDEX_MASK) | (i32)(buffered.pointer_count << AMOTION_EVENT_ACTION_POINTER_INDEX_SHIFT);
            buffered.pointer_count++;
        }
        if (pen >= 0) {
            buffer_pen_motion(event, (size_t)pen);
            if (!buffered.pointer_count) return true;
        }
    } else {
        return false;
    }

    input_event_push(&buffered);
    return true;
}

// Called on the input thread whenever the input queue has events.
static int input_queue_callback(int fd, int events, void* data) {
    AInputQueue* queue = (AInputQueue*)data;
    AInputEvent* event = 0;
    pthread_mutex_lock(&queue_mutex);
    if (queue == gone_queue) {
        pthread_mutex_unlock(&queue_mutex);
        return 1;  // the engine's thread takes it off this looper
    }
    while (AInputQueue_getEvent(queue, &event) >= 0) {
        // Not a gamepad's buttons: some on-screen keyboards keep them while they are open.
        b8 is_for_input_method = AInputEvent_getType(event) != AINPUT_EVENT_TYPE_KEY ||
                                 !platform_android_gamepad_takes_key(AInputEvent_getDeviceId(event), AKeyEvent_getKeyCode(event));
        if (is_for_input_method && AInputQueue_preDispatchEvent(queue, event)) {
            continue;
        }
        AInputQueue_finishEvent(queue, event, buffer_input_event(event));
    }
    pthread_mutex_unlock(&queue_mutex);
    // Keep receiving callbacks.
    return 1;
}

// On Android's main thread.
static void input_queue_destroyed(ANativeActivity* activity, AInputQueue* queue) {
    pthread_mutex_lock(&queue_mutex);
    gone_queue = queue;
    pthread_mutex_unlock(&queue_mutex);
    queue_destroyed(activity, queue);
}

static void* input_thread_main(void* params) {
    ALooper* looper = ALooper_prepare(0);
    ALooper_acquire(looper);

    pthread_mutex_lock(&state_ptr->input_mutex);
    state_ptr->input_looper = looper;
    pthread_cond_signal(&state_ptr->input_looper_ready);
    pthread_mutex_unlock(&state_ptr->input_mutex);

    while (state_ptr->input_thread_running) {
        ALooper_pollOnce(-1, 0, 0, 0);
    }

    ALooper_release(looper);
    return 0;
}

static b8 input_thread_start(void) {
    pthread_mutex_init(&state_ptr->input_mutex, 0);
    pthread_cond_init(&state_ptr->input_looper_ready, 0);
    queue_destroyed = state_ptr->app->activity->callbacks->onInputQueueDestroyed;
    state_ptr->app->activity->callbacks->onInputQueueDestroyed = input_queue_destroyed;
    state_ptr->input_thread_running = true;
    if (pthread_create(&state_ptr->input_thread, 0, input_thread_main, 0) != 0) {
        PRINT_ERROR("Failed to create the input thread.");
        return false;
    }

    // Wait for its looper, input queues get attached to it.
    pthread_mutex_lock(&state_ptr->input_mutex);
    while (!state_ptr->input_looper) {
        pthread_cond_wait(&state_ptr->input_looper_ready, &state_ptr->input_mutex);
    }
    pthread_mutex_unlock(&state_ptr->input_mutex);
    return true;
}

static void input_thread_stop(void) {
    if (!state_ptr->input_looper) {
        return;
    }
    state_ptr->input_thread_running = false;
    ALooper_wake(state_ptr->input_looper);
    pthread_join(state_ptr->input_thread, 0);
    state_ptr->input_looper = 0;
    pthread_cond_destroy(&state_ptr->input_looper_ready);
    pthread_mutex_destroy(&state_ptr->input_mutex);
}

// Creates every missing parent directory of the given file path.
static b8 create_parent_directories(const char* file_path) {
    char path[512];
    if (string_length(file_path) >= sizeof(path)) {
        return false;
    }
    string_ncopy(path, file_path, sizeof(path));

    for (char* c = path + 1; *c; ++c) {
        if (*c != '/') {
            continue;
        }
        *c = 0;
        if (mkdir(path, 0755) != 0 && errno != EEXIST) {
            PRINT_ERROR("Failed to create directory '%s' (errno=%i)", path, errno);
            return false;
        }
        *c = '/';
    }
    return true;
}

static b8 extract_asset(AAssetManager* asset_manager, const char* asset_path, void* buffer, u64 buffer_size) {
    AAsset* asset = AAssetManager_open(asset_manager, asset_path, AASSET_MODE_STREAMING);
    if (!asset) {
        PRINT_ERROR("Asset listed in the manifest is missing from the APK: '%s'", asset_path);
        return false;
    }

    char out_path[512];
    string_format(out_path, "%s/%s", ASSET_EXTRACT_DIR, asset_path);

    b8 success = false;
    FILE* out_file = 0;
    if (create_parent_directories(out_path)) {
        out_file = fopen(out_path, "wb");
    }
    if (!out_file) {
        PRINT_ERROR("Failed to open '%s' for writing.", out_path);
        goto cleanup;
    }

    i32 read;
    while ((read = AAsset_read(asset, buffer, buffer_size)) > 0) {
        if (fwrite(buffer, 1, read, out_file) != (u64)read) {
            PRINT_ERROR("Failed to write '%s'.", out_path);
            goto cleanup;
        }
    }
    success = read == 0;

cleanup:
    if (out_file) {
        fclose(out_file);
    }
    AAsset_close(asset);
    return success;
}

// Copies the APK's assets into internal storage once per build, so the rest of the engine
// can keep using plain file IO (including writing cached files next to the assets).
static b8 extract_assets(AAssetManager* asset_manager) {
    const char* pak = engine_pak_get();
    if (pak && pak[0]) {
        PRINT_INFO("Booting from archive '%s'; skipping loose asset extraction.", pak);
        return true;
    }
    AAsset* manifest_asset = AAssetManager_open(asset_manager, ASSET_MANIFEST_NAME, AASSET_MODE_BUFFER);
    if (!manifest_asset) {
        PRINT_ERROR("'%s' is missing from the APK.", ASSET_MANIFEST_NAME);
        return false;
    }

    u64 manifest_size = (u64)AAsset_getLength(manifest_asset);
    char* manifest = platform_allocate(manifest_size + 1, false);
    ycopy_memory(manifest, AAsset_getBuffer(manifest_asset), manifest_size);
    manifest[manifest_size] = 0;
    AAsset_close(manifest_asset);

    // Skip extraction if the manifest from the last extraction matches this build's.
    b8 up_to_date = false;
    FILE* existing = fopen(ASSET_EXTRACT_DIR "/" ASSET_MANIFEST_NAME, "rb");
    if (existing) {
        char* existing_manifest = platform_allocate(manifest_size + 1, false);
        u64 existing_size = fread(existing_manifest, 1, manifest_size + 1, existing);
        up_to_date = existing_size == manifest_size && memcmp(existing_manifest, manifest, manifest_size) == 0;
        platform_free(existing_manifest, false);
        fclose(existing);
    }

    if (up_to_date) {
        PRINT_INFO("Assets are up to date.");
        platform_free(manifest, false);
        return true;
    }

    PRINT_INFO("Extracting assets to '%s/%s'...", android_app_ptr->activity->internalDataPath, ASSET_EXTRACT_DIR);
    const u64 buffer_size = 1024 * 1024;
    void* buffer = platform_allocate(buffer_size, false);
    b8 success = true;
    u32 count = 0;

    // Skip the first line, it's the build version.
    char* line = strchr(manifest, '\n');
    while (line && success) {
        ++line;
        char* end = strchr(line, '\n');
        if (end) {
            *end = 0;
        }
        if (*line) {
            success = extract_asset(asset_manager, line, buffer, buffer_size);
            ++count;
        }
        if (end) {
            // Restore the manifest content, it's written to disk below.
            *end = '\n';
        }
        line = end;
    }
    platform_free(buffer, false);

    // Written last, so an interrupted extraction is redone on the next launch.
    if (success) {
        FILE* manifest_file = 0;
        if (create_parent_directories(ASSET_EXTRACT_DIR "/" ASSET_MANIFEST_NAME)) {
            manifest_file = fopen(ASSET_EXTRACT_DIR "/" ASSET_MANIFEST_NAME, "wb");
        }
        if (manifest_file) {
            fwrite(manifest, 1, manifest_size, manifest_file);
            fclose(manifest_file);
        }
        PRINT_INFO("Extracted %u assets.", count);
    }

    platform_free(manifest, false);
    return success;
}

E_KEYS platform_android_translate_keycode(i32 key_code) {
    if (key_code >= AKEYCODE_A && key_code <= AKEYCODE_Z) {
        return KEY_A + (key_code - AKEYCODE_A);
    }
    if (key_code >= AKEYCODE_0 && key_code <= AKEYCODE_9) {
        return KEY_0 + (key_code - AKEYCODE_0);
    }
    if (key_code >= AKEYCODE_NUMPAD_0 && key_code <= AKEYCODE_NUMPAD_9) {
        return KEY_NUMPAD0 + (key_code - AKEYCODE_NUMPAD_0);
    }
    if (key_code >= AKEYCODE_F1 && key_code <= AKEYCODE_F12) {
        return KEY_F1 + (key_code - AKEYCODE_F1);
    }

    switch (key_code) {
        // The back button/gesture behaves like escape.
        case AKEYCODE_BACK:
        case AKEYCODE_ESCAPE:
            return KEY_ESCAPE;
        case AKEYCODE_DEL:
            return KEY_BACKSPACE;
        case AKEYCODE_FORWARD_DEL:
            return KEY_DELETE;
        case AKEYCODE_ENTER:
        case AKEYCODE_NUMPAD_ENTER:
            return KEY_ENTER;
        case AKEYCODE_TAB:
            return KEY_TAB;
        case AKEYCODE_SPACE:
            return KEY_SPACE;
        case AKEYCODE_BREAK:
            return KEY_PAUSE;
        case AKEYCODE_CAPS_LOCK:
            return KEY_CAPITAL;
        case AKEYCODE_PAGE_UP:
            return KEY_PAGEUP;
        case AKEYCODE_PAGE_DOWN:
            return KEY_PAGEDOWN;
        case AKEYCODE_MOVE_END:
            return KEY_END;
        case AKEYCODE_MOVE_HOME:
            return KEY_HOME;
        case AKEYCODE_DPAD_LEFT:
            return KEY_LEFT;
        case AKEYCODE_DPAD_UP:
            return KEY_UP;
        case AKEYCODE_DPAD_RIGHT:
            return KEY_RIGHT;
        case AKEYCODE_DPAD_DOWN:
            return KEY_DOWN;
        case AKEYCODE_INSERT:
            return KEY_INSERT;
        case AKEYCODE_SYSRQ:
            return KEY_PRINTSCREEN;
        case AKEYCODE_META_LEFT:
            return KEY_LSUPER;
        case AKEYCODE_META_RIGHT:
            return KEY_RSUPER;
        case AKEYCODE_NUMPAD_MULTIPLY:
            return KEY_MULTIPLY;
        case AKEYCODE_NUMPAD_ADD:
            return KEY_ADD;
        case AKEYCODE_NUMPAD_SUBTRACT:
            return KEY_SUBTRACT;
        case AKEYCODE_NUMPAD_DOT:
            return KEY_DECIMAL;
        case AKEYCODE_NUMPAD_DIVIDE:
            return KEY_DIVIDE;
        case AKEYCODE_NUMPAD_EQUALS:
            return KEY_NUMPAD_EQUAL;
        case AKEYCODE_NUM_LOCK:
            return KEY_NUMLOCK;
        case AKEYCODE_SCROLL_LOCK:
            return KEY_SCROLL;
        case AKEYCODE_SHIFT_LEFT:
            return KEY_LSHIFT;
        case AKEYCODE_SHIFT_RIGHT:
            return KEY_RSHIFT;
        case AKEYCODE_CTRL_LEFT:
            return KEY_LCONTROL;
        case AKEYCODE_CTRL_RIGHT:
            return KEY_RCONTROL;
        case AKEYCODE_ALT_LEFT:
            return KEY_LALT;
        case AKEYCODE_ALT_RIGHT:
            return KEY_RALT;
        case AKEYCODE_SEMICOLON:
            return KEY_SEMICOLON;
        case AKEYCODE_APOSTROPHE:
            return KEY_APOSTROPHE;
        case AKEYCODE_EQUALS:
            return KEY_EQUAL;
        case AKEYCODE_COMMA:
            return KEY_COMMA;
        case AKEYCODE_MINUS:
            return KEY_MINUS;
        case AKEYCODE_PERIOD:
            return KEY_PERIOD;
        case AKEYCODE_SLASH:
            return KEY_SLASH;
        case AKEYCODE_GRAVE:
            return KEY_GRAVE;
        case AKEYCODE_LEFT_BRACKET:
            return KEY_LBRACKET;
        case AKEYCODE_BACKSLASH:
            return KEY_BACKSLASH;
        case AKEYCODE_RIGHT_BRACKET:
            return KEY_RBRACKET;
        default:
            return KEYS_MAX_KEYS;
    }
}

// NOTE: Begin threads.

b8 ythread_create(PFN_THREAD_START start_function_ptr, void* params, b8 auto_detach, YTHREAD* out_thread) {
    if (!start_function_ptr) {
        return false;
    }

    // pthread_create uses a function pointer that returns void*, so cold-cast to this type.
    i32 result = pthread_create((pthread_t*)&out_thread->thread_id, 0, (void* (*)(void*))start_function_ptr, params);
    if (result != 0) {
        switch (result) {
            case EAGAIN:
                PRINT_ERROR("Failed to create thread: insufficient resources to create another thread.");
                return false;
            case EINVAL:
                PRINT_ERROR("Failed to create thread: invalid settings were passed in attributes..");
                return false;
            default:
                PRINT_ERROR("Failed to create thread: an unhandled error has occurred. errno=%i", result);
                return false;
        }
    }
    PRINT_DEBUG("Starting process on thread id: %#x", out_thread->thread_id);

    // Only save off the handle if not auto-detaching.
    if (!auto_detach) {
        out_thread->internal_data = platform_allocate(sizeof(u64), false);
        *(u64*)out_thread->internal_data = out_thread->thread_id;
    } else {
        // If immediately detaching, make sure the operation is a success.
        result = pthread_detach((pthread_t)out_thread->thread_id);
        if (result != 0) {
            PRINT_ERROR("Failed to detach newly-created thread. errno=%i", result);
            return false;
        }
    }

    return true;
}

void ythread_destroy(YTHREAD* thread) {
    ythread_cancel(thread);
}

b8 ythread_join(YTHREAD* thread) {
    if (!thread || !thread->internal_data) {
        return false;
    }
    i32 result = pthread_join(*(pthread_t*)thread->internal_data, 0);
    platform_free(thread->internal_data, false);
    thread->internal_data = 0;
    thread->thread_id = 0;
    if (result != 0) {
        PRINT_ERROR("Failed to join thread. errno=%i", result);
        return false;
    }
    return true;
}

void ythread_detach(YTHREAD* thread) {
    if (thread->internal_data) {
        i32 result = pthread_detach(*(pthread_t*)thread->internal_data);
        if (result != 0) {
            PRINT_ERROR("Failed to detach thread %#x. errno=%i", thread->thread_id, result);
        }
        platform_free(thread->internal_data, false);
        thread->internal_data = 0;
    }
}

void ythread_cancel(YTHREAD* thread) {
    // Bionic has no pthread_cancel. Detach instead, the thread is expected
    // to exit by itself once its owner stops it (e.g. the job system's running flag).
    ythread_detach(thread);
    thread->thread_id = 0;
}

b8 ythread_is_active(YTHREAD* thread) {
    // TODO: Find a better way to verify this.
    return thread->internal_data != 0;
}

void ythread_sleep(YTHREAD* thread, u64 ms) {
    platform_sleep(ms);
}

u64 platform_current_thread_id(void) {
    return (u64)pthread_self();
}
// NOTE: End threads.

// NOTE: Begin mutexes
b8 ymutex_create(YMUTEX* out_mutex) {
    if (!out_mutex) {
        return false;
    }

    // Initialize
    pthread_mutex_t mutex;
    i32 result = pthread_mutex_init(&mutex, 0);
    if (result != 0) {
        PRINT_ERROR("Mutex creation failure!");
        return false;
    }

    // Save off the mutex handle.
    out_mutex->internal_data = platform_allocate(sizeof(pthread_mutex_t), false);
    *(pthread_mutex_t*)out_mutex->internal_data = mutex;

    return true;
}

void ymutex_destroy(YMUTEX* mutex) {
    if (mutex) {
        i32 result = pthread_mutex_destroy((pthread_mutex_t*)mutex->internal_data);
        if (result != 0) {
            PRINT_ERROR("Unable to destroy mutex. errno=%i", result);
        }

        platform_free(mutex->internal_data, false);
        mutex->internal_data = 0;
    }
}

b8 ymutex_lock(YMUTEX* mutex) {
    if (!mutex) {
        return false;
    }

    i32 result = pthread_mutex_lock((pthread_mutex_t*)mutex->internal_data);
    if (result != 0) {
        PRINT_ERROR("Unable to obtain mutex lock. errno=%i", result);
        return false;
    }
    return true;
}

b8 ymutex_unlock(YMUTEX* mutex) {
    if (!mutex || !mutex->internal_data) {
        return false;
    }

    i32 result = pthread_mutex_unlock((pthread_mutex_t*)mutex->internal_data);
    if (result != 0) {
        PRINT_ERROR("Unable to unlock mutex. errno=%i", result);
        return false;
    }
    return true;
}
// NOTE: End mutexes

#endif // defined(YPLATFORM_ANDROID)
