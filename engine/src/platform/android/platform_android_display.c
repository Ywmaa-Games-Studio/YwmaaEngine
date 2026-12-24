/* PLATFORM ANDROID DISPLAY.c
 * The screen's scale and safe area.
**/

#include "../platform.h"
#include "platform_android.h"

#if defined(YPLATFORM_ANDROID)

#include <jni.h>

static f32 display_scale = 1.0f;
static f32 safe_area[4];  // left, top, right, bottom

f32 platform_display_scale_get(void) {
    return display_scale;
}

void platform_safe_area_get(f32* out_left, f32* out_top, f32* out_right, f32* out_bottom) {
    *out_left = safe_area[0];
    *out_top = safe_area[1];
    *out_right = safe_area[2];
    *out_bottom = safe_area[3];
}

// These return 0 after a failure, and do nothing with a null object, so calls can follow each other.
static b8 failed(JNIEnv* env) {
    if (!(*env)->ExceptionCheck(env)) return false;
    (*env)->ExceptionClear(env);
    return true;
}

static jobject object_call(JNIEnv* env, jobject object, const char* name, const char* signature) {
    if (!object) return 0;
    jmethodID method = (*env)->GetMethodID(env, (*env)->GetObjectClass(env, object), name, signature);
    jobject result = method ? (*env)->CallObjectMethod(env, object, method) : 0;
    return failed(env) ? 0 : result;
}

static void scale_read(JNIEnv* env, jobject activity) {
    jobject resources = object_call(env, activity, "getResources", "()Landroid/content/res/Resources;");
    jobject metrics = object_call(env, resources, "getDisplayMetrics", "()Landroid/util/DisplayMetrics;");
    if (!metrics) return;
    jfieldID field = (*env)->GetFieldID(env, (*env)->GetObjectClass(env, metrics), "density", "F");
    f32 density = field ? (*env)->GetFloatField(env, metrics, field) : 0.0f;
    if (!failed(env) && density > 0.0f) display_scale = density;
}

static jint type_mask(JNIEnv* env, jclass types, const char* name) {
    jmethodID method = (*env)->GetStaticMethodID(env, types, name, "()I");
    jint mask = method ? (*env)->CallStaticIntMethod(env, types, method) : 0;
    return failed(env) ? 0 : mask;
}

static void safe_area_read(JNIEnv* env, jobject activity) {
    jobject window = object_call(env, activity, "getWindow", "()Landroid/view/Window;");
    jobject view = object_call(env, window, "getDecorView", "()Landroid/view/View;");
    jobject insets = object_call(env, view, "getRootWindowInsets", "()Landroid/view/WindowInsets;");
    if (!insets) return;  // not laid out yet

    // Android 11 and later: the notch and the bars. Before, the app hides the bars, and 9 and 10 have the notch.
    jobject edges = 0;
    const char* names[4] = {"left", "top", "right", "bottom"};
    jclass types = (*env)->FindClass(env, "android/view/WindowInsets$Type");
    if (!failed(env) && types) {
        jint mask = type_mask(env, types, "systemBars") | type_mask(env, types, "displayCutout");
        jmethodID get = (*env)->GetMethodID(env, (*env)->GetObjectClass(env, insets), "getInsets", "(I)Landroid/graphics/Insets;");
        if (get) edges = (*env)->CallObjectMethod(env, insets, get, mask);
        if (failed(env) || !edges) return;
        jclass class = (*env)->GetObjectClass(env, edges);
        for (u32 i = 0; i < 4; ++i) {
            jfieldID field = (*env)->GetFieldID(env, class, names[i], "I");
            safe_area[i] = field ? (f32)(*env)->GetIntField(env, edges, field) : 0.0f;
            if (failed(env)) safe_area[i] = 0.0f;
        }
        return;
    }
    const char* methods[4] = {"getSafeInsetLeft", "getSafeInsetTop", "getSafeInsetRight", "getSafeInsetBottom"};
    jobject cutout = object_call(env, insets, "getDisplayCutout", "()Landroid/view/DisplayCutout;");
    for (u32 i = 0; i < 4; ++i) {
        jmethodID method = cutout ? (*env)->GetMethodID(env, (*env)->GetObjectClass(env, cutout), methods[i], "()I") : 0;
        safe_area[i] = method ? (f32)(*env)->CallIntMethod(env, cutout, method) : 0.0f;
        if (failed(env)) safe_area[i] = 0.0f;
    }
}

void platform_android_display_update(void) {
    void *vm_pointer, *activity;
    platform_android_jni_get(&vm_pointer, &activity);
    JavaVM* vm = vm_pointer;
    if (!vm || !activity) return;
    JNIEnv* env = 0;
    b8 attached = false;
    if ((*vm)->GetEnv(vm, (void**)&env, JNI_VERSION_1_6) != JNI_OK) {
        if ((*vm)->AttachCurrentThread(vm, &env, 0) != JNI_OK) return;
        attached = true;
    }
    if ((*env)->PushLocalFrame(env, 32) == 0) {
        scale_read(env, (jobject)activity);
        safe_area_read(env, (jobject)activity);
        (*env)->PopLocalFrame(env, 0);
    } else {
        failed(env);
    }
    if (attached) (*vm)->DetachCurrentThread(vm);
}

#endif
