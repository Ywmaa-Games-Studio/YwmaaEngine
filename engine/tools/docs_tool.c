// The documentation for scripting (docs/scripting/), for `zig build docs` and the tests. From the engine's folder:
//
//     docs_tool generate docs/scripting            writes docs/scripting/reference/
//     docs_tool check docs/scripting <examples.c>  whether it is as `generate` would write it, whether all links lead somewhere,
//                                                  and whether all examples are code that a test runs
//     docs_tool examples docs/scripting <folder>   writes the files in the guide to <folder>/<page>/, for these tests
//
// The reference comes from two places: the comments in the engine's headers (`pages` below), and what the engine's components were
// registered with. The headers are read line by line, which is enough for how they are written: a comment stands right above
// what it is about, `//START X` and `// ---- X ----` begin a section, and code in comments is four spaces further to the right.
//
// In the guide, a code block with a file's name (```c file=src/my_game.c) is the whole file. The other blocks of C and Zig
// have to be a part of one of these files. Examples in the headers have to be a part of <examples.c>.

#include <core/ymemory.h>
#include <core/yname.h>
#include <data_structures/darray.h>
#include <help_component.h>
#include <help_markdown.h>
#include <io/filesystem.h>
#include <scene/scene_tree.h>

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct PAGE {
    const char* name;
    const char* title;
    const char* summary;
    const char* header;
    const char* without[20];  // what games don't need: names, or their beginnings with a * at the end
} PAGE;

static const PAGE pages[] = {
    {"game", "The game's library", "`GAME_LIB`, what the engine calls, and `GAME`, what it gives you.", "core/game_lib.h", {"game_lib_*", "GAME_LIB_PLACES", "GAME_LIB_LOADED", "PFN_game_lib_create", "Finding and loading it, for programs that run projects"}},
    {"properties", "Properties", "The table that tells the editor and files what is in a component.", "core/yreflect.h", {"YPROPERTY_PLACE", "YPROPERTY_PLAIN", "ystruct_copy", "ystruct_free", "ystruct_is_same", "ystruct_convert*"}},
    {"world", "Entities and components", "Register component types, make and remove entities, and go through them with queries.", "scene/yworld.h", {"COMPONENT_DESC_OF_TYPE", "yworld_create", "yworld_destroy", "yworld_component_detach", "yworld_component_is_detached", "YWORLD_CONFIG"}},
    {"scene-tree", "The running scene", "Parents and children, and the numbers of the engine's components.", "scene/scene_tree.h", {"scene_tree_create", "scene_tree_destroy", "SCENE_TREE_CONFIG"}},
    {"scene-files", "Scene files", "Add scenes to the game while it runs, and what is in a `.y_scene` file.", "scene/scene_file.h", {"scene_file_key_*", "scene_file_unknown_visit", "scene_file_used_visit", "scene_file_moved"}},
    {"physics", "Physics", "What is in an area, what touches what, pushing bodies, and rays.", "scene/scene_physics.h", {"scene_physics_create", "scene_physics_destroy", "scene_physics_update", "scene_physics_step", "SCENE_PHYSICS_CONFIG", "PFN_SCENE_PHYSICS_STEP"}},
    {"sound", "Sound", "Play the sounds of entities, or one that belongs to none.", "scene/scene_audio.h", {"scene_audio_create", "scene_audio_destroy", "scene_audio_update", "SCENE_AUDIO_CONFIG"}},
    {"animation", "Animation", "Play the animations of models, read their events, and change poses.", "scene/scene_animation.h", {"scene_animation_create", "scene_animation_destroy", "scene_animation_update", "SCENE_ANIMATION_CONFIG"}},
    {"clips-in-code", "Clips in code", "Make animations, and copy and change those of models.", "systems/animation_clip.h", {0}},
    {"poses", "Poses", "Read clips and mix them without entities.", "systems/animation_system.h", {"skeleton_destroy"}},
    {"components-in-code", "The engine's components in code", "The structs behind Transform, PointLight and the others.", "scene/builtin_components.h", {0}},
    {"input", "Input", "Keys, mouse, touch, gamepads and headsets.", "input/input.h", {"input_process_*", "input_*_suspend", "input_*_suspended", "input_key_repeat*", "DEFINE_KEY", "input_mouse_lock_update", "INPUT_VENDOR_*", "input_keymap_*", "KEYS_MAX_KEYS", "input_state_*", "INPUT_STATE", "input_system_*", "input_update", "input_frame_begin", "input_needs_frame", "input_tick_set", "For the platform layer: input of windows other than the main one"}},
    {"input-actions", "Input actions", "Names such as \"jump\" in place of keys, which players can change.", "input/input_action.h", {0}},
    {"systems", "Systems", "Code that says what it reads and writes, and runs on several cores.", "core/plugin_schedule.h", {"plugin_schedule_create", "plugin_schedule_destroy", "PLUGIN_SCHEDULE_CONFIG", "plugin_schedule_run_*", "PLUGIN_SCHEDULE_RUN_PARAMS", "plugin_schedule_build", "plugin_schedule_stage_build", "PLUGIN_SCHEDULE_NAME_MAX"}},
    {"parallel-queries", "Queries on several cores", "One query over many entities, shared by all cores.", "scene/yworld_jobs.h", {0}},
    {"math-types", "Vectors and colors", "`Vector3`, `Quaternion`, `Color` and the like.", "math/math_types.h", {"Transform", "Vertex*"}},
    {"math", "Math", "Functions for numbers, vectors, rotations and matrices.", "math/ymath.h", {0}},
    {"names", "Names", "`yname`: texts that are compared often, as numbers.", "core/yname.h", {"yname_system_*"}},
    {"log", "Messages", "Write to the console.", "core/logger.h", {"logging_*", "log_output", "LOG_*"}},
    {"debug-lines", "Lines for finding mistakes", "Draw lines, boxes and arrows in the world for one frame.", "renderer/debug_lines.h", {"debug_lines_*", "DEBUG_LINE_VERTEX", "DEBUG_LINE_BATCH"}},
    {"performance", "Performance", "Show how fast the game runs.", "systems/performance_overlay.h", {"performance_overlay_frame_*", "performance_overlay_game_time_add"}},
    {"running-without-a-window", "Running a game without a window", "For tests and servers.", "core/game_run.h", {0}},
};
#define PAGE_COUNT (sizeof(pages) / sizeof(pages[0]))

typedef struct NAME {
    char text[96];
    u32 page;
} NAME;

typedef struct FILE_TEXT {
    char path[256];  // in docs/scripting
    HELP_WRITER text;
} FILE_TEXT;

typedef struct EXAMPLE {
    char* text;
    char where[256];
    char file[128];  // "": a part of one
} EXAMPLE;

static NAME* names;          // darrays
static FILE_TEXT* files;     // of the reference
static EXAMPLE* header_examples;
static u32 problem_count;

#define PROBLEM(...) (fprintf(stderr, "docs: " __VA_ARGS__), fputc('\n', stderr), ++problem_count)

//START Texts
static b8 starts(const char* text, const char* with) {
    return strncmp(text, with, strlen(with)) == 0;
}

static b8 fits(const char* text, const char* pattern) {
    const char* star = strchr(pattern, '*');
    if (!star) return strcmp(text, pattern) == 0;
    const size_t before = (size_t)(star - pattern), after = strlen(star + 1), length = strlen(text);
    return length >= before + after && strncmp(text, pattern, before) == 0 && strcmp(text + length - after, star + 1) == 0;
}

static b8 is_left_out(const PAGE* page, const char* name) {
    for (u32 i = 0; i < 20 && page->without[i]; ++i) if (fits(name, page->without[i])) return true;
    return false;
}

static char* text_copy(const char* text, u64 length) {
    char* copy = yallocate_aligned(length + 1, 1, MEMORY_TAG_STRING);
    memcpy(copy, text, length);
    copy[length] = 0;
    return copy;
}

static char* file_read(const char* path) {
    u64 size = 0;
    char* bytes = filesystem_read_file(path, &size);
    if (!bytes) return 0;
    char* text = text_copy(bytes, size);
    yfree(bytes);
    return text;
}

static void trim_end(char* text) {
    size_t length = strlen(text);
    while (length && isspace((u8)text[length - 1])) text[--length] = 0;
}

// The next line that has something in it, without the spaces around. False at the end.
static b8 code_line(const char** at, char* out, u64 capacity) {
    while (**at) {
        const char* stop = strchr(*at, '\n');
        const char* next = stop ? stop + 1 : *at + strlen(*at);
        const char* start = *at;
        while (*start == ' ') ++start;
        snprintf(out, capacity, "%.*s", start < next ? (int)(next - start) : 0, start);
        trim_end(out);
        *at = next;
        if (out[0]) return true;
    }
    return false;
}

// Whether the lines of a part are in a file, one after another. A line with "..." stands for others.
static b8 code_has(const char* file, const char* part) {
    char wanted[1024], line[1024];
    for (const char* from = file; *from;) {
        const char *in_file = from, *in_part = part;
        b8 is_first = true, can_skip = false, ok = true;
        while (ok && code_line(&in_part, wanted, sizeof(wanted))) {
            if (strcmp(wanted, "...") == 0) {
                can_skip = true;
                continue;
            }
            do {
                ok = code_line(&in_file, line, sizeof(line));
                if (is_first && ok) from = in_file;
            } while (ok && can_skip && strcmp(line, wanted) != 0);
            ok = ok && strcmp(line, wanted) == 0;
            is_first = can_skip = false;
        }
        if (ok) return true;
        if (is_first) return false;
    }
    return false;
}
//END Texts

//START Comments
// Names of the engine in a comment become code, and lead to their place.
static void word_write(HELP_WRITER* out, u32 page, const char* word, u32 length, const char* own) {
    char name[96], shown[160];
    snprintf(shown, sizeof(shown), "%.*s", (int)length, word);
    u32 end = 0;
    while (end < length && end + 1 < sizeof(name) && (isalnum((u8)word[end]) || word[end] == '_')) ++end;
    snprintf(name, sizeof(name), "%.*s", (int)end, word);
    if (length > 2 && strcmp(shown + strlen(shown) - 2, ".h") == 0) {
        for (u32 i = 0; i < PAGE_COUNT; ++i) {
            const char* slash = strrchr(pages[i].header, '/') + 1;
            if (strcmp(shown, pages[i].header) != 0 && strcmp(shown, slash) != 0) continue;
            if (i == page) help_write(out, "`%s`", shown);
            else help_write(out, "[`%s`](%s.md)", shown, pages[i].name);
            return;
        }
    }
    for (u32 i = 0; i < darray_length(names) && strcmp(name, own) != 0; ++i) {
        if (strcmp(names[i].text, name) != 0) continue;
        char anchor[96];
        help_anchor(name, anchor, sizeof(anchor));
        help_write(out, "[`%s`](%s%s#%s)", shown, names[i].page == page ? "" : pages[names[i].page].name, names[i].page == page ? "" : ".md", anchor);
        return;
    }
    help_write(out, "`%s`", shown);
}

static b8 word_is_code(const char* word, u32 length) {
    b8 has_line = false, has_lower = false, has_upper = false, has_digit = false;
    for (u32 i = 0; i < length; ++i) {
        has_line |= word[i] == '_';
        has_lower |= islower((u8)word[i]) != 0;
        has_upper |= isupper((u8)word[i]) != 0;
        has_digit |= isdigit((u8)word[i]) != 0;
    }
    if (has_line || (length > 2 && memcmp(word + length - 2, ".h", 2) == 0)) return true;
    for (u32 i = 0; i + 1 < length; ++i) if (word[i] == '-' && word[i + 1] == '>') return true;
    if (!has_upper || (has_lower && !has_digit)) return false;
    // GAME and Vector3, but not GPU.
    for (u32 i = 0; i < darray_length(names); ++i) if (strlen(names[i].text) == length && strncmp(names[i].text, word, length) == 0) return true;
    return false;
}

static void inline_write(HELP_WRITER* out, u32 page, const char* text, const char* own) {
    while (*text) {
        if (*text == '`') {
            const char* stop = strchr(text + 1, '`');
            if (stop) {
                word_write(out, page, text + 1, (u32)(stop - text - 1), own);
                text = stop + 1;
                continue;
            }
        }
        if (isalpha((u8)*text) || *text == '_') {
            u32 length = 0;
            while (isalnum((u8)text[length]) || text[length] == '_' || text[length] == '/' || text[length] == '.' || (text[length] == '-' && text[length + 1] == '>') ||
                   (text[length] == '>' && length && text[length - 1] == '-')) ++length;
            while (length && (text[length - 1] == '.' || text[length - 1] == '/')) --length;
            if (word_is_code(text, length)) {
                if (text[length - 1] == '_' && text[length] == '*') ++length;
                if (text[length] == '(') {
                    // What it is called with, if that is short.
                    u32 end = length, depth = 0;
                    do {
                        depth += text[end] == '(';
                        depth -= text[end] == ')';
                        ++end;
                    } while (depth && text[end] && end < length + 60);
                    if (!depth) length = end;
                }
                word_write(out, page, text, length, own);
            } else {
                help_write(out, "%.*s", (int)length, text);
            }
            text += length;
            continue;
        }
        help_write(out, strchr("\\*[]<|", *text) ? "\\%c" : "%c", *text);
        ++text;
    }
}

typedef struct COMMENT {
    char** lines;  // darray, without the marks of comments
    b8 is_plain;   // made of // lines
} COMMENT;

static void comment_clear(COMMENT* comment) {
    if (comment->lines) {
        for (u32 i = 0; i < darray_length(comment->lines); ++i) yfree(comment->lines[i]);
        darray_destroy(comment->lines);
    }
    *comment = (COMMENT){0};
}

static void comment_add(COMMENT* comment, const char* text, u64 length) {
    if (!comment->lines) comment->lines = darray_create(char*);
    char* line = text_copy(text, length);
    trim_end(line);
    darray_push(comment->lines, line);
}

static void comment_write(HELP_WRITER* out, u32 page, const COMMENT* comment, const char* own) {
    if (!comment->lines) return;
    const u32 count = (u32)darray_length(comment->lines);
    HELP_WRITER paragraph = {0};
    b8 is_list = false, has_params = false;
#define PARAGRAPH_END()                                                  \
    do {                                                                 \
        if (paragraph.length) {                                          \
            inline_write(out, page, paragraph.text, own);                \
            help_write(out, "\n");                                       \
            paragraph.length = 0;                                        \
        }                                                                \
    } while (0)
    for (u32 i = 0; i < count; ++i) {
        const char* line = comment->lines[i];
        u32 indent = 0;
        while (line[indent] == ' ') ++indent;
        const char* text = line + indent;
        if (starts(text, "@file") || (text[0] && strspn(text, "-") == strlen(text))) continue;
        if (!text[0]) {
            PARAGRAPH_END();
            is_list = false;
            continue;
        }
        if (indent >= 4 && !paragraph.length && !is_list) {
            // Code, up to the first line that is further to the left.
            HELP_WRITER code = {0};
            u32 last = i;
            for (u32 k = i; k < count; ++k) {
                u32 own_indent = 0;
                while (comment->lines[k][own_indent] == ' ') ++own_indent;
                if (comment->lines[k][own_indent] && own_indent < 4) break;
                if (comment->lines[k][own_indent]) last = k;
            }
            for (; i <= last; ++i) help_write(&code, "%s\n", strlen(comment->lines[i]) > 4 ? comment->lines[i] + 4 : "");
            --i;
            const b8 is_data = text[0] == '!' || text[0] == '[' || strstr(text, "/\n") || !strpbrk(code.text, ";(");
            help_write(out, "\n```%s\n%s```\n\n", is_data ? "ini" : "c", code.text);
            if (!is_data) {
                EXAMPLE example = {.text = code.text};
                snprintf(example.where, sizeof(example.where), "%s", pages[page].header);
                darray_push(header_examples, example);
            } else {
                yfree(code.text);
            }
            continue;
        }
        if (starts(text, "@brief ")) text += 7;
        if (starts(text, "@param ")) {
            PARAGRAPH_END();
            text += 7;
            const size_t length = strcspn(text, " ");
            help_write(out, "%s", has_params ? "" : "\n");
            has_params = true;
            help_write(&paragraph, "- `%.*s`:", (int)length, text);
            text += length;
            // Its name is written already.
            if (paragraph.length) {
                help_write(out, "%s", paragraph.text);
                paragraph.length = 0;
            }
            is_list = true;
            help_write(&paragraph, "%s", text[0] ? text : " ");
            continue;
        }
        if (starts(text, "@returns ") || starts(text, "@return ")) {
            PARAGRAPH_END();
            help_write(out, "\n**Returns:** ");
            text = strchr(text, ' ') + 1;
            is_list = false;
        }
        if (starts(text, "- ")) {
            PARAGRAPH_END();
            if (!is_list) help_write(out, "\n");
            help_write(out, "- ");
            text += 2;
            is_list = true;
        } else if (!paragraph.length && !is_list && out->length > 2 && out->text[out->length - 1] == '\n' && out->text[out->length - 2] != '\n') {
            help_write(out, "\n");
        }
        help_write(&paragraph, "%s%s", paragraph.length && paragraph.text[paragraph.length - 1] != ' ' ? " " : "", text);
    }
    PARAGRAPH_END();
#undef PARAGRAPH_END
    if (paragraph.text) yfree(paragraph.text);
}
//END Comments

//START Headers
typedef struct HEADER {
    u32 page;
    char** lines;  // darray
    u32 at;
    HELP_WRITER* out;  // 0: only the names are collected
    COMMENT comment;
    b8 has_items;
    b8 group_has_comment;  // of what stands right below each other
    b8 is_skipping;        // a section that games don't need
} HEADER;

static const char* line_text(const char* line) {
    while (*line == ' ' || *line == '\t') ++line;
    return line;
}

static void section_begin(HEADER* header, const char* title) {
    comment_clear(&header->comment);
    header->is_skipping = is_left_out(&pages[header->page], title);
    header->has_items = true;
    if (header->out && !header->is_skipping) help_write(header->out, "\n## %s\n", title);
}

// A comment that is about nothing right below it.
static void comment_flush(HEADER* header) {
    if (header->out && !header->is_skipping && header->comment.lines) {
        help_write(header->out, "\n");
        comment_write(header->out, header->page, &header->comment, "");
    }
    comment_clear(&header->comment);
}

static b8 name_is_known(const char* name) {
    for (u32 i = 0; i < darray_length(names); ++i) if (strcmp(names[i].text, name) == 0) return true;
    return false;
}

static void item_add(HEADER* header, const char* name, const char* code) {
    if (!header->is_skipping && !is_left_out(&pages[header->page], name)) {
        if (!header->out) {
            if (!name_is_known(name)) {
                NAME item = {.page = header->page};
                snprintf(item.text, sizeof(item.text), "%s", name);
                darray_push(names, item);
            }
        } else {
            help_write(header->out, "\n### %s\n\n```c\n%s\n```\n", name, code);
            if (header->comment.lines) help_write(header->out, "\n");
            comment_write(header->out, header->page, &header->comment, name);
        }
    }
    comment_clear(&header->comment);
    header->has_items = true;
}

// The comments in a struct as they are read best in code.
static void struct_line_write(HELP_WRITER* code, const char* line, b8* in_comment) {
    const char* text = line_text(line);
    const int indent = (int)(text - line);
    const b8 begins = starts(text, "/**");
    if (!begins && !*in_comment) {
        if (starts(text, "//START ")) help_write(code, "%*s// %s\n", indent, "", text + 8);
        else if (!starts(text, "//END")) help_write(code, "%s\n", line);
        return;
    }
    char rest[1024];
    snprintf(rest, sizeof(rest), "%s", begins ? text + 3 : text[0] == '*' && text[1] != '/' ? text + 1 : text);
    char* end = strstr(rest, "*/");
    *in_comment = !end;
    if (end) *end = 0;
    trim_end(rest);
    char* kept = rest;
    while (*kept == ' ') ++kept;
    if (starts(kept, "@brief ")) kept += 7;
    if (*kept == '@') ++kept;
    if (*kept) help_write(code, "%*s// %s\n", begins ? indent : indent - 1, "", kept);
}

static void name_before(const char* text, const char* stop, char out[96]) {
    while (stop > text && isspace((u8)stop[-1])) --stop;
    const char* start = stop;
    while (start > text && (isalnum((u8)start[-1]) || start[-1] == '_')) --start;
    snprintf(out, 96, "%.*s", (int)(stop - start), start);
}

static void define_read(HEADER* header) {
    const char* line = line_text(header->lines[header->at]) + 8;
    while (*line == ' ') ++line;
    size_t length = 0;
    while (isalnum((u8)line[length]) || line[length] == '_') ++length;
    char name[96], code[1024];
    snprintf(name, sizeof(name), "%.*s", (int)length, line);
    const char* note = strstr(line, "//");
    if (line[length] == '(') {
        const char* end = strchr(line, ')');
        snprintf(code, sizeof(code), "%.*s", end ? (int)(end - line + 1) : (int)strlen(line), line);
    } else {
        snprintf(code, sizeof(code), "#define %.*s", note ? (int)(note - line) : (int)strlen(line), line);
        trim_end(code);
    }
    while (header->lines[header->at][0] && header->lines[header->at][strlen(header->lines[header->at]) - 1] == '\\') ++header->at;
    ++header->at;
    if (!header->comment.lines && note) comment_add(&header->comment, line_text(note + 2), strlen(line_text(note + 2)));
    const b8 is_shown = (header->comment.lines || header->group_has_comment) && line[length];
    header->group_has_comment |= header->comment.lines != 0;
    // The second one, such as in an #else, says what it does without it.
    static char last[96];
    if (is_shown && strcmp(last, name) != 0) item_add(header, name, code);
    else comment_clear(&header->comment);
    snprintf(last, sizeof(last), "%s", name);
}

static void declaration_read(HEADER* header) {
    const char* first = line_text(header->lines[header->at]);
    const b8 is_function = starts(first, "YAPI ") || starts(first, "YINLINE ") || starts(first, "static inline ");
    const b8 is_type = starts(first, "typedef ");
    const b8 has_body = !starts(first, "YAPI ") && is_function;
    HELP_WRITER code = {0};
    i32 depth = 0;
    b8 in_comment = false, is_done = false, is_cut = false, body_began = false;
    while (!is_done && header->at < darray_length(header->lines)) {
        const char* line = header->lines[header->at++];
        const char* text = line_text(line);
        if (is_type && starts(text, "// The rest is for the functions below")) {
            help_write(&code, "%s\n", line);
            is_cut = true;
        }
        // DEFINE_KEY(A, 0x41) is KEY_A.
        if (starts(text, "DEFINE_KEY(")) {
            const size_t length = strcspn(text + 11, ",");
            static u32 in_line;
            const b8 begins = code.text[code.length - 1] == '\n';
            if (begins) in_line = 0;
            help_write(&code, "%sKEY_%.*s,", begins ? "    " : " ", (int)length, text + 11);
            if (++in_line == 8) help_write(&code, "\n");
            continue;
        }
        if (is_type && code.length && code.text[code.length - 1] != '\n') help_write(&code, "\n");
        b8 is_text = in_comment;
        for (const char* c = text; *c; ++c) {
            if (!is_text && c[0] == '/' && c[1] == '/') break;
            if (!is_text && c[0] == '/' && c[1] == '*') is_text = true;
            if (is_text) {
                if (c[0] == '*' && c[1] == '/') {
                    is_text = false;
                    ++c;
                }
                continue;
            }
            if (*c == '{' || *c == '(') ++depth;
            if (*c == '}' || *c == ')') --depth;
            if (*c == '{') body_began = true;
            if (depth == 0 && (*c == ';' || (has_body && *c == '}'))) is_done = true;
        }
        if (is_type) {
            if (!is_cut || is_done) struct_line_write(&code, line, &in_comment);
        } else if (is_function && !(has_body && body_began && code.length && strchr(code.text, '{'))) {
            help_write(&code, "%s\n", code.length ? line : text);
        }
    }
    if (code.text) trim_end(code.text);
    char name[96] = {0};
    if (is_function && code.text) {
        // Without YAPI, and without what it does.
        char* start = code.text;
        if (starts(start, "YAPI ")) start += 5;
        if (starts(start, "YINLINE ")) start += 8;
        if (starts(start, "static inline ")) start += 14;
        char* body = has_body ? strchr(start, '{') : 0;
        if (body) *body = 0;
        trim_end(start);
        const size_t length = strlen(start);
        char* signature = text_copy(start, length + 0);
        char* shown = yallocate_aligned(length + 2, 1, MEMORY_TAG_STRING);
        snprintf(shown, length + 2, "%s%s", signature, body ? ";" : "");
        const char* open = strchr(shown, '(');
        if (open) name_before(shown, open, name);
        if (name[0]) item_add(header, name, shown);
        yfree(signature);
        yfree(shown);
    } else if (is_type && code.text) {
        const char* open = strstr(code.text, "(*");
        const char* brace = strchr(code.text, '{');
        if (open && (!brace || open < brace)) name_before(open + 2, open + 2 + strcspn(open + 2, ")"), name);
        else if (brace) name_before(brace, strrchr(code.text, ';'), name);
        else name_before(code.text, strchr(code.text, ';'), name);
        // Only its name: `typedef struct YWORLD YWORLD;`
        const b8 says_nothing = !brace && !open && !header->comment.lines && starts(code.text, "typedef struct ");
        if (name[0] && !says_nothing) item_add(header, name, code.text);
    }
    comment_clear(&header->comment);
    if (code.text) yfree(code.text);
}

static void header_read(u32 page, HELP_WRITER* out) {
    char path[256];
    snprintf(path, sizeof(path), "engine/src/%s", pages[page].header);
    char* text = file_read(path);
    if (!text) {
        PROBLEM("%s can't be read. The tool has to run in the engine's folder.", path);
        return;
    }
    HEADER header = {.page = page, .out = out, .lines = darray_create(char*)};
    for (char* at = text; at;) {
        char* next = strchr(at, '\n');
        if (next) *next++ = 0;
        trim_end(at);
        darray_push(header.lines, at);
        at = next;
    }
    const u32 count = (u32)darray_length(header.lines);
    while (header.at < count) {
        const char* line = line_text(header.lines[header.at]);
        if (!line[0]) {
            comment_flush(&header);
            header.group_has_comment = false;
            ++header.at;
        } else if (starts(line, "//START ")) {
            comment_flush(&header);
            section_begin(&header, line + 8);
            ++header.at;
        } else if (starts(line, "//END")) {
            comment_flush(&header);
            header.is_skipping = false;
            ++header.at;
        } else if (starts(line, "// ---- ")) {
            char title[128];
            snprintf(title, sizeof(title), "%s", line + 8);
            char* end = strstr(title, " ----");
            if (end) *end = 0;
            comment_flush(&header);
            section_begin(&header, title);
            ++header.at;
        } else if (starts(line, "// -----") && header.at + 2 < count && starts(line_text(header.lines[header.at + 2]), "// -----")) {
            section_begin(&header, line_text(header.lines[header.at + 1]) + 3);
            header.at += 3;
        } else if (starts(line, "//")) {
            comment_add(&header.comment, line[2] == ' ' ? line + 3 : line + 2, strlen(line[2] == ' ' ? line + 3 : line + 2));
            header.comment.is_plain = true;
            ++header.at;
        } else if (starts(line, "/*")) {
            comment_clear(&header.comment);
            for (b8 is_done = false, is_first = true; !is_done && header.at < count; ++header.at, is_first = false) {
                const char* part = line_text(header.lines[header.at]);
                part += is_first ? 2 + (part[2] == '*') : *part == '*' && part[1] != '/' ? 1 : 0;
                if (*part == ' ') ++part;
                const char* end = strstr(part, "*/");
                is_done = end != 0;
                const u64 length = end ? (u64)(end - part) : strlen(part);
                if (length || (!is_first && !is_done)) comment_add(&header.comment, part, length);
            }
        } else if (starts(line, "#ifdef __cplusplus")) {
            while (header.at < count && !starts(line_text(header.lines[header.at]), "#endif")) ++header.at;
            ++header.at;
        } else if (starts(line, "#define ")) {
            define_read(&header);
        } else if (starts(line, "#")) {
            // The first comment of the file can stand above it.
            if (!header.has_items && header.comment.lines && starts(line, "#pragma")) comment_flush(&header);
            ++header.at;
        } else {
            header.group_has_comment |= header.comment.lines != 0;
            declaration_read(&header);
        }
    }
    comment_clear(&header.comment);
    darray_destroy(header.lines);
    yfree(text);
}
//END Headers

//START Reference
static HELP_WRITER* file_add(const char* format, const char* name) {
    FILE_TEXT file = {0};
    snprintf(file.path, sizeof(file.path), format, name);
    darray_push(files, file);
    return &files[darray_length(files) - 1].text;
}

static void first_sentence_write(HELP_WRITER* out, const char* text) {
    const char* end = strstr(text, ". ");
    char part[512];
    snprintf(part, sizeof(part), "%.*s", end ? (int)(end - text + 1) : (int)strlen(text), text);
    help_write_plain(out, part);
}

static void components_write(HELP_WRITER* index) {
    SCENE_TREE* tree = scene_tree_create(0);
    if (!tree) {
        PROBLEM("no scene can be made.");
        return;
    }
    const struct {
        COMPONENT_ID component;
        const char* field;
    } fields[] = {{tree->transform, "transform"}, {tree->name, "name"}, {tree->mesh_instance, "mesh_instance"}, {tree->directional_light, "directional_light"},
                  {tree->point_light, "point_light"}, {tree->camera, "camera"}, {tree->sky, "sky"}, {tree->surroundings, "surroundings"}, {tree->picture_effect, "picture_effect"}, {tree->mesh_materials, "mesh_materials"},
                  {tree->rigid_body, "rigid_body"}, {tree->collider, "collider"}, {tree->trigger_area, "trigger_area"},
                  {tree->character_controller, "character_controller"}, {tree->audio_source, "audio_source"}, {tree->audio_listener, "audio_listener"}, {tree->animator, "animator"},
                  {tree->joint_attachment, "joint_attachment"}, {tree->timeline_player, "timeline_player"},
                  {tree->text, "text"}, {tree->area_switch, "area_switch"}, {tree->script, "script"}};
    for (u32 id = 1; id <= tree->engine_component_count; ++id) {
        const COMPONENT_DESC* desc = yworld_component_desc(tree->world, (COMPONENT_ID)id);
        if (!help_component_is_shown(desc)) continue;
        if (!desc->description) PROBLEM("the component %s has no description.", desc->name);
        const char* field = 0;
        for (u32 i = 0; i < sizeof(fields) / sizeof(fields[0]); ++i) if (fields[i].component == id) field = fields[i].field;
        if (!field) PROBLEM("the component %s isn't in `fields` of docs_tool.c.", desc->name);
        const b8 is_physics = id == tree->rigid_body || id == tree->collider || id == tree->trigger_area || id == tree->area_switch;
        const b8 is_character = id == tree->character_controller;
        const b8 is_sound = id == tree->audio_source || id == tree->audio_listener, is_animation = id == tree->animator || id == tree->joint_attachment || id == tree->timeline_player;
        const b8 is_script = id == tree->script;
        char in_code[512], anchor[96];
        help_anchor(desc->properties ? desc->properties->name : "", anchor, sizeof(anchor));
        if (is_script) {
            snprintf(in_code, sizeof(in_code), "Its number is `game->tree->%s`, and its struct is `SCRIPT_COMP` in `scripting/script_components.h`. How to use it: [YScript](../../yscript.md) and [WebAssembly](../../wasm.md).", field ? field : "");
        } else {
            snprintf(in_code, sizeof(in_code), "Its number is `game->tree->%s`, and its struct is [`%s`](../components-in-code.md#%s). How to use them: [%s](../../%s.md).",
                     field ? field : "", desc->properties ? desc->properties->name : "", anchor, is_animation ? "Animation" : is_sound ? "Sound" : is_character ? "Characters" : is_physics ? "Physics" : "Scenes and entities",
                     is_animation ? "animation" : is_sound ? "sound" : is_character ? "characters" : is_physics ? "physics" : "scenes");
        }
        help_component_write(file_add("reference/components/%s.md", desc->name), desc, "A component of the engine.", in_code);
        help_write(index, "- [%s](components/%s.md)", desc->name, desc->name);
        if (desc->description) {
            help_write(index, ": ");
            first_sentence_write(index, desc->description);
        }
        help_write(index, "\n");
    }
    scene_tree_destroy(tree);
}

static void reference_make(void) {
    for (u32 i = 0; i < PAGE_COUNT; ++i) header_read(i, 0);
    HELP_WRITER index = {0};
    help_write(&index, "# Reference\n\nEverything here is made from the engine itself: from its components, and from the comments in its headers. Don't change these pages by hand: change the comment, and run `zig build docs`.\n\n"
                       "New here? Start with the [guide](../README.md).\n\n## Components\n\n");
    components_write(&index);
    help_write(&index, "\n## Functions and types\n\n");
    for (u32 i = 0; i < PAGE_COUNT; ++i) {
        help_write(&index, "- [%s](%s.md): %s\n", pages[i].title, pages[i].name, pages[i].summary);
        HELP_WRITER page = {0};
        help_write(&page, "# %s\n\n%s\n\n```c\n#include \"%s\"\n```\n", pages[i].title, pages[i].summary, pages[i].header);
        header_read(i, &page);
        *file_add("reference/%s.md", pages[i].name) = page;
    }
    *file_add("%s", "reference/README.md") = index;
}

typedef struct FOLDER {
    const char* root;
    char** paths;  // darray, in the folder
} FOLDER;

static void path_add(const char* name, b8 is_folder, void* user);

typedef struct LEVEL {
    FOLDER* folder;
    const char* inside;
} LEVEL;

static void folder_find(FOLDER* folder, const char* inside) {
    // One level at a time, as filesystem_list does.
    LEVEL level = {folder, inside};
    char path[512];
    snprintf(path, sizeof(path), "%s%s%s", folder->root, inside[0] ? "/" : "", inside);
    filesystem_list(path, path_add, &level);
}

static void path_add(const char* name, b8 is_folder, void* user) {
    const LEVEL* level = user;
    char path[512];
    snprintf(path, sizeof(path), "%s%s%s", level->inside, level->inside[0] ? "/" : "", name);
    const size_t length = strlen(path);
    if (is_folder) folder_find(level->folder, path);
    else if (length > 3 && strcmp(path + length - 3, ".md") == 0) darray_push(level->folder->paths, text_copy(path, length));
}
//END Reference

//START Checks
static b8 is_generated(const char* path) {
    for (u32 i = 0; i < darray_length(files); ++i) if (strcmp(files[i].path, path) == 0) return true;
    return false;
}

typedef struct DOC {
    const char* path;
    char page[HELP_LINK_MAX];
    char* text;
    HELP_DOC doc;
} DOC;

static DOC* docs_read(const FOLDER* folder) {
    DOC* docs = darray_create(DOC);
    for (u32 i = 0; i < darray_length(folder->paths); ++i) {
        char path[512];
        snprintf(path, sizeof(path), "%s/%s", folder->root, folder->paths[i]);
        DOC doc = {.path = folder->paths[i], .text = file_read(path)};
        if (!doc.text) continue;
        snprintf(doc.page, sizeof(doc.page), "%.*s", (int)strlen(doc.path) - 3, doc.path);
        help_doc_parse(doc.text, strlen(doc.text), &doc.doc);
        darray_push(docs, doc);
    }
    return docs;
}

static void links_check(DOC* docs) {
    const u32 count = (u32)darray_length(docs);
    for (u32 i = 0; i < count; ++i) {
        const HELP_DOC* doc = &docs[i].doc;
        if (!darray_length(doc->blocks) || doc->blocks[0].kind != HELP_BLOCK_HEADING || doc->blocks[0].level != 1) PROBLEM("%s has to begin with its title: # Title", docs[i].path);
        for (u32 k = 0; k < darray_length(doc->spans); ++k) {
            const char* link = help_doc_text(doc, doc->spans[k].link);
            if (!link[0] || starts(link, "https://")) continue;
            char page[HELP_LINK_MAX], anchor[HELP_LINK_MAX];
            if (!help_link_resolve(docs[i].page, link, page, anchor)) {
                PROBLEM("%s: the link '%s' leads out of the folder, so the Help pane can't follow it.", docs[i].path, link);
                continue;
            }
            u32 target = 0;
            while (target < count && strcmp(docs[target].page, page) != 0) ++target;
            if (target == count) PROBLEM("%s: there is no page '%s'.", docs[i].path, link);
            else if (anchor[0] && help_doc_anchor_find(&docs[target].doc, anchor) < 0) PROBLEM("%s: the page of the link '%s' has no such heading.", docs[i].path, link);
        }
    }
}

static EXAMPLE* examples_find(DOC* docs) {
    EXAMPLE* examples = darray_create(EXAMPLE);
    for (u32 i = 0; i < darray_length(docs); ++i) {
        if (starts(docs[i].path, "reference/")) continue;  // their code is in header_examples
        const HELP_DOC* doc = &docs[i].doc;
        for (u32 k = 0; k < darray_length(doc->blocks); ++k) {
            const HELP_BLOCK* block = &doc->blocks[k];
            if (block->kind != HELP_BLOCK_CODE) continue;
            const char* info = help_doc_text(doc, block->info);
            const char* file = strstr(info, "file=");
            if (!file && !starts(info, "c") && !starts(info, "zig")) continue;
            EXAMPLE example = {.text = doc->text + doc->spans[block->text.first_span].text};
            snprintf(example.where, sizeof(example.where), "%s", docs[i].page);
            if (file) snprintf(example.file, sizeof(example.file), "%s", file + 5);
            darray_push(examples, example);
        }
    }
    return examples;
}

// What the guide shows of a new project is what the editor writes.
static void templates_check(EXAMPLE* examples) {
    static const struct { const char* page; const char* file; const char* path; } templates[] = {
        {"first-steps", "src/my_game.c", "editor_lib/templates/c/src/my_game.c"},
    };
    for (u32 i = 0; i < sizeof(templates) / sizeof(templates[0]); ++i) {
        char* wanted = file_read(templates[i].path);
        if (wanted) trim_end(wanted);
        b8 is_same = false;
        for (u32 k = 0; wanted && k < darray_length(examples); ++k) {
            if (strcmp(examples[k].where, templates[i].page) == 0 && strcmp(examples[k].file, templates[i].file) == 0) { trim_end(examples[k].text); is_same = strcmp(examples[k].text, wanted) == 0; }
        }
        if (!is_same) PROBLEM("%s.md: %s isn't the same as %s.", templates[i].page, templates[i].file, templates[i].path);
    }
}

static void examples_check(EXAMPLE* examples, const char* header_file) {
    const u32 count = (u32)darray_length(examples);
    for (u32 i = 0; i < count; ++i) {
        if (examples[i].file[0]) continue;
        b8 is_known = false;
        for (u32 k = 0; k < count && !is_known; ++k) is_known = examples[k].file[0] && code_has(examples[k].text, examples[i].text);
        if (!is_known) PROBLEM("%s.md: this code isn't a part of a file in the guide, so no test runs it:\n%s", examples[i].where, examples[i].text);
    }
    char* tested = file_read(header_file);
    if (!tested) PROBLEM("%s can't be read.", header_file);
    for (u32 i = 0; tested && i < darray_length(header_examples); ++i) {
        if (!code_has(tested, header_examples[i].text)) PROBLEM("%s: this example isn't in %s, so no test runs it:\n%s", header_examples[i].where, header_file, header_examples[i].text);
    }
    if (tested) yfree(tested);
}

static void reference_check(const FOLDER* folder) {
    for (u32 i = 0; i < darray_length(files); ++i) {
        char path[512];
        snprintf(path, sizeof(path), "%s/%s", folder->root, files[i].path);
        char* now = filesystem_exists(path) ? file_read(path) : 0;
        if (!now || strcmp(now, files[i].text.text) != 0) PROBLEM("%s is out of date. Run `zig build docs`.", files[i].path);
        if (now) yfree(now);
    }
    for (u32 i = 0; i < darray_length(folder->paths); ++i) {
        if (starts(folder->paths[i], "reference/") && !is_generated(folder->paths[i])) PROBLEM("%s isn't made anymore. Run `zig build docs`.", folder->paths[i]);
    }
}
//END Checks

static void reference_write(const FOLDER* folder) {
    u32 changed = 0;
    for (u32 i = 0; i < darray_length(files); ++i) {
        char path[512];
        snprintf(path, sizeof(path), "%s/%s", folder->root, files[i].path);
        char* now = filesystem_exists(path) ? file_read(path) : 0;
        const b8 is_same = now && strcmp(now, files[i].text.text) == 0;
        if (now) yfree(now);
        if (is_same) continue;
        ++changed;
        if (!filesystem_create_parent_folders(path) || !filesystem_write_file(path, files[i].text.text, files[i].text.length)) PROBLEM("%s can't be written.", path);
    }
    for (u32 i = 0; i < darray_length(folder->paths); ++i) {
        char path[512];
        snprintf(path, sizeof(path), "%s/%s", folder->root, folder->paths[i]);
        if (starts(folder->paths[i], "reference/") && !is_generated(folder->paths[i]) && filesystem_remove(path)) ++changed;
    }
    printf("%u pages, %u changed.\n", (u32)darray_length(files), changed);
}

static void examples_write(EXAMPLE* examples, const char* folder) {
    for (u32 i = 0; i < darray_length(examples); ++i) {
        if (!examples[i].file[0]) continue;
        char path[512];
        snprintf(path, sizeof(path), "%s/%s/%s", folder, examples[i].where, examples[i].file);
        if (!filesystem_create_parent_folders(path) || !filesystem_write_file(path, examples[i].text, strlen(examples[i].text))) PROBLEM("%s can't be written.", path);
    }
}

int main(int count, char** arguments) {
    const b8 generates = count == 3 && strcmp(arguments[1], "generate") == 0;
    const b8 checks = count == 4 && strcmp(arguments[1], "check") == 0;
    if (!generates && !checks && !(count == 4 && strcmp(arguments[1], "examples") == 0)) {
        fprintf(stderr, "docs_tool generate|check|examples <docs/scripting> [<file or folder>]\n");
        return 2;
    }
    if (!memory_system_init((MEMORY_SYSTEM_CONFIG){0}) || !yname_system_init()) return 1;
    names = darray_create(NAME);
    files = darray_create(FILE_TEXT);
    header_examples = darray_create(EXAMPLE);
    FOLDER folder = {.root = arguments[2], .paths = darray_create(char*)};
    folder_find(&folder, "");
    if (generates || checks) reference_make();
    if (generates && !problem_count) {
        reference_write(&folder);
    } else if (!generates) {
        DOC* docs = docs_read(&folder);
        EXAMPLE* examples = examples_find(docs);
        if (checks) {
            reference_check(&folder);
            links_check(docs);
            examples_check(examples, arguments[3]);
            templates_check(examples);
        } else {
            examples_write(examples, arguments[3]);
        }
    }
    return problem_count ? 1 : 0;
}
