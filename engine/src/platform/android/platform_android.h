#pragma once

#include "defines.h"

#if defined(YPLATFORM_ANDROID)

/**
 * @brief Obtains the JNI handles of the running activity, for platform layers that need
 * them (e.g. the OpenXR loader).
 *
 * @param out_vm A pointer to hold the JavaVM*.
 * @param out_activity A pointer to hold the activity's jobject.
 */
void platform_android_jni_get(void** out_vm, void** out_activity);

#endif // defined(YPLATFORM_ANDROID)
