/* SHELL ANDROID.c
 * The system's file dialogs (platform_shell.h), and the files that were chosen there (io/picked.h), through FileDialogs.java.
 *
 * Reading goes straight to the file. What is written goes to a file of the app first, and from there to the chosen one after
 * it is closed: providers can be slow, and then the chosen file is never half written because the program stopped.
**/
#define _GNU_SOURCE  // funopen64
#include "platform/platform_shell.h"
#include "platform_android.h"

#if defined(YPLATFORM_ANDROID)

#include "core/logger.h"
#include "io/picked.h"

#include <errno.h>
#include <jni.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

// It is there while a dialog is open: Android can stop the app meanwhile, and the answer comes after it was started again.
// In the app's own folder.
#define OPEN_MARK "file_dialog_open"
#define WRITE_BUFFER_SIZE (64 * 1024)

typedef struct ANSWER {
    struct ANSWER* next;
    u32 request, purpose;
    b8 is_late;
    E_PLATFORM_FILE_DIALOG_RESULT result;
    u32* roots;
    u32 root_count;
} ANSWER;

static pthread_mutex_t answers_mutex = PTHREAD_MUTEX_INITIALIZER;
static ANSWER* answers_first;
static ANSWER* answers_last;
static _Atomic u32 has_answers;

static jclass dialogs_class;  // 0: not started, or it can't
static jmethodID method_open, method_cancel, method_read, method_save, method_create, method_remove, method_release, method_list;

//START What was chosen. Android's threads
// out_roots gets those without a parent, if it isn't 0.
static void nodes_add(JNIEnv* env, u32 parent, jintArray numbers_array, jlongArray sizes_array, jobjectArray names, u32* out_roots, u32* out_root_count) {
    const u32 count = (u32)(*env)->GetArrayLength(env, names);
    jint* numbers = (*env)->GetIntArrayElements(env, numbers_array, 0);
    jlong* sizes = (*env)->GetLongArrayElements(env, sizes_array, 0);
    u32* nodes = malloc(sizeof(u32) * (count + 1));
    for (u32 i = 0; numbers && sizes && nodes && i < count; ++i) {
        jbyteArray name_array = (*env)->GetObjectArrayElement(env, names, (jsize)i);
        const jsize length = (*env)->GetArrayLength(env, name_array);
        char* name = calloc(1, (size_t)length + 1);
        if (!name) break;
        (*env)->GetByteArrayRegion(env, name_array, 0, length, (jbyte*)name);
        (*env)->DeleteLocalRef(env, name_array);
        const jint* at = numbers + i * 3;
        const PICKED_ITEM item = {.name = name, .reference = (u64)at[1], .size = (u64)sizes[i * 2], .modified = sizes[i * 2 + 1],
                                  .is_folder = (at[2] & 1) != 0, .is_listed = (at[2] & 2) != 0, .is_writable = (at[2] & 4) != 0};
        nodes[i] = picked_add(at[0] < 0 ? parent : nodes[at[0]], &item);
        free(name);
        if (at[0] < 0 && out_roots) out_roots[(*out_root_count)++] = nodes[i];
    }
    free(nodes);
    if (sizes) (*env)->ReleaseLongArrayElements(env, sizes_array, sizes, JNI_ABORT);
    if (numbers) (*env)->ReleaseIntArrayElements(env, numbers_array, numbers, JNI_ABORT);
}

static void JNICALL native_answer(JNIEnv* env, jclass class, jint request, jint purpose, jboolean is_late, jint result, jintArray numbers, jlongArray sizes, jobjectArray names) {
    (void)class;
    ANSWER* answer = calloc(1, sizeof(ANSWER));
    if (!answer) return;
    answer->request = (u32)request;
    answer->purpose = (u32)purpose;
    answer->is_late = is_late;
    answer->result = (E_PLATFORM_FILE_DIALOG_RESULT)result;
    answer->roots = malloc(sizeof(u32) * ((u32)(*env)->GetArrayLength(env, names) + 1));
    if (answer->roots) nodes_add(env, 0, numbers, sizes, names, answer->roots, &answer->root_count);
    pthread_mutex_lock(&answers_mutex);
    if (answers_last) answers_last->next = answer;
    else answers_first = answer;
    answers_last = answer;
    pthread_mutex_unlock(&answers_mutex);
    atomic_store(&has_answers, 1);
}

static void JNICALL native_listed(JNIEnv* env, jclass class, jint node, jintArray numbers, jlongArray sizes, jobjectArray names) {
    (void)class;
    nodes_add(env, (u32)node, numbers, sizes, names, 0, 0);
}

static void JNICALL native_saved(JNIEnv* env, jclass class, jint node, jboolean is_saved, jlong size) {
    (void)env;
    (void)class;
    picked_save_ended((u32)node, is_saved ? FILE_SAVE_DONE : FILE_SAVE_FAILED, is_saved ? (u64)size : 0);
}
//END What was chosen

//START Calls to Java
static jbyteArray bytes_make(JNIEnv* env, const char* text) {
    const jsize length = text ? (jsize)strlen(text) : 0;
    jbyteArray bytes = (*env)->NewByteArray(env, length);
    if (bytes) (*env)->SetByteArrayRegion(env, bytes, 0, length, (const jbyte*)text);
    return bytes;
}

// Writes what went wrong into Android's log. False: something did.
static b8 call_worked(JNIEnv* env) {
    if (!(*env)->ExceptionCheck(env)) return true;
    (*env)->ExceptionDescribe(env);
    (*env)->ExceptionClear(env);
    return false;
}

static b8 files_list(u32 node, u64 reference) {
    b8 attached;
    JNIEnv* env = platform_android_env_get(&attached);
    if (!env) return false;
    const b8 is_listed = (*env)->CallStaticBooleanMethod(env, dialogs_class, method_list, (jint)reference, (jint)node);
    const b8 worked = call_worked(env);
    platform_android_env_done(env, attached);
    return is_listed && worked;
}

static b8 files_create(u64 parent, const char* name, b8 is_folder, u64* out_reference) {
    b8 attached;
    JNIEnv* env = platform_android_env_get(&attached);
    if (!env) return false;
    jbyteArray bytes = bytes_make(env, name);
    const jint reference = bytes ? (*env)->CallStaticIntMethod(env, dialogs_class, method_create, (jint)parent, bytes, (jboolean)is_folder) : 0;
    if (bytes) (*env)->DeleteLocalRef(env, bytes);
    const b8 worked = call_worked(env) && reference > 0;
    platform_android_env_done(env, attached);
    *out_reference = worked ? (u64)reference : 0;
    return worked;
}

static b8 call_with_reference(jmethodID method, u64 reference) {
    b8 attached;
    JNIEnv* env = platform_android_env_get(&attached);
    if (!env) return false;
    (*env)->CallStaticVoidMethod(env, dialogs_class, method, (jint)reference);
    const b8 worked = call_worked(env);
    platform_android_env_done(env, attached);
    return worked;
}

static b8 files_remove(u64 reference) {
    return call_with_reference(method_remove, reference);
}

static void files_release(u64 reference) {
    call_with_reference(method_release, reference);
}
//END Calls to Java

//START Reading
// Copies of a descriptor share their place in the file, so each reader has its own here.
typedef struct READER {
    int file;
    off64_t at;
} READER;

static int reader_read(void* cookie, char* out, int size) {
    READER* reader = cookie;
    ssize_t count;
    do count = pread64(reader->file, out, (size_t)size, reader->at);
    while (count < 0 && errno == EINTR);
    if (count > 0) reader->at += count;
    return (int)count;
}

static fpos64_t reader_seek(void* cookie, fpos64_t offset, int whence) {
    READER* reader = cookie;
    off64_t start = whence == SEEK_CUR ? reader->at : 0;
    if (whence == SEEK_END) {
        struct stat64 info;
        if (fstat64(reader->file, &info) != 0) return -1;
        start = info.st_size;
    }
    if (start + offset < 0) {
        errno = EINVAL;
        return -1;
    }
    return reader->at = start + offset;
}

static int reader_close(void* cookie) {
    READER* reader = cookie;
    const int result = close(reader->file);
    free(reader);
    return result;
}

static void* files_read(u64 reference, const char* path) {
    b8 attached;
    JNIEnv* env = platform_android_env_get(&attached);
    if (!env) return 0;
    int file = (*env)->CallStaticIntMethod(env, dialogs_class, method_read, (jint)reference);
    if (!call_worked(env)) file = -1;
    platform_android_env_done(env, attached);
    READER* reader = file >= 0 ? calloc(1, sizeof(READER)) : 0;
    if (!reader) {
        PRINT_ERROR("'%s' can't be read.", path);
        if (file >= 0) close(file);
        return 0;
    }
    reader->file = file;
    FILE* stream = funopen64(reader, reader_read, 0, reader_seek, reader_close);
    if (!stream) reader_close(reader);
    return stream;
}
//END Reading

//START Saving
typedef struct WRITER {
    int file;
    u32 node;
    u64 reference;
    b8 has_failed;
} WRITER;

static int writer_write(void* cookie, const char* data, int size) {
    WRITER* writer = cookie;
    int done = 0;
    while (done < size) {
        const ssize_t count = write(writer->file, data + done, (size_t)(size - done));
        if (count < 0 && errno == EINTR) continue;
        if (count <= 0) {
            PRINT_ERROR("A file can't be saved: %s", strerror(errno));
            writer->has_failed = true;
            return -1;
        }
        done += (int)count;
    }
    return done;
}

static fpos64_t writer_seek(void* cookie, fpos64_t offset, int whence) {
    return lseek64(((WRITER*)cookie)->file, offset, whence);
}

static int writer_close(void* cookie) {
    const WRITER writer = *(WRITER*)cookie;
    free(cookie);
    b8 attached;
    JNIEnv* env = writer.has_failed || lseek64(writer.file, 0, SEEK_SET) != 0 ? 0 : platform_android_env_get(&attached);
    if (!env) {
        close(writer.file);
        picked_save_ended(writer.node, FILE_SAVE_FAILED, 0);
        return -1;
    }
    (*env)->CallStaticVoidMethod(env, dialogs_class, method_save, (jint)writer.reference, (jint)writer.file, (jint)writer.node);
    const b8 worked = call_worked(env);
    platform_android_env_done(env, attached);
    if (!worked) picked_save_ended(writer.node, FILE_SAVE_FAILED, 0);
    return worked ? 0 : -1;
}

static void* files_write(u32 node, u64 reference, const char* path) {
    char name[] = "picked-save-XXXXXX";  // in the app's own folder
    const int file = mkstemp64(name);
    WRITER* writer = file >= 0 ? calloc(1, sizeof(WRITER)) : 0;
    if (file >= 0) unlink(name);  // it goes when it is closed, also if the app is stopped
    if (!writer) {
        PRINT_ERROR("'%s' can't be saved: %s", path, strerror(errno));
        if (file >= 0) close(file);
        return 0;
    }
    *writer = (WRITER){.file = file, .node = node, .reference = reference};
    FILE* stream = funopen64(writer, 0, writer_write, writer_seek, writer_close);
    if (!stream) {
        close(file);
        free(writer);
        return 0;
    }
    setvbuf(stream, 0, _IOFBF, WRITE_BUFFER_SIZE);
    return stream;
}
//END Saving

static const PICKED_BACKEND files_backend = {files_read, files_write, files_create, files_remove, files_list, files_release};

//START Dialogs
static b8 start(JNIEnv* env, jobject activity) {
    if (dialogs_class) return true;
    static const JNINativeMethod natives[] = {
        {"nativeAnswer", "(IIZI[I[J[[B)V", (void*)native_answer},
        {"nativeListed", "(I[I[J[[B)V", (void*)native_listed},
        {"nativeSaved", "(IZJ)V", (void*)native_saved}};
    static const struct {
        jmethodID* method;
        const char *name, *signature;
    } methods[] = {
        {&method_open, "open", "(Landroid/app/Activity;IIIZ[B[BI)V"}, {&method_cancel, "cancel", "(Landroid/app/Activity;I)V"},
        {&method_read, "read", "(I)I"}, {&method_save, "save", "(III)V"}, {&method_create, "create", "(I[BZ)I"},
        {&method_remove, "remove", "(I)V"}, {&method_release, "release", "(I)V"}, {&method_list, "list", "(II)Z"}};
    jclass class = platform_android_class_load(env, "com.ywmaa.ywmaaengine.FileDialogs");
    jmethodID begin = class ? (*env)->GetStaticMethodID(env, class, "start", "(Landroid/app/Activity;)V") : 0;
    b8 is_complete = begin != 0;
    for (u32 i = 0; i < sizeof(methods) / sizeof(methods[0]) && is_complete; ++i) {
        *methods[i].method = (*env)->GetStaticMethodID(env, class, methods[i].name, methods[i].signature);
        is_complete = *methods[i].method != 0;
    }
    if (is_complete) is_complete = (*env)->RegisterNatives(env, class, natives, 3) == JNI_OK;
    if (!is_complete) {
        call_worked(env);
        PRINT_ERROR("The app has no working FileDialogs class: it has no file dialogs.");
        return false;
    }
    dialogs_class = (*env)->NewGlobalRef(env, class);
    picked_start(&files_backend);
    (*env)->CallStaticVoidMethod(env, class, begin, activity);
    return call_worked(env);
}

static E_PLATFORM_SHELL_SUPPORT shell_support_get(E_PLATFORM_SHELL_FEATURE feature) {
    return feature == PLATFORM_SHELL_FILE_DIALOG ? PLATFORM_SHELL_SUPPORTED : PLATFORM_SHELL_UNSUPPORTED;
}

// For each filter a line.
static char* patterns_join(const PLATFORM_FILE_DIALOG_CONFIG* config) {
    u64 size = 1;
    for (u32 i = 0; i < config->filter_count; ++i) size += strlen(config->filters[i].patterns ? config->filters[i].patterns : "") + 1;
    char* joined = calloc(1, size);
    for (u32 i = 0; i < config->filter_count && joined; ++i) {
        strcat(joined, config->filters[i].patterns ? config->filters[i].patterns : "");
        strcat(joined, "\n");
    }
    return joined;
}

static b8 shell_dialog_open(u32 request, const PLATFORM_FILE_DIALOG_CONFIG* config) {
    b8 attached;
    JNIEnv* env = platform_android_env_get(&attached);
    if (!env) return false;
    void *vm, *activity;
    platform_android_jni_get(&vm, &activity);
    char* patterns = patterns_join(config);
    b8 is_open = patterns && (*env)->PushLocalFrame(env, 16) == 0;
    if (is_open) {
        is_open = start(env, activity);
        if (is_open) {
            FILE* mark = fopen(OPEN_MARK, "w");
            if (mark) fclose(mark);
            (*env)->CallStaticVoidMethod(env, dialogs_class, method_open, (jobject)activity, (jint)request, (jint)config->purpose, (jint)config->kind, (jboolean)config->is_multiple,
                                         bytes_make(env, patterns), bytes_make(env, config->file_name), (jint)picked_reference_get(config->folder ? config->folder : ""));
            is_open = call_worked(env);
        }
        (*env)->PopLocalFrame(env, 0);
    }
    free(patterns);
    platform_android_env_done(env, attached);
    return is_open;
}

static void shell_dialog_cancel(u32 request) {
    b8 attached;
    JNIEnv* env = platform_android_env_get(&attached);
    if (!env) return;
    void *vm, *activity;
    platform_android_jni_get(&vm, &activity);
    (*env)->CallStaticVoidMethod(env, dialogs_class, method_cancel, (jobject)activity, (jint)request);
    call_worked(env);
    platform_android_env_done(env, attached);
}

static void answer_send(const ANSWER* answer) {
    u32 size = 1;
    for (u32 i = 0; i < answer->root_count; ++i) size += picked_path_get(answer->roots[i], 0, 0) + 1;
    char* paths = calloc(1, size);
    u32 used = 0;
    for (u32 i = 0; paths && i < answer->root_count; ++i) used += picked_path_get(answer->roots[i], paths + used, size - used) + 1;
    const b8 is_wanted = answer->is_late || platform_shell_dialog_is_waited_for(answer->request);
    if (!is_wanted) {
        for (u32 i = 0, at = 0; paths && i < answer->root_count; ++i, at += (u32)strlen(paths + at) + 1) filesystem_release(paths + at);
    }
    const E_PLATFORM_FILE_DIALOG_RESULT result = paths && answer->roots ? answer->result : PLATFORM_FILE_DIALOG_FAILED;
    if (answer->is_late) platform_shell_dialog_answered_late(answer->purpose, result, paths, answer->root_count);
    else platform_shell_dialog_answered(answer->request, result, paths, answer->root_count);
    free(paths);
}

static void shell_update(void) {
    if (!atomic_load_explicit(&has_answers, memory_order_relaxed)) return;
    atomic_store(&has_answers, 0);
    pthread_mutex_lock(&answers_mutex);
    ANSWER* answer = answers_first;
    answers_first = answers_last = 0;
    pthread_mutex_unlock(&answers_mutex);
    if (answer) unlink(OPEN_MARK);  // before the program hears of it, and perhaps opens the next one
    while (answer) {
        ANSWER* next = answer->next;
        answer_send(answer);
        free(answer->roots);
        free(answer);
        answer = next;
    }
}

static void shell_stop(void) {}

static const PLATFORM_SHELL_BACKEND backend = {
    .support_get = shell_support_get, .dialog_open = shell_dialog_open, .dialog_cancel = shell_dialog_cancel,
    .update = shell_update, .stop = shell_stop,
};

const PLATFORM_SHELL_BACKEND* platform_shell_backend_get(void) {
    return &backend;
}

void platform_android_dialogs_resume(void) {
    if (access(OPEN_MARK, F_OK) != 0) return;
    unlink(OPEN_MARK);
    b8 attached;
    JNIEnv* env = platform_android_env_get(&attached);
    if (!env) return;
    void *vm, *activity;
    platform_android_jni_get(&vm, &activity);
    if ((*env)->PushLocalFrame(env, 16) == 0) {
        PRINT_INFO("The app was stopped while a file dialog was open. Its answer may still come.");
        if (start(env, activity)) platform_shell_support_get(PLATFORM_SHELL_FILE_DIALOG);  // now platform_shell.c asks for answers
        (*env)->PopLocalFrame(env, 0);
    }
    platform_android_env_done(env, attached);
}
//END Dialogs

#endif
