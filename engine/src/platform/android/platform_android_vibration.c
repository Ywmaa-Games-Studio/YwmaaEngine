/* PLATFORM ANDROID VIBRATION.c
 * The phone's vibration, through Vibration.java.
**/

#include "platform/platform_vibration.h"
#include "platform_android.h"

#if defined(YPLATFORM_ANDROID)

#include "core/logger.h"

#include <jni.h>

static b8 is_started;
static jclass vibration_class;  // 0: the device can't vibrate
static jmethodID method_haptic;
static jmethodID method_vibrate;

static void start(JNIEnv* env) {
    is_started = true;
    void *vm, *activity;
    platform_android_jni_get(&vm, &activity);
    jclass class = platform_android_class_load(env, "com.ywmaa.ywmaaengine.Vibration");
    jmethodID init = class ? (*env)->GetStaticMethodID(env, class, "start", "(Landroid/content/Context;)Z") : 0;
    if (init) method_haptic = (*env)->GetStaticMethodID(env, class, "haptic", "(I)Z");
    if (method_haptic) method_vibrate = (*env)->GetStaticMethodID(env, class, "vibrate", "(FI)Z");
    if (!method_vibrate) {
        PRINT_ERROR("The app has no working Vibration class: it won't vibrate.");
        return;
    }
    const b8 can_vibrate = (*env)->CallStaticBooleanMethod(env, class, init, (jobject)activity);
    if ((*env)->ExceptionCheck(env) || !can_vibrate) {
        PRINT_INFO("This device can't vibrate.");
        return;
    }
    vibration_class = (*env)->NewGlobalRef(env, class);
}

b8 platform_haptic(E_INPUT_HAPTIC haptic) {
    if (is_started && !vibration_class) return false;
    b8 attached;
    JNIEnv* env = platform_android_env_get(&attached);
    if (!env) return false;
    if (!is_started) start(env);
    const b8 done = vibration_class && (*env)->CallStaticBooleanMethod(env, vibration_class, method_haptic, (jint)haptic);
    platform_android_env_done(env, attached);
    return done;
}

b8 platform_vibrate(f32 strength, f32 seconds) {
    if (is_started && !vibration_class) return false;
    b8 attached;
    JNIEnv* env = platform_android_env_get(&attached);
    if (!env) return false;
    if (!is_started) start(env);
    const b8 done = vibration_class && (*env)->CallStaticBooleanMethod(env, vibration_class, method_vibrate, strength, (jint)(seconds * 1000.0f + 0.5f));
    platform_android_env_done(env, attached);
    return done;
}

#endif
