/* PLATFORM ANDROID TEXT.c
 * Typed text: the on-screen keyboard through TextInput.java, and the characters of real keyboards.
**/

#include "../platform.h"
#include "platform_android.h"

#if defined(YPLATFORM_ANDROID)

#include "core/event.h"
#include "core/logger.h"
#include "input/input.h"

#include <jni.h>
#include <pthread.h>
#include <stdlib.h>
#include <string.h>

typedef enum E_TEXT_EDIT {
    TEXT_EDIT_CHANGE,
    TEXT_EDIT_KEY,
    TEXT_EDIT_INSET
} E_TEXT_EDIT;

// What the keyboard did, on its way from Android's main thread to the engine's.
typedef struct TEXT_EDIT {
    struct TEXT_EDIT* next;
    E_TEXT_EDIT type;
    i32 field;
    i32 key_code;
    i32 inset;
    i32 move_before;  // arrow presses, right positive
    i32 backspaces;
    i32 move_after;
    u32 insert_length;
    u32 composition_length;
    u32 composition_cursor[2];
    char text[];  // what is inserted, then the composition
} TEXT_EDIT;

static pthread_mutex_t edits_mutex = PTHREAD_MUTEX_INITIALIZER;
static TEXT_EDIT* edits_first;
static TEXT_EDIT* edits_last;

// The engine's thread only.
static jclass text_input_class;
static jobject text_input;
static jmethodID method_set;
static jmethodID method_unicode;
static b8 is_started;
static PLATFORM_TEXT_INPUT current;
static b8 is_active;
// Counts the text fields, and the times the caret was moved: edits made for an earlier one are dropped.
static i32 field;
static u32 keyboard_inset;

//START Android's main thread
static void edit_push(TEXT_EDIT* edit) {
    pthread_mutex_lock(&edits_mutex);
    if (edits_last) edits_last->next = edit;
    else edits_first = edit;
    edits_last = edit;
    pthread_mutex_unlock(&edits_mutex);
}

static void JNICALL native_edit(JNIEnv* env, jclass class, jint edit_field, jint move_before, jint backspaces, jbyteArray insert,
                                jint move_after, jbyteArray composition, jint composition_start, jint composition_end) {
    (void)class;
    jsize insert_length = (*env)->GetArrayLength(env, insert);
    jsize composition_length = (*env)->GetArrayLength(env, composition);
    TEXT_EDIT* edit = calloc(1, sizeof(TEXT_EDIT) + (size_t)insert_length + (size_t)composition_length);
    if (!edit) return;
    edit->type = TEXT_EDIT_CHANGE;
    edit->field = edit_field;
    edit->move_before = move_before;
    edit->backspaces = backspaces;
    edit->move_after = move_after;
    edit->insert_length = (u32)insert_length;
    edit->composition_length = (u32)composition_length;
    edit->composition_cursor[0] = (u32)composition_start;
    edit->composition_cursor[1] = (u32)composition_end;
    (*env)->GetByteArrayRegion(env, insert, 0, insert_length, (jbyte*)edit->text);
    (*env)->GetByteArrayRegion(env, composition, 0, composition_length, (jbyte*)edit->text + insert_length);
    edit_push(edit);
}

static void JNICALL native_key(JNIEnv* env, jclass class, jint edit_field, jint key_code) {
    (void)env;
    (void)class;
    TEXT_EDIT* edit = calloc(1, sizeof(TEXT_EDIT));
    if (!edit) return;
    edit->type = TEXT_EDIT_KEY;
    edit->field = edit_field;
    edit->key_code = key_code;
    edit_push(edit);
}

static void JNICALL native_inset(JNIEnv* env, jclass class, jint pixels) {
    (void)env;
    (void)class;
    TEXT_EDIT* edit = calloc(1, sizeof(TEXT_EDIT));
    if (!edit) return;
    edit->type = TEXT_EDIT_INSET;
    edit->inset = pixels;
    edit_push(edit);
}
//END Android's main thread

// Loads the Java class through the activity: FindClass on this thread sees only Android's own classes.
static void start(JNIEnv* env, jobject activity) {
    is_started = true;
    jclass activity_class = (*env)->GetObjectClass(env, activity);
    jmethodID get_loader = (*env)->GetMethodID(env, activity_class, "getClassLoader", "()Ljava/lang/ClassLoader;");
    jobject loader = get_loader ? (*env)->CallObjectMethod(env, activity, get_loader) : 0;
    jclass loader_class = loader ? (*env)->GetObjectClass(env, loader) : 0;
    jmethodID load = loader_class ? (*env)->GetMethodID(env, loader_class, "loadClass", "(Ljava/lang/String;)Ljava/lang/Class;") : 0;
    jstring name = load ? (*env)->NewStringUTF(env, "com.ywmaa.ywmaaengine.TextInput") : 0;
    jclass class = name ? (jclass)(*env)->CallObjectMethod(env, loader, load, name) : 0;
    if (class && !(*env)->ExceptionCheck(env)) {
        const JNINativeMethod natives[] = {
            {"nativeEdit", "(III[BI[BII)V", (void*)native_edit},
            {"nativeKey", "(II)V", (void*)native_key},
            {"nativeInset", "(I)V", (void*)native_inset}};
        jmethodID init = (*env)->GetMethodID(env, class, "<init>", "(Landroid/app/Activity;)V");
        if (init) method_set = (*env)->GetMethodID(env, class, "set", "(ZIZI)V");
        if (method_set) method_unicode = (*env)->GetStaticMethodID(env, class, "unicode", "(III)I");
        if (method_unicode && (*env)->RegisterNatives(env, class, natives, 3) == JNI_OK) {
            jobject object = (*env)->NewObject(env, class, init, activity);
            if (object && !(*env)->ExceptionCheck(env)) {
                text_input_class = (*env)->NewGlobalRef(env, class);
                text_input = (*env)->NewGlobalRef(env, object);
            }
        }
    }
    if ((*env)->ExceptionCheck(env)) {
        (*env)->ExceptionDescribe(env);
        (*env)->ExceptionClear(env);
    }
    if (!text_input) PRINT_ERROR("The app has no working TextInput class: the on-screen keyboard and typed characters won't work.");
}

// The JNI env with the Java class loaded, or 0. Give it back with env_done.
static JNIEnv* env_get(b8* out_attached) {
    *out_attached = false;
    void *vm_pointer, *activity;
    platform_android_jni_get(&vm_pointer, &activity);
    JavaVM* vm = vm_pointer;
    if (!vm) return 0;
    JNIEnv* env = 0;
    if ((*vm)->GetEnv(vm, (void**)&env, JNI_VERSION_1_6) != JNI_OK) {
        if ((*vm)->AttachCurrentThread(vm, &env, 0) != JNI_OK) return 0;
        *out_attached = true;
    }
    if (!is_started) start(env, (jobject)activity);
    if (text_input) return env;
    if (*out_attached) (*vm)->DetachCurrentThread(vm);
    return 0;
}

static void env_done(JNIEnv* env, b8 attached) {
    if ((*env)->ExceptionCheck(env)) {
        (*env)->ExceptionDescribe(env);
        (*env)->ExceptionClear(env);
    }
    if (!attached) return;
    void *vm, *activity;
    platform_android_jni_get(&vm, &activity);
    (*(JavaVM*)vm)->DetachCurrentThread(vm);
}

// Starts over with an empty copy of the text on the keyboard's side.
static void field_send(void) {
    ++field;
    input_process_composition(0, 0, 0, 0);
    b8 attached;
    JNIEnv* env = env_get(&attached);
    if (!env) return;
    (*env)->CallVoidMethod(env, text_input, method_set, (jboolean)is_active, (jint)current.type, (jboolean)current.is_multiline, (jint)field);
    env_done(env, attached);
}

void platform_text_input_set(const PLATFORM_TEXT_INPUT* request) {
    b8 wanted = request != 0;
    b8 changed = wanted != is_active || (wanted && (request->type != current.type || request->is_multiline != current.is_multiline));
    if (request) current = *request;
    if (!changed) return;
    is_active = wanted;
    field_send();
}

void platform_text_input_cancel(void) {
    if (is_active) field_send();
}

u32 platform_keyboard_inset_get(void) {
    return keyboard_inset;
}

static void key_press(E_KEYS key, i32 count) {
    for (i32 i = 0; i < count; ++i) {
        input_process_key(key, true);
        input_process_key(key, false);
    }
}

static void arrows_press(i32 moves) {
    key_press(moves < 0 ? KEY_LEFT : KEY_RIGHT, moves < 0 ? -moves : moves);
}

void platform_android_text_update(void) {
    pthread_mutex_lock(&edits_mutex);
    TEXT_EDIT* edit = edits_first;
    edits_first = edits_last = 0;
    pthread_mutex_unlock(&edits_mutex);

    while (edit) {
        if (edit->type == TEXT_EDIT_INSET) {
            keyboard_inset = (u32)edit->inset;
            event_fire(EVENT_CODE_KEYBOARD_INSET, 0, (EVENT_CONTEXT){0});
        } else if (edit->field == field && is_active) {
            if (edit->type == TEXT_EDIT_KEY) {
                E_KEYS key = platform_android_translate_keycode(edit->key_code);
                if (key != KEYS_MAX_KEYS) key_press(key, 1);
            } else {
                if (edit->move_before || edit->backspaces || edit->insert_length || edit->move_after) {
                    // The composition isn't part of the text these edit.
                    input_process_composition(0, 0, 0, 0);
                    arrows_press(edit->move_before);
                    key_press(KEY_BACKSPACE, edit->backspaces);
                    input_process_text(edit->text, edit->insert_length);
                    arrows_press(edit->move_after);
                }
                input_process_composition(edit->text + edit->insert_length, edit->composition_length,
                                          edit->composition_cursor[0], edit->composition_cursor[1]);
            }
        }
        TEXT_EDIT* next = edit->next;
        free(edit);
        edit = next;
    }
}

void platform_android_text_key(i32 device, i32 key_code, i32 meta_state) {
    b8 attached;
    JNIEnv* env = env_get(&attached);
    if (!env) return;
    jint codepoint = (*env)->CallStaticIntMethod(env, text_input_class, method_unicode, (jint)device, (jint)key_code, (jint)meta_state);
    b8 is_valid = !(*env)->ExceptionCheck(env);
    env_done(env, attached);
    if (is_valid && codepoint > 0) input_process_char((u32)codepoint);
    // The on-screen keyboard's copy of the text doesn't have this.
    if (is_active) platform_text_input_cancel();
}

#endif
