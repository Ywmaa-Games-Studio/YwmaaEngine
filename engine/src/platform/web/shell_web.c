/* SHELL WEB.c
 * The browser's file dialogs (platform_shell.h), and the files that were chosen there (io/picked.h).
 *
 * Opening is an <input type="file">, which every browser has. Saving and folders use the File System Access API. Without it,
 * a save is a download, and a folder can only be read.
 *
 * All of it lives on the page's main thread. Other threads ask there, and may wait; the main one never does.
**/
#define _GNU_SOURCE  // fopencookie
#include "platform/platform_shell.h"

#if defined(YPLATFORM_WEB)

#include "core/logger.h"
#include "io/picked.h"

#include <emscripten.h>
#include <emscripten/proxying.h>
#include <emscripten/threading.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define LIST_ENTRIES_MAX 10000    // what is read of a folder before the program gets it. The rest is read when it is asked for
#define LIST_MILLISECONDS_MAX 3000
#define WRITE_BUFFER_SIZE (256 * 1024)
#define WRITE_WAITING_MAX (64 * 1024 * 1024)  // other threads than the main one wait when the disk is that far behind

#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Woverlength-strings"
//START The page's side
// An entry is a file or folder: `file` to read it, `bytes` if it is in memory, `handle` to write it. `pending` ends when a
// handle that is being made is there. A node is what is told about it: { parent, entry, name, size, modified, flags }.
EM_JS(void, web_files_init, (double loaded_max, int entries_max, int milliseconds_max), {
    if (Module["ywFiles"]) return;
    const files = Module["ywFiles"] = { entries: [null], answers: [], taken: null, lists: {}, saves: [null], results: [], dialog: null, waiting: 0 };
    const FOLDER = 1;
    const LISTED = 2;
    const WRITABLE = 4;
    files.add = (entry) => files.entries.push(entry) - 1;
    files.file_node = (parent, file, handle, flags) => ({
        parent: parent, entry: files.add({ file: file, handle: handle, bytes: null, pending: null }), name: file.name,
        size: file.size, modified: Math.floor(file.lastModified / 1000), flags: flags
    });
    files.folder_node = (parent, name, handle, flags) => ({
        parent: parent, entry: files.add({ file: null, handle: handle, bytes: null, pending: null }), name: name, size: 0, modified: 0, flags: FOLDER | flags
    });
    // Tells whoever sleeps on this address.
    files.wake = (address, value) => {
        Atomics.store(HEAP32, address >> 2, value);
        Atomics.notify(HEAP32, address >> 2);
    };

    // Adds what is in a folder, without its folders' content.
    files.list = async (nodes, index, handle) => {
        const found = [];
        for await (const item of handle.values()) {
            found.push(item.kind === "directory" ? item : item.getFile().then((file) => ({ file: file, handle: item }), () => null));
        }
        for (const waiting of found) {
            const item = await waiting;
            if (!item) continue;  // it went away meanwhile, or can't be read
            nodes.push(item.file ? files.file_node(index, item.file, item.handle, 0) : files.folder_node(index, item.name, item, 0));
        }
        if (index >= 0) nodes[index].flags |= LISTED;
    };
    files.list_all = async (handle, flags) => {
        const nodes = [files.folder_node(-1, handle.name, handle, flags)];
        const start = performance.now();
        for (let i = 0; i < nodes.length; i++) {
            if (i > 0 && (nodes.length >= entries_max || performance.now() - start > milliseconds_max)) break;
            if (nodes[i].flags & FOLDER) await files.list(nodes, i, files.entries[nodes[i].entry].handle);
        }
        return nodes;
    };
    // The same from the files of an <input>, which know where they were.
    files.list_input = (list) => {
        const nodes = [];
        const folders = {};
        const folder_of = (path) => {
            if (folders[path] !== undefined) return folders[path];
            const slash = path.lastIndexOf("/");
            const parent = slash < 0 ? -1 : folder_of(path.slice(0, slash));
            nodes.push(files.folder_node(parent, path.slice(slash + 1), null, LISTED));
            return folders[path] = nodes.length - 1;
        };
        for (const file of list) {
            const path = file.webkitRelativePath;
            nodes.push(files.file_node(folder_of(path.slice(0, path.lastIndexOf("/"))), file, null, 0));
        }
        return nodes;
    };
    files.load = async (list) => {
        let left = loaded_max;
        const nodes = [];
        for (const file of list) {
            const node = files.file_node(-1, file, null, 0);
            nodes.push(node);
            if (file.size > left) continue;
            left -= file.size;
            try {
                files.entries[node.entry].bytes = new Uint8Array(await file.arrayBuffer());
            } catch (error) {
                console.error("Can't load " + file.name + ": " + error);
                files.entries[node.entry].file = null;  // opening it fails then
            }
        }
        return nodes;
    };

    // Exactly one answer for each dialog. result as in E_PLATFORM_FILE_DIALOG_RESULT.
    files.answer = (dialog, result, nodes) => {
        if (dialog.is_answered) return;
        dialog.is_answered = true;
        if (dialog.forget) dialog.forget();
        if (files.dialog === dialog) files.dialog = null;
        files.answers.push({ request: dialog.request, result: result, nodes: nodes || [] });
    };
    files.answer_later = (dialog, promise) => promise.then((nodes) => files.answer(dialog, 0, nodes), (error) => {
        const is_cancelled = error && error.name === "AbortError";
        if (!is_cancelled) console.error("The file dialog failed: " + error);
        files.answer(dialog, is_cancelled ? 1 : 2);
    });

    files.input_open = (dialog, is_folder, is_multiple, accept) => {
        const input = dialog.input = document.createElement("input");
        input.type = "file";
        input.multiple = is_multiple;
        if (is_folder) input.webkitdirectory = true;
        else if (accept) input.accept = accept;
        input.style.display = "none";
        document.body.appendChild(input);  // some browsers forget it otherwise
        // Browsers that don't tell about cancelling: the page gets no clicks and keys while the dialog is open, so one means
        // that it is gone. If no file comes within a few seconds then, it was cancelled.
        let timer = 0;
        const opened_at = performance.now();
        const on_use = (e) => {
            if (!e.isTrusted || timer || performance.now() - opened_at < 1000) return;
            timer = setTimeout(() => { if (!dialog.is_chosen) files.answer(dialog, 1); }, 3000);
        };
        window.addEventListener("pointerdown", on_use, true);
        window.addEventListener("keydown", on_use, true);
        dialog.forget = () => {
            clearTimeout(timer);
            window.removeEventListener("pointerdown", on_use, true);
            window.removeEventListener("keydown", on_use, true);
            input.remove();
        };
        input.addEventListener("cancel", () => files.answer(dialog, 1));
        input.addEventListener("change", () => {
            dialog.is_chosen = true;
            if (!input.files.length) files.answer(dialog, 1);
            else if (is_folder) files.answer(dialog, 0, files.list_input(input.files));
            else files.answer_later(dialog, files.load(input.files));
        });
        input.click();
    };

    // Leaving the page would lose what isn't saved yet.
    files.on_leave = (e) => e.preventDefault();
    files.save_count = (change) => {
        files.waiting += change;
        if (files.waiting === 1 && change > 0) window.addEventListener("beforeunload", files.on_leave);
        if (files.waiting === 0) window.removeEventListener("beforeunload", files.on_leave);
    };
})

// types: for each filter a line with its name, and one with its endings, such as ".png,.jpg".
// 0: a dialog is open already. Otherwise there will be an answer.
EM_JS(int, web_dialog_open, (unsigned request, int kind, int is_multiple, const char* accept_text, const char* types_text, const char* name_text, int start), {
    const files = Module["ywFiles"];
    if (files.dialog) return 0;
    const dialog = files.dialog = { request: request, is_answered: false, is_chosen: false };
    const FOLDER_KIND = 2;
    const SAVE_KIND = 1;
    if (navigator.userActivation && !navigator.userActivation.isActive) {
        console.error("Browsers only show a file dialog shortly after a click or a key.");
        files.answer(dialog, 2);
        return 1;
    }
    const name = name_text ? UTF8ToString(name_text) : "";
    const options = {};
    const start_handle = start && files.entries[start] ? files.entries[start].handle : null;
    if (start_handle) options.startIn = start_handle;
    if (kind === SAVE_KIND) {
        const download = () => [{ parent: -1, entry: files.add({ file: null, handle: null, bytes: null, pending: null, download: name || "file" }), name: name || "file",
                                  size: 0, modified: 0, flags: 4 }];
        if (!window.showSaveFilePicker) {
            files.answer(dialog, 0, download());
            return 1;
        }
        if (name) options.suggestedName = name;
        const lines = UTF8ToString(types_text).split("\n");
        const types = [];
        // The type has to be one that the browser doesn't know, or it adds that type's own endings.
        for (let i = 0; i + 1 < lines.length; i += 2) types.push({ description: lines[i], accept: { "application/x-ywmaa-file": lines[i + 1].split(",") } });
        const with_types = types.length ? Object.assign({ types: types }, options) : options;
        const ask = async () => {
            let handle;
            try {
                handle = await window.showSaveFilePicker(with_types).catch((error) => {
                    if (!(error instanceof TypeError)) throw error;
                    return window.showSaveFilePicker(name ? { suggestedName: name } : {});  // an ending or name it doesn't like
                });
            } catch (error) {
                if (error.name === "SecurityError") return download();  // such as inside a page of another site
                throw error;
            }
            const file = await handle.getFile();
            return [files.file_node(-1, file, handle, 4)];
        };
        files.answer_later(dialog, ask());
        return 1;
    }
    if (kind === FOLDER_KIND && window.showDirectoryPicker) {
        options.mode = "readwrite";
        files.answer_later(dialog, window.showDirectoryPicker(options).then((handle) => files.list_all(handle, 4)));
        return 1;
    }
    files.input_open(dialog, kind === FOLDER_KIND, !!is_multiple, UTF8ToString(accept_text));
    return 1;
})

EM_JS(int, web_has_folders, (void), {
    return window.showDirectoryPicker || "webkitdirectory" in HTMLInputElement.prototype ? 1 : 0;
})

// The next answer becomes the one that web_node_* read. -1: there is none, otherwise how many nodes it has.
EM_JS(int, web_answer_take, (unsigned* out_request, int* out_result), {
    const files = Module["ywFiles"];
    const answer = files.answers.shift();
    files.taken = answer ? answer.nodes : null;
    if (!answer) return -1;
    HEAPU32[out_request >> 2] = answer.request;
    HEAP32[out_result >> 2] = answer.result;
    return answer.nodes.length;
})

EM_JS(int, web_node_name_length, (int index), {
    return lengthBytesUTF8(Module["ywFiles"].taken[index].name);
})

EM_JS(void, web_node_get, (int index, char* out_name, int name_size, int* out_numbers, double* out_doubles), {
    const node = Module["ywFiles"].taken[index];
    stringToUTF8(node.name, out_name, name_size);
    HEAP32[out_numbers >> 2] = node.parent;
    HEAP32[(out_numbers >> 2) + 1] = node.entry;
    HEAP32[(out_numbers >> 2) + 2] = node.flags;
    HEAPF64[out_doubles >> 3] = node.size;
    HEAPF64[(out_doubles >> 3) + 1] = node.modified;
})

EM_JS(void, web_entry_release, (int entry), {
    const files = Module["ywFiles"];
    if (files) files.entries[entry] = null;  // a save that isn't done keeps what it needs
})

// done becomes 1 when web_list_take can be used, or -1.
EM_JS(void, web_list_start, (int entry, int* done), {
    const files = Module["ywFiles"];
    const run = async () => {
        const folder = files.entries[entry];
        if (folder.pending) await folder.pending;
        const nodes = [];
        await files.list(nodes, -1, folder.handle);
        files.lists[entry] = nodes;
    };
    run().then(() => files.wake(done, 1), (error) => {
        console.error("Can't read a folder: " + error);
        files.wake(done, -1);
    });
})

EM_JS(int, web_list_take, (int entry), {
    const files = Module["ywFiles"];
    files.taken = files.lists[entry];
    delete files.lists[entry];
    return files.taken.length;
})

// Its size, or -1. is_loaded: it is in memory.
EM_JS(double, web_file_size, (int entry, int* out_loaded), {
    const its = Module["ywFiles"].entries[entry];
    HEAP32[out_loaded >> 2] = its && its.bytes ? 1 : 0;
    return !its ? -1 : its.bytes ? its.bytes.length : its.file ? its.file.size : -1;
})

EM_JS(int, web_read_loaded, (int entry, double at, unsigned char* out, int size), {
    const its = Module["ywFiles"].entries[entry];
    if (!its || !its.bytes) return -1;
    const part = its.bytes.subarray(at, at + size);
    HEAPU8.set(part, out);
    return part.length;
})

// done becomes the number of bytes + 1, or -1.
EM_JS(void, web_read_start, (int entry, double at, unsigned char* out, int size, int* done), {
    const files = Module["ywFiles"];
    const its = files.entries[entry];
    if (!its || !its.file) {
        files.wake(done, -1);
        return;
    }
    its.file.slice(at, at + size).arrayBuffer().then((buffer) => {
        HEAPU8.set(new Uint8Array(buffer), out);
        files.wake(done, buffer.byteLength + 1);
    }, (error) => {
        console.error("Can't read " + its.file.name + ": " + error);
        files.wake(done, -1);
    });
})

EM_JS(int, web_create, (int parent, const char* name_text, int is_folder), {
    const files = Module["ywFiles"];
    const folder = files.entries[parent];
    if (!folder) return 0;
    const name = UTF8ToString(name_text);
    const entry = { file: null, handle: null, bytes: null, pending: null };
    const make = async () => {
        if (folder.pending) await folder.pending;
        entry.handle = await (is_folder ? folder.handle.getDirectoryHandle(name, { create: true }) : folder.handle.getFileHandle(name, { create: true }));
        if (!is_folder) entry.file = await entry.handle.getFile();
    };
    entry.pending = make();
    entry.pending.catch((error) => console.error("Can't make " + name + ": " + error));
    entry.parent = folder;
    return files.add(entry);
})

EM_JS(int, web_remove, (int entry), {
    const files = Module["ywFiles"];
    const its = files.entries[entry];
    if (!its || (!its.handle && !its.pending)) return 0;
    const run = async () => {
        if (its.pending) await its.pending;
        // Browsers without remove() want the folder, which is known only for what the program made.
        if (its.handle.remove) await its.handle.remove();
        else await its.parent.handle.removeEntry(its.handle.name);
    };
    run().catch((error) => console.error("Can't remove a file: " + error));
    files.entries[entry] = null;
    return 1;
})

EM_JS(int, web_save_start, (int entry, unsigned node), {
    const files = Module["ywFiles"];
    const its = files.entries[entry];
    if (!its) return 0;
    const save = { entry: its, node: node, size: 0, waiting: 0, error: null, sleepers: [], parts: [], stream: null, last: Promise.resolve() };
    if (its.download === undefined) {
        const start = async () => {
            if (its.pending) await its.pending;
            save.stream = await its.handle.createWritable();
        };
        save.last = start().catch((error) => { save.error = error; });
    }
    files.save_count(1);
    return files.saves.push(save) - 1;
})

// done (may be 0) becomes 1 when the disk has caught up, -1 if it failed. 0: it has failed.
EM_JS(int, web_save_write, (int id, const unsigned char* data, unsigned size, int* done, double waiting_max), {
    const files = Module["ywFiles"];
    const save = files.saves[id];
    if (!save.error) {
        try {
            const bytes = HEAPU8.slice(data, data + size);
            save.size += size;
            if (save.entry.download !== undefined) {
                save.parts.push(new Blob([bytes]));  // the browser may keep it on the disk
            } else {
                save.waiting += size;
                save.last = save.last.then(async () => {
                    try {
                        if (!save.error) await save.stream.write(bytes);
                    } catch (error) {
                        save.error = error;
                    }
                    save.waiting -= size;
                    if (save.waiting > waiting_max && !save.error) return;
                    for (const sleeper of save.sleepers) files.wake(sleeper, save.error ? -1 : 1);
                    save.sleepers = [];
                });
            }
        } catch (error) {
            save.error = error;
        }
    }
    if (done) {
        if (save.error || save.waiting <= waiting_max) files.wake(done, save.error ? -1 : 1);
        else save.sleepers.push(done);
    }
    return save.error ? 0 : 1;
})

EM_JS(void, web_save_end, (int id), {
    const files = Module["ywFiles"];
    const save = files.saves[id];
    const DONE = 0;
    const HANDED_OVER = 1;
    const FAILED = 2;
    const run = async () => {
        await save.last;
        if (save.error) throw save.error;
        if (save.entry.download === undefined) {
            await save.stream.close();
            save.entry.bytes = null;
            save.entry.file = await save.entry.handle.getFile();
            return DONE;
        }
        const link = document.createElement("a");
        const content = new Blob(save.parts);
        link.href = URL.createObjectURL(content);
        link.download = save.entry.download;
        document.body.appendChild(link);
        link.click();
        link.remove();
        setTimeout(() => URL.revokeObjectURL(link.href), 60000);
        save.entry.file = content;
        return HANDED_OVER;
    };
    const finish = (result) => {
        files.saves[id] = null;
        files.save_count(-1);
        files.results.push({ node: save.node, result: result, size: save.size });
    };
    run().then(finish, (error) => {
        console.error("Can't save a file: " + error);
        if (save.stream) save.stream.abort().catch(() => {});
        finish(FAILED);
    });
})

EM_JS(int, web_save_take, (unsigned* out_node, int* out_result, double* out_size), {
    const result = Module["ywFiles"].results.shift();
    if (!result) return 0;
    HEAPU32[out_node >> 2] = result.node;
    HEAP32[out_result >> 2] = result.result;
    HEAPF64[out_size >> 3] = result.size;
    return 1;
})
//END The page's side
#pragma clang diagnostic pop

//START Asking the main thread
static void on_main(void (*function)(void*), void* call) {
    if (emscripten_is_main_browser_thread()) function(call);
    else emscripten_proxy_sync(emscripten_proxy_get_system_queue(), emscripten_main_runtime_thread_id(), function, call);
}

static int wait_for(int* done) {
    while (__atomic_load_n(done, __ATOMIC_ACQUIRE) == 0) emscripten_futex_wait(done, 0, 1000.0);
    return *done;
}
//END Asking the main thread

//START What was chosen
// Adds the nodes of web_answer_take or web_list_take. out_roots gets those without a parent, if it isn't 0.
static void nodes_add(u32 parent, u32 count, u32* out_roots, u32* out_root_count) {
    u32* nodes = malloc(sizeof(u32) * (count + 1));
    char* name = 0;
    int name_size = 0;
    for (u32 i = 0; nodes && i < count; ++i) {
        const int length = web_node_name_length((int)i) + 1;
        if (length > name_size) {
            free(name);
            name = malloc((size_t)length);
            name_size = name ? length : 0;
        }
        if (!name) break;
        int numbers[3];
        double doubles[2];
        web_node_get((int)i, name, name_size, numbers, doubles);
        const PICKED_ITEM item = {.name = name, .reference = (u64)numbers[1], .size = (u64)doubles[0], .modified = (i64)doubles[1],
                                  .is_folder = (numbers[2] & 1) != 0, .is_listed = (numbers[2] & 2) != 0, .is_writable = (numbers[2] & 4) != 0};
        nodes[i] = picked_add(numbers[0] < 0 ? parent : nodes[numbers[0]], &item);
        if (numbers[0] < 0 && out_roots) out_roots[(*out_root_count)++] = nodes[i];
    }
    free(name);
    free(nodes);
}

typedef struct LIST_CALL {
    int entry;
    u32 node;
    int done;
} LIST_CALL;

static void list_start(void* data) {
    LIST_CALL* call = data;
    web_list_start(call->entry, &call->done);
}

static void list_end(void* data) {
    const LIST_CALL* call = data;
    nodes_add(call->node, (u32)web_list_take(call->entry), 0, 0);
}

static b8 files_list(u32 node, u64 reference) {
    if (emscripten_is_main_browser_thread()) {
        PRINT_ERROR("This folder is too big to be known already. On web, only other threads than the main one can read it now.");
        return false;
    }
    LIST_CALL call = {.entry = (int)reference, .node = node};
    on_main(list_start, &call);
    if (wait_for(&call.done) < 0) return false;
    on_main(list_end, &call);
    return true;
}

typedef struct CREATE_CALL {
    int parent;
    const char* name;
    b8 is_folder;
    int entry;
} CREATE_CALL;

static void create_run(void* data) {
    CREATE_CALL* call = data;
    call->entry = web_create(call->parent, call->name, call->is_folder);
}

static b8 files_create(u64 parent, const char* name, b8 is_folder, u64* out_reference) {
    CREATE_CALL call = {(int)parent, name, is_folder, 0};
    on_main(create_run, &call);
    *out_reference = (u64)call.entry;
    return call.entry != 0;
}

static void remove_run(void* data) {
    int* entry = data;
    *entry = web_remove(*entry);
}

static b8 files_remove(u64 reference) {
    int entry = (int)reference;
    on_main(remove_run, &entry);
    return entry != 0;
}

static void release_run(void* data) {
    web_entry_release(*(int*)data);
}

static void files_release(u64 reference) {
    int entry = (int)reference;
    on_main(release_run, &entry);
}
//END What was chosen

//START Reading
typedef struct READER {
    int entry;
    int is_loaded;
    i64 at, size;
    // The call that is being made.
    u8* out;
    int wanted, done;
} READER;

static void reader_open_run(void* data) {
    READER* reader = data;
    reader->size = (i64)web_file_size(reader->entry, &reader->is_loaded);
}

static void reader_run(void* data) {
    READER* reader = data;
    if (reader->is_loaded) reader->done = web_read_loaded(reader->entry, (double)reader->at, reader->out, reader->wanted);
    else web_read_start(reader->entry, (double)reader->at, reader->out, reader->wanted, &reader->done);
}

static ssize_t reader_read(void* cookie, char* out, size_t size) {
    READER* reader = cookie;
    if (reader->at >= reader->size) return 0;
    // A handle that came to the main thread from another one.
    if (!reader->is_loaded && emscripten_is_main_browser_thread()) return -1;
    reader->out = (u8*)out;
    reader->wanted = size > 0x40000000 ? 0x40000000 : (int)size;
    reader->done = 0;
    on_main(reader_run, reader);
    const int count = reader->is_loaded ? reader->done : wait_for(&reader->done) - 1;
    if (count < 0) return -1;
    reader->at += count;
    return count;
}

static int reader_seek(void* cookie, off_t* position, int whence) {
    READER* reader = cookie;
    const i64 at = *position + (whence == SEEK_CUR ? reader->at : whence == SEEK_END ? reader->size : 0);
    if (at < 0) return -1;
    reader->at = *position = at;
    return 0;
}

static int reader_close(void* cookie) {
    free(cookie);
    return 0;
}

static void* files_read(u64 reference, const char* path) {
    READER* reader = calloc(1, sizeof(READER));
    if (!reader) return 0;
    reader->entry = (int)reference;
    on_main(reader_open_run, reader);
    FILE* file = 0;
    if (reader->size >= 0 && !reader->is_loaded && emscripten_is_main_browser_thread()) {
        PRINT_ERROR("'%s' isn't in memory (%.1f MiB). On web, only other threads than the main one can open it, or use filesystem_read_async.", path, (f64)reader->size / (1024.0 * 1024.0));
    } else if (reader->size >= 0) {
        file = fopencookie(reader, "rb", (cookie_io_functions_t){reader_read, 0, reader_seek, reader_close});
    }
    if (!file) free(reader);
    return file;
}
//END Reading

//START Saving
typedef struct WRITER {
    int entry, save;
    u32 node;
    i64 size;
    u32 buffered;
    // The call that is being made.
    const u8* data;
    u32 data_size;
    int is_taken, done;
    u8 buffer[WRITE_BUFFER_SIZE];  // many small writes become one
} WRITER;

static void writer_open_run(void* data) {
    WRITER* writer = data;
    writer->save = web_save_start(writer->entry, writer->node);
}

static void writer_run(void* data) {
    WRITER* writer = data;
    writer->is_taken = web_save_write(writer->save, writer->data, writer->data_size, emscripten_is_main_browser_thread() && writer->done ? 0 : &writer->done, WRITE_WAITING_MAX);
}

static b8 writer_send(WRITER* writer, const u8* data, u32 size) {
    if (!size) return true;
    writer->data = data;
    writer->data_size = size;
    const b8 is_main = emscripten_is_main_browser_thread();
    writer->done = is_main;  // nobody waits for it there
    on_main(writer_run, writer);
    return is_main ? writer->is_taken : wait_for(&writer->done) > 0;
}

static ssize_t writer_write(void* cookie, const char* data, size_t size) {
    WRITER* writer = cookie;
    if (writer->buffered + size > WRITE_BUFFER_SIZE) {
        const b8 is_sent = writer_send(writer, writer->buffer, writer->buffered);
        writer->buffered = 0;
        if (!is_sent) return 0;
    }
    if (size >= WRITE_BUFFER_SIZE) {
        if (!writer_send(writer, (const u8*)data, (u32)size)) return 0;
    } else {
        memcpy(writer->buffer + writer->buffered, data, size);
        writer->buffered += (u32)size;
    }
    writer->size += (i64)size;
    return (ssize_t)size;
}

// Only for asking where it is: what is written can't be changed.
static int writer_seek(void* cookie, off_t* position, int whence) {
    const WRITER* writer = cookie;
    const i64 at = *position + (whence == SEEK_SET ? 0 : writer->size);
    if (at != writer->size) return -1;
    *position = at;
    return 0;
}

static void writer_close_run(void* data) {
    web_save_end(((WRITER*)data)->save);
}

static int writer_close(void* cookie) {
    WRITER* writer = cookie;
    const b8 is_sent = writer_send(writer, writer->buffer, writer->buffered);
    on_main(writer_close_run, writer);
    free(writer);
    return is_sent ? 0 : -1;
}

static void* files_write(u32 node, u64 reference, const char* path) {
    WRITER* writer = calloc(1, sizeof(WRITER));
    if (!writer) return 0;
    writer->entry = (int)reference;
    writer->node = node;
    on_main(writer_open_run, writer);
    if (!writer->save) {
        free(writer);
        return 0;
    }
    return fopencookie(writer, "wb", (cookie_io_functions_t){0, writer_write, writer_seek, writer_close});
}
//END Saving

static const PICKED_BACKEND files_backend = {files_read, files_write, files_create, files_remove, files_list, files_release};

//START Dialogs
// What an <input> and the pickers take of the filters. Those that aren't only endings, such as "report*.txt", are left out:
// the user sees too much then, not too little.
typedef struct FILTER_TEXTS {
    char* accept;  // ".png,.jpg", for all filters
    char* types;   // for each a line with its name and one with its endings
} FILTER_TEXTS;

static b8 ending_is_valid(const char* pattern, u32 length) {
    if (length < 3 || length > 17 || pattern[0] != '*' || pattern[1] != '.') return false;
    for (u32 i = 1; i < length; ++i) {
        const char c = pattern[i];
        if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '.' || c == '-' || c == '_')) return false;
    }
    return pattern[length - 1] != '.';
}

static b8 filter_texts_make(const PLATFORM_FILE_DIALOG_CONFIG* config, FILTER_TEXTS* out) {
    u64 size = 1;
    for (u32 i = 0; i < config->filter_count; ++i) {
        size += 2 + (config->filters[i].name ? strlen(config->filters[i].name) : 0) + (config->filters[i].patterns ? strlen(config->filters[i].patterns) : 0);
    }
    out->accept = calloc(1, size);
    out->types = calloc(1, size);
    if (!out->accept || !out->types) return false;
    char *accept = out->accept, *types = out->types;
    b8 accepts_all = false;
    for (u32 i = 0; i < config->filter_count; ++i) {
        const PLATFORM_FILE_FILTER* filter = &config->filters[i];
        if (!filter->patterns || strcmp(filter->patterns, "*") == 0) continue;  // browsers offer all files by themselves
        char *accept_start = accept, *types_start = types;
        for (const char* c = filter->name ? filter->name : ""; *c; ++c) *types++ = *c == '\n' ? ' ' : *c;
        *types++ = '\n';
        b8 is_valid = true;
        u32 endings = 0;
        for (const char* pattern = filter->patterns; *pattern && is_valid;) {
            const u32 length = (u32)strcspn(pattern, ";");
            if (length) {
                is_valid = ending_is_valid(pattern, length);
                if (is_valid) {
                    if (accept != out->accept) *accept++ = ',';
                    if (endings++) *types++ = ',';
                    memcpy(accept, pattern + 1, length - 1);
                    memcpy(types, pattern + 1, length - 1);
                    accept += length - 1;
                    types += length - 1;
                }
            }
            pattern += length + (pattern[length] == ';');
        }
        *types++ = '\n';
        if (!is_valid || !endings) {
            accepts_all = true;
            accept = accept_start;
            types = types_start;
        }
    }
    *accept = *types = 0;
    if (accepts_all) out->accept[0] = 0;
    return true;
}

static E_PLATFORM_SHELL_SUPPORT shell_support_get(E_PLATFORM_SHELL_FEATURE feature) {
    return feature == PLATFORM_SHELL_FILE_DIALOG ? PLATFORM_SHELL_SUPPORTED : PLATFORM_SHELL_UNSUPPORTED;
}

static b8 shell_dialog_has(E_PLATFORM_FILE_DIALOG kind) {
    return kind != PLATFORM_FILE_DIALOG_FOLDER || web_has_folders();
}

static b8 is_started;

static b8 shell_dialog_open(u32 request, const PLATFORM_FILE_DIALOG_CONFIG* config) {
    if (!shell_dialog_has(config->kind)) return false;
    if (!is_started) {
        web_files_init((double)FILESYSTEM_PICKED_LOADED_MAX, LIST_ENTRIES_MAX, LIST_MILLISECONDS_MAX);
        picked_start(&files_backend);
        is_started = true;
    }
    FILTER_TEXTS texts = {0};
    b8 is_open = filter_texts_make(config, &texts);
    if (is_open) is_open = web_dialog_open(request, config->kind, config->is_multiple, texts.accept, texts.types, config->file_name, (int)picked_reference_get(config->folder));
    free(texts.accept);
    free(texts.types);
    return is_open;
}

// A page can't close the browser's dialog. What is chosen there is ignored then.
static void shell_dialog_cancel(u32 request) {}

static void answer_send(u32 request, E_PLATFORM_FILE_DIALOG_RESULT result, u32 count) {
    if (result != PLATFORM_FILE_DIALOG_CHOSEN || !platform_shell_dialog_is_waited_for(request)) {
        for (u32 i = 0; i < count; ++i) {
            char name[1];
            int numbers[3];
            double doubles[2];
            web_node_get((int)i, name, sizeof(name), numbers, doubles);
            web_entry_release(numbers[1]);
        }
        platform_shell_dialog_answered(request, result, 0, 0);
        return;
    }
    u32* roots = malloc(sizeof(u32) * (count + 1));
    u32 root_count = 0;
    if (roots) nodes_add(0, count, roots, &root_count);
    u32 size = 1;
    for (u32 i = 0; i < root_count; ++i) size += picked_path_get(roots[i], 0, 0) + 1;
    char* paths = malloc(size);
    u32 used = 0;
    for (u32 i = 0; paths && i < root_count; ++i) used += picked_path_get(roots[i], paths + used, size - used) + 1;
    platform_shell_dialog_answered(request, paths ? result : PLATFORM_FILE_DIALOG_FAILED, paths, root_count);
    free(paths);
    free(roots);
}

static void shell_update(void) {
    if (!is_started) return;
    u32 request, node;
    int result;
    double size;
    for (int count = web_answer_take(&request, &result); count >= 0; count = web_answer_take(&request, &result)) answer_send(request, (E_PLATFORM_FILE_DIALOG_RESULT)result, (u32)count);
    while (web_save_take(&node, &result, &size)) picked_save_ended(node, (E_FILE_SAVE_RESULT)result, (u64)size);
}

static void shell_stop(void) {}

static const PLATFORM_SHELL_BACKEND backend = {
    .support_get = shell_support_get, .dialog_open = shell_dialog_open, .dialog_cancel = shell_dialog_cancel,
    .update = shell_update, .stop = shell_stop, .dialog_has = shell_dialog_has,
};

const PLATFORM_SHELL_BACKEND* platform_shell_backend_get(void) {
    return &backend;
}
//END Dialogs

#endif
