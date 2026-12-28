#include "platform_process.h"

#include "core/logger.h"
#include "core/ymemory.h"
#include "io/vfs.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#if defined(YPLATFORM_WEB) || defined(__ANDROID__) || defined(__EMSCRIPTEN__)
E_PLATFORM_ERROR_CODE platform_process_start(const PLATFORM_PROCESS_CONFIG* config, u32* out_process) {
    (void)config;
    *out_process = 0;
    return PLATFORM_ERROR_UNSUPPORTED;
}
E_PLATFORM_ERROR_CODE platform_process_leave(const char* const* arguments, const char* folder) {
    (void)arguments;
    (void)folder;
    return PLATFORM_ERROR_UNSUPPORTED;
}
E_PLATFORM_ERROR_CODE platform_file_show(const char* path) {
    (void)path;
    return PLATFORM_ERROR_UNSUPPORTED;
}
void platform_process_stop(u32 process) { (void)process; }
void platform_process_quit_ask(u32 process) { (void)process; }
void platform_process_quit_listen(void) {}
b8 platform_process_quit_was_asked(void) { return false; }
void platform_process_end_text(i32 code, char* out_text, u64 size) { snprintf(out_text, size, "It ended with code %i.", code); }
b8 platform_process_find(const char* name, char* out_path) {
    (void)name;
    out_path[0] = 0;
    return false;
}
void platform_process_update(void) {}
void platform_process_stop_all(void) {}
#else

#ifdef _WIN32
#include <windows.h>
#include <shellapi.h>
typedef struct SYSTEM_PROCESS {
    HANDLE process, job, output;
} SYSTEM_PROCESS;
#else
#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <sys/stat.h>
#include <sys/wait.h>
#ifdef __linux__
#include <sys/prctl.h>
#endif
#include <unistd.h>
typedef struct SYSTEM_PROCESS {
    pid_t process;
    int output;
} SYSTEM_PROCESS;
#endif

#define PROCESSES_MAX 8
#define LINE_MAX_BYTES 2048

typedef struct PROCESS {
    u32 id;  // 0: free
    PLATFORM_PROCESS_CONFIG config;
    SYSTEM_PROCESS system;
    char line[LINE_MAX_BYTES];
    u32 length;
} PROCESS;

static PROCESS processes[PROCESSES_MAX];
static u32 last_id;

//START The system's functions
#ifdef _WIN32
#define WIDE_MAX 32768  // the longest command that Windows takes

static b8 to_wide(const char* text, wchar_t* out, int capacity) {
    return MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, text, -1, out, capacity) > 0;
}

// Quoted so that the program gets back exactly these arguments.
static u64 argument_write(const char* argument, char* out, u64 length, u64 capacity) {
#define PUT(c) do { if (length + 1 < capacity) out[length] = (c); ++length; } while (0)
    if (length) PUT(' ');
    PUT('"');
    u32 slashes = 0;
    for (const char* c = argument; *c; ++c) {
        if (*c == '"') for (u32 i = 0; i <= slashes; ++i) PUT('\\');
        slashes = *c == '\\' ? slashes + 1 : 0;
        PUT(*c);
    }
    for (u32 i = 0; i < slashes; ++i) PUT('\\');
    PUT('"');
#undef PUT
    return length;
}

static b8 system_start(const PLATFORM_PROCESS_CONFIG* config, SYSTEM_PROCESS* out) {
    char* command = yallocate(WIDE_MAX, MEMORY_TAG_STRING);
    wchar_t* wide = yallocate(WIDE_MAX * sizeof(wchar_t), MEMORY_TAG_STRING);
    u64 length = 0;
    for (u32 i = 0; config->arguments[i]; ++i) length = argument_write(config->arguments[i], command, length, WIDE_MAX);
    wchar_t folder[VFS_PATH_MAX + 64];
    b8 ok = length < WIDE_MAX;
    if (ok) command[length] = 0;
    ok = ok && to_wide(command, wide, WIDE_MAX) && (!config->folder || to_wide(config->folder, folder, VFS_PATH_MAX + 64));
    HANDLE read = 0, write = 0;
    SECURITY_ATTRIBUTES inherited = {.nLength = sizeof(inherited), .bInheritHandle = TRUE};
    ok = ok && CreatePipe(&read, &write, &inherited, 1 << 16) && SetHandleInformation(read, HANDLE_FLAG_INHERIT, 0);
    HANDLE job = ok ? CreateJobObjectW(0, 0) : 0;
    PROCESS_INFORMATION info = {0};
    if (ok) {
        // With this, nothing it starts outlives this program, also after a crash.
        JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits = {0};
        limits.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
        SetInformationJobObject(job, JobObjectExtendedLimitInformation, &limits, sizeof(limits));
        STARTUPINFOW startup = {.cb = sizeof(startup), .dwFlags = STARTF_USESTDHANDLES, .hStdOutput = write, .hStdError = write};
        ok = CreateProcessW(0, wide, 0, 0, TRUE, CREATE_NO_WINDOW | CREATE_SUSPENDED, 0, config->folder ? folder : 0, &startup, &info);
        if (ok) {
            AssignProcessToJobObject(job, info.hProcess);
            ResumeThread(info.hThread);
            CloseHandle(info.hThread);
        }
    }
    if (write) CloseHandle(write);
    if (!ok) {
        if (read) CloseHandle(read);
        if (job) CloseHandle(job);
    }
    yfree(command);
    yfree(wide);
    *out = (SYSTEM_PROCESS){info.hProcess, job, read};
    return ok;
}

E_PLATFORM_ERROR_CODE platform_process_leave(const char* const* arguments, const char* folder) {
    char* command = yallocate(WIDE_MAX, MEMORY_TAG_STRING);
    wchar_t* wide = yallocate(WIDE_MAX * sizeof(wchar_t), MEMORY_TAG_STRING);
    wchar_t wide_folder[VFS_PATH_MAX + 64];
    u64 length = 0;
    for (u32 i = 0; arguments[i]; ++i) length = argument_write(arguments[i], command, length, WIDE_MAX);
    b8 ok = length < WIDE_MAX;
    if (ok) command[length] = 0;
    ok = ok && to_wide(command, wide, WIDE_MAX) && (!folder || to_wide(folder, wide_folder, VFS_PATH_MAX + 64));
    STARTUPINFOW startup = {.cb = sizeof(startup)};
    PROCESS_INFORMATION info = {0};
    ok = ok && CreateProcessW(0, wide, 0, 0, FALSE, DETACHED_PROCESS | CREATE_NEW_PROCESS_GROUP, 0, folder ? wide_folder : 0, &startup, &info);
    if (ok) {
        CloseHandle(info.hThread);
        CloseHandle(info.hProcess);
    }
    yfree(command);
    yfree(wide);
    return ok ? PLATFORM_ERROR_SUCCESS : PLATFORM_ERROR_UNKNOWN;
}

E_PLATFORM_ERROR_CODE platform_file_show(const char* path) {
    wchar_t wide[VFS_PATH_MAX + 64];
    if (!to_wide(path, wide, VFS_PATH_MAX + 64)) return PLATFORM_ERROR_UNKNOWN;
    for (wchar_t* c = wide; *c; ++c) if (*c == L'/') *c = L'\\';
    if ((INT_PTR)ShellExecuteW(0, 0, wide, 0, 0, SW_SHOWNORMAL) > 32) return PLATFORM_ERROR_SUCCESS;
    // Nothing is chosen for files like this: the system asks.
    return (INT_PTR)ShellExecuteW(0, L"openas", wide, 0, 0, SW_SHOWNORMAL) > 32 ? PLATFORM_ERROR_SUCCESS : PLATFORM_ERROR_UNKNOWN;
}

// What there is now, without waiting.
static u32 system_read(SYSTEM_PROCESS* process, char* out, u32 size) {
    DWORD waiting = 0, read = 0;
    if (!PeekNamedPipe(process->output, 0, 0, 0, &waiting, 0) || !waiting) return 0;
    if (waiting > size) waiting = size;
    return ReadFile(process->output, out, waiting, &read, 0) ? read : 0;
}

static b8 system_has_ended(SYSTEM_PROCESS* process, i32* out_code) {
    if (WaitForSingleObject(process->process, 0) != WAIT_OBJECT_0) return false;
    DWORD code = 1;
    GetExitCodeProcess(process->process, &code);
    *out_code = (i32)code;
    return true;
}

static void system_close(SYSTEM_PROCESS* process, b8 is_running) {
    if (is_running) TerminateJobObject(process->job, 1);
    CloseHandle(process->job);
    CloseHandle(process->process);
    CloseHandle(process->output);
}

static BOOL CALLBACK window_close(HWND window, LPARAM process) {
    DWORD owner = 0;
    GetWindowThreadProcessId(window, &owner);
    if (owner == (DWORD)process && IsWindowVisible(window)) PostMessageW(window, WM_CLOSE, 0, 0);
    return TRUE;
}

static void system_quit_ask(SYSTEM_PROCESS* process) {
    EnumWindows(window_close, (LPARAM)GetProcessId(process->process));
}

// Its window gets a message, which needs nothing here.
void platform_process_quit_listen(void) {}
b8 platform_process_quit_was_asked(void) { return false; }

static const char* crash_name(i32 code) {
    switch ((u32)code) {
        case 0xC0000005u: return "it used memory that isn't its own (access violation)";
        case 0xC00000FDu: return "it called itself too often, or needs more stack (stack overflow)";
        case 0xC0000094u: return "it divided by zero";
        case 0xC000001Du: return "a check in its code failed (illegal instruction)";
        case 0xC0000374u: return "it broke its memory (heap corruption)";
        case 0xC0000409u: return "it stopped itself after an error";
        case 0xC0000135u: return "a library that it needs is missing";
        default: return 0;
    }
}

static b8 system_is_program(const char* path) {
    wchar_t wide[VFS_PATH_MAX + 64];
    const DWORD attributes = to_wide(path, wide, VFS_PATH_MAX + 64) ? GetFileAttributesW(wide) : INVALID_FILE_ATTRIBUTES;
    return attributes != INVALID_FILE_ATTRIBUTES && !(attributes & FILE_ATTRIBUTE_DIRECTORY);
}
#define LIST_SEPARATOR ';'
#define PROGRAM_ENDING ".exe"
#else
static b8 system_start(const PLATFORM_PROCESS_CONFIG* config, SYSTEM_PROCESS* out) {
    int output[2];
    if (pipe(output) != 0) return false;
    for (u32 i = 0; i < 2; ++i) fcntl(output[i], F_SETFD, FD_CLOEXEC);
    fcntl(output[0], F_SETFL, O_NONBLOCK);
    const pid_t process = fork();
    if (process == 0) {
        // Other threads may have held locks, so only calls that need none.
        setpgid(0, 0);
#ifdef __linux__
        prctl(PR_SET_PDEATHSIG, SIGTERM);  // if this program crashes, nobody else would end it
#endif
        const int nothing = open("/dev/null", O_RDONLY);
        if (nothing >= 0) dup2(nothing, STDIN_FILENO);
        dup2(output[1], STDOUT_FILENO);
        dup2(output[1], STDERR_FILENO);
        sigset_t none;
        sigemptyset(&none);
        sigprocmask(SIG_SETMASK, &none, 0);
        if (!config->folder || chdir(config->folder) == 0) execv(config->arguments[0], (char* const*)config->arguments);
        _exit(127);
    }
    close(output[1]);
    if (process < 0) {
        close(output[0]);
        return false;
    }
    setpgid(process, process);  // here too, so that it is done when this returns
    *out = (SYSTEM_PROCESS){process, output[0]};
    return true;
}

E_PLATFORM_ERROR_CODE platform_process_leave(const char* const* arguments, const char* folder) {
    int result[2];  // the second child writes here only if it can't become the program
    if (pipe(result) != 0) return PLATFORM_ERROR_UNKNOWN;
    for (u32 i = 0; i < 2; ++i) fcntl(result[i], F_SETFD, FD_CLOEXEC);
    const pid_t process = fork();
    if (process == 0) {
        // Its own child has no parent when this one ends, so the system takes it, and nobody has to wait for its end.
        setsid();
        const pid_t child = fork();
        if (child != 0) _exit(child < 0);
        const int nothing = open("/dev/null", O_RDWR);
        for (int i = 0; nothing >= 0 && i < 3; ++i) dup2(nothing, i);
        sigset_t none;
        sigemptyset(&none);
        sigprocmask(SIG_SETMASK, &none, 0);
        if (!folder || chdir(folder) == 0) execv(arguments[0], (char* const*)arguments);
        const char failed = 1;
        if (write(result[1], &failed, 1) < 0) {}
        _exit(127);
    }
    close(result[1]);
    int status = 1;
    while (process > 0 && waitpid(process, &status, 0) < 0 && errno == EINTR) {}
    char failed = 0;
    ssize_t count;
    do count = read(result[0], &failed, 1);
    while (count < 0 && errno == EINTR);
    close(result[0]);
    if (process > 0 && status == 0 && count == 0) return PLATFORM_ERROR_SUCCESS;
    PRINT_ERROR("The program '%s' can't be started.", arguments[0]);
    return PLATFORM_ERROR_UNKNOWN;
}

E_PLATFORM_ERROR_CODE platform_file_show(const char* path) {
    char program[VFS_PATH_MAX];
#ifdef __APPLE__
    const char* const name = "open";
#else
    const char* const name = "xdg-open";
#endif
    if (!platform_process_find(name, program)) {
        PRINT_ERROR("There is no program '%s', which opens files with what the user chose for them.", name);
        return PLATFORM_ERROR_UNSUPPORTED;
    }
    return platform_process_leave((const char* const[]){program, path, 0}, 0);
}

static u32 system_read(SYSTEM_PROCESS* process, char* out, u32 size) {
    const ssize_t count = read(process->output, out, size);
    return count > 0 ? (u32)count : 0;
}

static b8 system_has_ended(SYSTEM_PROCESS* process, i32* out_code) {
    int status = 0;
    pid_t ended;
    do ended = waitpid(process->process, &status, WNOHANG);
    while (ended < 0 && errno == EINTR);
    if (ended == 0) return false;
    *out_code = ended < 0 ? 1 : WIFSIGNALED(status) ? -WTERMSIG(status) : WEXITSTATUS(status);
    return true;
}

static void system_close(SYSTEM_PROCESS* process, b8 is_running) {
    if (is_running) {
        kill(-process->process, SIGKILL);
        while (waitpid(process->process, 0, 0) < 0 && errno == EINTR) {}
    }
    close(process->output);
}

static void system_quit_ask(SYSTEM_PROCESS* process) {
    kill(process->process, SIGTERM);
}

static volatile sig_atomic_t quit_was_asked = 0;

static void on_quit_signal(int number) {
    (void)number;
    quit_was_asked = 1;
}

void platform_process_quit_listen(void) {
    struct sigaction action = {.sa_handler = on_quit_signal, .sa_flags = SA_RESTART};
    sigemptyset(&action.sa_mask);
    sigaction(SIGTERM, &action, 0);
}

b8 platform_process_quit_was_asked(void) {
    if (!quit_was_asked) return false;
    quit_was_asked = 0;
    return true;
}

static const char* crash_name(i32 code) {
    switch (-code) {
        case SIGSEGV: return "it used memory that isn't its own (SIGSEGV)";
        case SIGBUS: return "it used memory that isn't there (SIGBUS)";
        case SIGFPE: return "it divided by zero (SIGFPE)";
        case SIGILL: return "a check in its code failed (SIGILL)";
        case SIGTRAP: return "a check in its code failed (SIGTRAP)";
        case SIGABRT: return "it stopped itself after an error (SIGABRT)";
        default: return 0;
    }
}

static b8 system_is_program(const char* path) {
    struct stat info;
    return stat(path, &info) == 0 && S_ISREG(info.st_mode) && access(path, X_OK) == 0;
}
#define LIST_SEPARATOR ':'
#define PROGRAM_ENDING ""
#endif
//END The system's functions

static PROCESS* find(u32 id) {
    for (u32 i = 0; i < PROCESSES_MAX && id; ++i) {
        if (processes[i].id == id) return &processes[i];
    }
    return 0;
}

E_PLATFORM_ERROR_CODE platform_process_start(const PLATFORM_PROCESS_CONFIG* config, u32* out_process) {
    *out_process = 0;
    u32 index = 0;
    while (index < PROCESSES_MAX && processes[index].id) ++index;
    if (index == PROCESSES_MAX) return PLATFORM_ERROR_LIMIT_REACHED;
    PROCESS* process = &processes[index];
    process->config = *config;
    process->length = 0;
    if (!system_start(config, &process->system)) {
        PRINT_ERROR("The program '%s' can't be started.", config->arguments[0]);
        return PLATFORM_ERROR_UNKNOWN;
    }
    process->config.arguments = 0;  // the caller's
    process->config.folder = 0;
    process->id = ++last_id ? last_id : ++last_id;
    *out_process = process->id;
    return PLATFORM_ERROR_SUCCESS;
}

void platform_process_stop(u32 id) {
    PROCESS* process = find(id);
    if (!process) return;
    process->id = 0;
    system_close(&process->system, true);
}

void platform_process_quit_ask(u32 id) {
    PROCESS* process = find(id);
    if (process) system_quit_ask(&process->system);
}

void platform_process_end_text(i32 code, char* out_text, u64 size) {
    const char* crash = code < 0 ? crash_name(code) : 0;
    if (crash) snprintf(out_text, size, "It crashed: %s.", crash);
#ifndef _WIN32
    else if (code == -SIGKILL) snprintf(out_text, size, "It was killed (SIGKILL), by somebody or because the memory ran out.");
    else if (code < 0) snprintf(out_text, size, "It was ended from outside (signal %i).", -code);
#else
    else if (code < 0) snprintf(out_text, size, "It crashed (0x%08X).", (u32)code);
#endif
    else snprintf(out_text, size, "It ended with code %i.", code);
}

static void line_end(PROCESS* process) {
    if (process->length && process->line[process->length - 1] == '\r') --process->length;
    process->line[process->length] = 0;
    process->length = 0;
    if (process->config.on_line) process->config.on_line(process->line, process->config.user);
}

// False if the functions that were called stopped it.
static b8 output_read(PROCESS* process) {
    const u32 id = process->id;
    char bytes[4096];
    // Not without an end, so that a program that prints all the time doesn't stop this one.
    for (u32 round = 0; round < 64; ++round) {
        const u32 count = system_read(&process->system, bytes, sizeof(bytes));
        if (!count) break;
        for (u32 i = 0; i < count; ++i) {
            if (bytes[i] != '\n') process->line[process->length++] = bytes[i];
            if (bytes[i] == '\n' || process->length == LINE_MAX_BYTES - 1) line_end(process);
            if (process->id != id) return false;
        }
    }
    return true;
}

void platform_process_update(void) {
    for (u32 i = 0; i < PROCESSES_MAX; ++i) {
        PROCESS* process = &processes[i];
        if (!process->id) continue;
        const u32 id = process->id;
        i32 code = 0;
        // Asked first: what it printed before its end is there by then.
        const b8 has_ended = system_has_ended(&process->system, &code);
        const b8 is_there = output_read(process);
        if (has_ended && is_there && process->length) line_end(process);
        if (!has_ended || process->id != id) continue;
        const PLATFORM_PROCESS_CONFIG config = process->config;
        process->id = 0;
        system_close(&process->system, false);
        if (config.on_end) config.on_end(code, config.user);
    }
}

void platform_process_stop_all(void) {
    for (u32 i = 0; i < PROCESSES_MAX; ++i) platform_process_stop(processes[i].id);
}

b8 platform_process_find(const char* name, char* out_path) {
    out_path[0] = 0;
    if (!name || !name[0]) return false;
    if (strchr(name, '/') || strchr(name, '\\')) {
        if (!system_is_program(name) || strlen(name) >= VFS_PATH_MAX) return false;
        snprintf(out_path, VFS_PATH_MAX, "%s", name);
        return true;
    }
    for (const char* folder = getenv("PATH"); folder && *folder;) {
        const char* end = strchr(folder, LIST_SEPARATOR);
        const int length = (int)(end ? end - folder : (long long)strlen(folder));
        const int written = snprintf(out_path, VFS_PATH_MAX, "%.*s/%s" PROGRAM_ENDING, length, folder, name);
        if (length && written > 0 && written < VFS_PATH_MAX && system_is_program(out_path)) return true;
        folder = end ? end + 1 : 0;
    }
    out_path[0] = 0;
    return false;
}
#endif
