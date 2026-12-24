#include "imgui_ui_plugin_main.h"

#include "input/input.h"  // key codes only
#include "ui/ui_plugin.h"

#include <float.h>
#include <string.h>
#define CIMGUI_DEFINE_ENUMS_AND_STRUCTS
#include <cimgui.h>

#define MAX_ROW_DEPTH 16
// Dear ImGui spreads input over a few frames, and needs one more to show what it changed.
#define FRAMES_AFTER_INPUT 4

_Static_assert(sizeof(UI_MESH_VERTEX) == sizeof(ImDrawVert), "Dear ImGui's vertices are drawn as UI_MESH_VERTEX");

typedef struct IMGUI_UI_STATE {
    const UI_HOST_API* host;
    IMGUI_UI_CONFIG config;
    ImGuiContext* context;
    void* font_file;
    f32 scale;
    b8 in_frame;
    u32 frames_wanted;  // to draw without new input
    b8 paste_wanted;    // Ctrl+V was pressed; its text arrives in a later frame
    char* clipboard;    // the text Dear ImGui pastes from
    // The one pointer Dear ImGui sees: the one that pressed first, until it is released.
    u32 pointer_id;
    b8 pointer_held;
    UI_POINTER pointer;
    // Draw data
    UI_DRAW_DATA draw_data;
    UI_MESH_VERTEX* vertices;
    u32 vertex_capacity;
    u32* indices;
    u32 index_capacity;
    UI_DRAW_COMMAND* commands;
    u32 command_capacity;
    // Common widgets: in a row, every widget but the first follows on the same line.
    b8 row_started[MAX_ROW_DEPTH];
    u32 row_depth;
} IMGUI_UI_STATE;

static IMGUI_UI_STATE* state_ptr = 0;

b8 imgui_ui_running(void) {
    return state_ptr && state_ptr->in_frame;
}

//START Memory and clipboard
static void* memory_allocate(size_t size, void* user_data) {
    return ((const UI_HOST_API*)user_data)->allocate(size);
}

static void memory_free(void* memory, void* user_data) {
    if (memory) ((const UI_HOST_API*)user_data)->free(memory);
}

static const char* clipboard_get(ImGuiContext* context) {
    (void)context;
    return state_ptr->clipboard ? state_ptr->clipboard : "";
}

static void clipboard_store(const char* text, u32 length) {
    state_ptr->host->free(state_ptr->clipboard);
    state_ptr->clipboard = state_ptr->host->allocate(length + 1);
    if (!state_ptr->clipboard) return;
    memcpy(state_ptr->clipboard, text, length);
    state_ptr->clipboard[length] = 0;
}

static void clipboard_set(ImGuiContext* context, const char* text) {
    (void)context;
    state_ptr->host->clipboard_set(text, (u32)strlen(text));
}
//END Memory and clipboard

//START Input
static ImGuiKey key_from(u16 key) {
    if (key >= KEY_A && key <= KEY_Z) return ImGuiKey_A + (key - KEY_A);
    if (key >= KEY_0 && key <= KEY_9) return ImGuiKey_0 + (key - KEY_0);
    if (key >= KEY_F1 && key <= KEY_F24) return ImGuiKey_F1 + (key - KEY_F1);
    if (key >= KEY_NUMPAD0 && key <= KEY_NUMPAD9) return ImGuiKey_Keypad0 + (key - KEY_NUMPAD0);
    switch (key) {
        case KEY_TAB: return ImGuiKey_Tab;
        case KEY_LEFT: return ImGuiKey_LeftArrow;
        case KEY_RIGHT: return ImGuiKey_RightArrow;
        case KEY_UP: return ImGuiKey_UpArrow;
        case KEY_DOWN: return ImGuiKey_DownArrow;
        case KEY_PAGEUP: return ImGuiKey_PageUp;
        case KEY_PAGEDOWN: return ImGuiKey_PageDown;
        case KEY_HOME: return ImGuiKey_Home;
        case KEY_END: return ImGuiKey_End;
        case KEY_INSERT: return ImGuiKey_Insert;
        case KEY_DELETE: return ImGuiKey_Delete;
        case KEY_BACKSPACE: return ImGuiKey_Backspace;
        case KEY_SPACE: return ImGuiKey_Space;
        case KEY_ENTER: return ImGuiKey_Enter;
        case KEY_ESCAPE: return ImGuiKey_Escape;
        case KEY_SHIFT:
        case KEY_LSHIFT: return ImGuiKey_LeftShift;
        case KEY_RSHIFT: return ImGuiKey_RightShift;
        case KEY_CONTROL:
        case KEY_LCONTROL: return ImGuiKey_LeftCtrl;
        case KEY_RCONTROL: return ImGuiKey_RightCtrl;
        case KEY_LALT: return ImGuiKey_LeftAlt;
        case KEY_RALT: return ImGuiKey_RightAlt;
        case KEY_LSUPER: return ImGuiKey_LeftSuper;
        case KEY_RSUPER: return ImGuiKey_RightSuper;
        case KEY_APPS: return ImGuiKey_Menu;
        case KEY_APOSTROPHE: return ImGuiKey_Apostrophe;
        case KEY_COMMA: return ImGuiKey_Comma;
        case KEY_MINUS: return ImGuiKey_Minus;
        case KEY_PERIOD: return ImGuiKey_Period;
        case KEY_SLASH: return ImGuiKey_Slash;
        case KEY_SEMICOLON: return ImGuiKey_Semicolon;
        case KEY_EQUAL: return ImGuiKey_Equal;
        case KEY_LBRACKET: return ImGuiKey_LeftBracket;
        case KEY_BACKSLASH: return ImGuiKey_Backslash;
        case KEY_RBRACKET: return ImGuiKey_RightBracket;
        case KEY_GRAVE: return ImGuiKey_GraveAccent;
        case KEY_DECIMAL: return ImGuiKey_KeypadDecimal;
        case KEY_DIVIDE: return ImGuiKey_KeypadDivide;
        case KEY_MULTIPLY: return ImGuiKey_KeypadMultiply;
        case KEY_SUBTRACT: return ImGuiKey_KeypadSubtract;
        case KEY_ADD: return ImGuiKey_KeypadAdd;
        default: return ImGuiKey_None;
    }
}

static void modifiers_send(ImGuiIO* io, u32 modifiers) {
    ImGuiIO_AddKeyEvent(io, ImGuiMod_Ctrl, (modifiers & UI_FRAME_MODIFIER_CONTROL) != 0);
    ImGuiIO_AddKeyEvent(io, ImGuiMod_Shift, (modifiers & UI_FRAME_MODIFIER_SHIFT) != 0);
    ImGuiIO_AddKeyEvent(io, ImGuiMod_Alt, (modifiers & UI_FRAME_MODIFIER_ALT) != 0);
    ImGuiIO_AddKeyEvent(io, ImGuiMod_Super, (modifiers & UI_FRAME_MODIFIER_SUPER) != 0);
}

#if defined(YPLATFORM_APPLE)
#define SHORTCUT_MODIFIER UI_FRAME_MODIFIER_SUPER
#else
#define SHORTCUT_MODIFIER UI_FRAME_MODIFIER_CONTROL
#endif

static void events_send(IMGUI_UI_STATE* state, ImGuiIO* io, const UI_FRAME_INPUT* input) {
    for (u32 i = 0; i < input->event_count; ++i) {
        const UI_FRAME_EVENT* event = &input->events[i];
        switch (event->type) {
            case UI_FRAME_EVENT_KEY_DOWN:
            case UI_FRAME_EVENT_KEY_UP: {
                b8 down = event->type == UI_FRAME_EVENT_KEY_DOWN;
                modifiers_send(io, event->modifiers);
                if (event->repeat) break;  // it repeats held keys itself
                if (event->key == KEY_V && down && (event->modifiers & SHORTCUT_MODIFIER)) {
                    // It wants the text at once, but the host's answer takes a while: press V when it is here.
                    if (io->WantTextInput) {
                        state->paste_wanted = true;
                        state->host->clipboard_request();
                    }
                    break;
                }
                ImGuiKey key = key_from(event->key);
                if (key != ImGuiKey_None) ImGuiIO_AddKeyEvent(io, key, down);
            } break;
            case UI_FRAME_EVENT_CHAR:
                if (event->codepoint >= 32 && event->codepoint != 127) ImGuiIO_AddInputCharacter(io, event->codepoint);
                break;
            case UI_FRAME_EVENT_PASTE:
                if (!state->paste_wanted) break;
                state->paste_wanted = false;
                clipboard_store(event->text, event->text_length);
                modifiers_send(io, SHORTCUT_MODIFIER);
                ImGuiIO_AddKeyEvent(io, ImGuiKey_V, true);
                ImGuiIO_AddKeyEvent(io, ImGuiKey_V, false);
                modifiers_send(io, 0);
                break;
        }
    }
    if (input->event_count) state->frames_wanted = FRAMES_AFTER_INPUT;
}

static void pointer_send(IMGUI_UI_STATE* state, ImGuiIO* io, const UI_FRAME_INPUT* input) {
    const UI_POINTER* pointer = 0;
    for (u32 i = 0; i < input->pointer_count && state->pointer_held; ++i) {
        if (input->pointers[i].id == state->pointer_id) pointer = &input->pointers[i];
    }
    for (u32 i = 0; i < input->pointer_count && !pointer; ++i) {
        if (input->pointers[i].buttons) pointer = &input->pointers[i];
    }
    if (!pointer && input->pointer_count) pointer = &input->pointers[0];

    UI_POINTER now = pointer ? *pointer : (UI_POINTER){.position = {{{-FLT_MAX, -FLT_MAX}}}};
    if (input->pointers_cancelled) ImGuiIO_ClearInputMouse(io);
    ImGuiIO_AddMouseSourceEvent(io, now.type == UI_POINTER_TYPE_TOUCH ? ImGuiMouseSource_TouchScreen : ImGuiMouseSource_Mouse);
    ImGuiIO_AddMousePosEvent(io, now.position.x, now.position.y);
    ImGuiIO_AddMouseButtonEvent(io, ImGuiMouseButton_Left, (now.buttons & UI_POINTER_BUTTON_LEFT) != 0);
    ImGuiIO_AddMouseButtonEvent(io, ImGuiMouseButton_Right, (now.buttons & UI_POINTER_BUTTON_RIGHT) != 0);
    ImGuiIO_AddMouseButtonEvent(io, ImGuiMouseButton_Middle, (now.buttons & UI_POINTER_BUTTON_MIDDLE) != 0);
    if (now.scroll.x != 0.0f || now.scroll.y != 0.0f) ImGuiIO_AddMouseWheelEvent(io, now.scroll.x, now.scroll.y);

    const UI_POINTER* last = &state->pointer;
    if (now.position.x != last->position.x || now.position.y != last->position.y || now.buttons != last->buttons || now.scroll.y != 0.0f || now.scroll.x != 0.0f) {
        state->frames_wanted = FRAMES_AFTER_INPUT;
    }
    state->pointer = now;
    state->pointer_id = now.id;
    state->pointer_held = now.buttons != 0;
}
//END Input

//START Drawing
// Makes room for count elements, keeping nothing.
static b8 reserve(const UI_HOST_API* host, void** memory, u32* capacity, u32 count, u64 element_size) {
    if (count <= *capacity) return true;
    u32 wanted = count + count / 2;
    host->free(*memory);
    *memory = host->allocate(wanted * element_size);
    *capacity = *memory ? wanted : 0;
    return *memory != 0;
}

static void textures_update(const UI_HOST_API* host) {
    ImVector_ImTextureDataPtr* textures = &igGetPlatformIO_Nil()->Textures;
    for (i32 i = 0; i < textures->Size; ++i) {
        ImTextureData* texture = textures->Data[i];
        UI_TEXTURE handle = (UI_TEXTURE)(uintptr_t)texture->TexID;
        switch (texture->Status) {
            case ImTextureStatus_WantCreate:
                handle = host->texture_create((u32)texture->Width, (u32)texture->Height, texture->Pixels);
                ImTextureData_SetTexID(texture, (ImTextureID)(uintptr_t)handle);
                if (handle) ImTextureData_SetStatus(texture, ImTextureStatus_OK);
                break;
            case ImTextureStatus_WantUpdates:
                host->texture_update(handle, texture->Pixels);
                ImTextureData_SetStatus(texture, ImTextureStatus_OK);
                break;
            case ImTextureStatus_WantDestroy:
                if (texture->UnusedFrames < 4) break;  // the GPU may still read it
                if (handle) host->texture_destroy(handle);
                ImTextureData_SetTexID(texture, 0);
                ImTextureData_SetStatus(texture, ImTextureStatus_Destroyed);
                break;
            default:
                break;
        }
    }
}

static f32 clamp(f32 value, f32 min, f32 max) {
    return value < min ? min : value > max ? max : value;
}

static void draw_data_build(IMGUI_UI_STATE* state, const ImDrawData* source) {
    const UI_HOST_API* host = state->host;
    UI_DRAW_DATA* out = &state->draw_data;
    *out = (UI_DRAW_DATA){.format = UI_VERTEX_FORMAT_MESH};
    if (!source || !source->Valid || source->TotalIdxCount <= 0) return;
    u32 command_count = 0;
    for (i32 i = 0; i < source->CmdLists.Size; ++i) command_count += (u32)source->CmdLists.Data[i]->CmdBuffer.Size;
    if (!reserve(host, (void**)&state->vertices, &state->vertex_capacity, (u32)source->TotalVtxCount, sizeof(UI_MESH_VERTEX)) ||
        !reserve(host, (void**)&state->indices, &state->index_capacity, (u32)source->TotalIdxCount, sizeof(u32)) ||
        !reserve(host, (void**)&state->commands, &state->command_capacity, command_count, sizeof(UI_DRAW_COMMAND))) {
        return;
    }
    for (i32 i = 0; i < source->CmdLists.Size; ++i) {
        const ImDrawList* list = source->CmdLists.Data[i];
        memcpy(state->vertices + out->vertex_count, list->VtxBuffer.Data, sizeof(ImDrawVert) * (size_t)list->VtxBuffer.Size);
        for (i32 k = 0; k < list->IdxBuffer.Size; ++k) state->indices[out->index_count + (u32)k] = list->IdxBuffer.Data[k];
        for (i32 c = 0; c < list->CmdBuffer.Size; ++c) {
            ImDrawCmd* command = &list->CmdBuffer.Data[c];
            if (command->UserCallback || !command->ElemCount) continue;  // callbacks would need the renderer
            f32 x0 = clamp((f32)(i32)command->ClipRect.x, 0.0f, source->DisplaySize.x), y0 = clamp((f32)(i32)command->ClipRect.y, 0.0f, source->DisplaySize.y);
            f32 x1 = clamp((f32)(i32)command->ClipRect.z, 0.0f, source->DisplaySize.x), y1 = clamp((f32)(i32)command->ClipRect.w, 0.0f, source->DisplaySize.y);
            if (x1 <= x0 || y1 <= y0) continue;
            state->commands[out->command_count++] = (UI_DRAW_COMMAND){
                .texture = (UI_TEXTURE)(uintptr_t)ImDrawCmd_GetTexID(command), .scissor = {x0, y0, x1 - x0, y1 - y0},
                .vertex_offset = out->vertex_count + command->VtxOffset, .first_index = out->index_count + command->IdxOffset, .index_count = command->ElemCount};
        }
        out->vertex_count += (u32)list->VtxBuffer.Size;
        out->index_count += (u32)list->IdxBuffer.Size;
    }
    out->vertices = state->vertices;
    out->indices = state->indices;
    out->commands = state->commands;
}
//END Drawing

//START Common widgets
// Call before each widget: puts it next to the last one inside a row.
static void row_next(void) {
    if (!state_ptr->row_depth || state_ptr->row_depth > MAX_ROW_DEPTH) return;
    b8* started = &state_ptr->row_started[state_ptr->row_depth - 1];
    if (*started) igSameLine(0.0f, -1.0f);
    *started = true;
}

// A widget with a hidden label takes the whole width; in a row it keeps the default one.
static void width_next(const char* label) {
    if (label[0] == '#' && label[1] == '#' && !state_ptr->row_depth) igSetNextItemWidth(-FLT_MIN);
}

static b8 common_window_begin(UI_PLUGIN* self, const char* title, Vector2 position, Vector2 size, b8* open) {
    (void)self;
    f32 scale = state_ptr->scale;
    if (position.x != 0.0f || position.y != 0.0f) igSetNextWindowPos((ImVec2_c){position.x * scale, position.y * scale}, ImGuiCond_FirstUseEver, (ImVec2_c){0.0f, 0.0f});
    igSetNextWindowSize((ImVec2_c){(size.x > 0.0f ? size.x : 360.0f) * scale, size.y > 0.0f ? size.y * scale : 0.0f}, ImGuiCond_FirstUseEver);
    if (igBegin(title, open, 0)) return true;
    igEnd();
    return false;
}

static void common_window_end(UI_PLUGIN* self) {
    (void)self;
    igEnd();
}

static void common_row_begin(UI_PLUGIN* self) {
    (void)self;
    if (state_ptr->row_depth < MAX_ROW_DEPTH) state_ptr->row_started[state_ptr->row_depth] = false;
    state_ptr->row_depth++;
}

static void common_row_end(UI_PLUGIN* self) {
    (void)self;
    if (state_ptr->row_depth) state_ptr->row_depth--;
}

static void common_scroll_begin(UI_PLUGIN* self, const char* label, f32 height) {
    (void)self;
    row_next();
    igBeginChild_Str(label, (ImVec2_c){0.0f, height * state_ptr->scale}, 0, 0);
}

static void common_scroll_end(UI_PLUGIN* self) {
    (void)self;
    igEndChild();
}

static b8 common_tree_item_begin(UI_PLUGIN* self, const char* label, b8* open) {
    (void)self;
    if (!open) {
        igTreeNodeEx_Str(label, ImGuiTreeNodeFlags_Leaf | ImGuiTreeNodeFlags_NoTreePushOnOpen | ImGuiTreeNodeFlags_SpanAvailWidth);
        return false;
    }
    igSetNextItemOpen(*open, 0);
    *open = igTreeNodeEx_Str(label, ImGuiTreeNodeFlags_SpanAvailWidth);
    return *open;
}

static void common_tree_item_end(UI_PLUGIN* self) {
    (void)self;
    igTreePop();
}

static void common_id_push(UI_PLUGIN* self, u64 id) {
    (void)self;
    igPushID_Int((i32)(u32)(id ^ (id >> 32)));
}

static void common_id_pop(UI_PLUGIN* self) {
    (void)self;
    igPopID();
}

static void common_text(UI_PLUGIN* self, const char* text, b8 wrap) {
    (void)self;
    row_next();
    if (wrap) igTextWrapped("%s", text);
    else igTextUnformatted(text, 0);
}

static void common_separator(UI_PLUGIN* self) {
    (void)self;
    igSeparator();
}

static void common_image(UI_PLUGIN* self, const char* label, UI_TEXTURE texture, f32 width, f32 height) {
    (void)self;
    (void)label;
    row_next();
    igImage((ImTextureRef_c){0, (ImTextureID)(uintptr_t)texture}, (ImVec2_c){width * state_ptr->scale, height * state_ptr->scale}, (ImVec2_c){0.0f, 0.0f}, (ImVec2_c){1.0f, 1.0f});
}

static void common_tooltip(UI_PLUGIN* self, const char* text) {
    (void)self;
    igSetItemTooltip("%s", text);
}

static b8 common_button(UI_PLUGIN* self, const char* label) {
    (void)self;
    row_next();
    return igButton(label, (ImVec2_c){0.0f, 0.0f});
}

static b8 common_checkbox(UI_PLUGIN* self, const char* label, b8* value) {
    (void)self;
    row_next();
    return igCheckbox(label, value);
}

static b8 common_slider(UI_PLUGIN* self, const char* label, f32* value, f32 min, f32 max) {
    (void)self;
    row_next();
    width_next(label);
    return igSliderFloat(label, value, min, max, "%.2f", ImGuiSliderFlags_AlwaysClamp);
}

static u32 common_text_input(UI_PLUGIN* self, const char* label, char* buffer, u32 capacity) {
    (void)self;
    row_next();
    width_next(label);
    b8 submitted = igInputText(label, buffer, capacity, ImGuiInputTextFlags_EnterReturnsTrue, 0, 0);
    return (submitted ? UI_COMMON_TEXT_INPUT_SUBMITTED : 0) | (igIsItemEdited() ? UI_COMMON_TEXT_INPUT_CHANGED : 0);
}

static b8 common_dropdown(UI_PLUGIN* self, const char* label, i32* selected, const char* const* items, u32 item_count) {
    (void)self;
    row_next();
    width_next(label);
    return igCombo_Str_arr(label, selected, items, (i32)item_count, -1);
}

static b8 common_tabs(UI_PLUGIN* self, const char* label, i32* active, const char* const* labels, u32 count) {
    (void)self;
    i32 before = *active;
    igPushID_Str(label);
    for (u32 i = 0; i < count; ++i) {
        if (i) igSameLine(0.0f, -1.0f);
        b8 is_active = *active == (i32)i;
        if (is_active) igPushStyleColor_Vec4(ImGuiCol_Button, *igGetStyleColorVec4(ImGuiCol_ButtonActive));
        if (igButton(labels[i], (ImVec2_c){0.0f, 0.0f})) *active = (i32)i;
        if (is_active) igPopStyleColor(1);
    }
    igPopID();
    return *active != before;
}

static const UI_COMMON_WIDGETS common_widgets = {
    .window_begin = common_window_begin, .window_end = common_window_end, .row_begin = common_row_begin, .row_end = common_row_end,
    .scroll_begin = common_scroll_begin, .scroll_end = common_scroll_end, .tree_item_begin = common_tree_item_begin, .tree_item_end = common_tree_item_end,
    .id_push = common_id_push, .id_pop = common_id_pop, .text = common_text, .separator = common_separator, .image = common_image, .tooltip = common_tooltip,
    .button = common_button, .checkbox = common_checkbox, .slider = common_slider, .text_input = common_text_input, .dropdown = common_dropdown, .tabs = common_tabs};
//END Common widgets

//START Plugin
static void scale_apply(IMGUI_UI_STATE* state, f32 scale) {
    if (scale == state->scale) return;
    state->scale = scale;
    ImGuiStyle* style = igGetStyle();
    ImGuiStyle* defaults = ImGuiStyle_ImGuiStyle();
    f32 font_size = style->FontSizeBase;
    *style = *defaults;
    ImGuiStyle_destroy(defaults);
    igStyleColorsDark(style);
    ImGuiStyle_ScaleAllSizes(style, scale);
    style->FontSizeBase = font_size;
    style->FontScaleDpi = scale;
}

static void plugin_gpu_release(UI_PLUGIN* self) {
    IMGUI_UI_STATE* state = self->state;
    igSetCurrentContext(state->context);
    ImVector_ImTextureDataPtr* textures = &igGetPlatformIO_Nil()->Textures;
    for (i32 i = 0; i < textures->Size; ++i) {
        ImTextureData* texture = textures->Data[i];
        if (!texture->TexID) continue;
        state->host->texture_destroy((UI_TEXTURE)(uintptr_t)texture->TexID);
        ImTextureData_SetTexID(texture, 0);
        // Dear ImGui asks for it again in the next frame, and has kept the pixels.
        ImTextureData_SetStatus(texture, ImTextureStatus_Destroyed);
    }
    state->draw_data = (UI_DRAW_DATA){.format = UI_VERTEX_FORMAT_MESH};
}

static void plugin_shutdown(UI_PLUGIN* self) {
    IMGUI_UI_STATE* state = self->state;
    if (!state) return;
    const UI_HOST_API* host = state->host;
    if (state->context) {
        plugin_gpu_release(self);
        igDestroyContext(state->context);
    }
    if (state->font_file) host->font_file_free(state->font_file);
    host->free(state->clipboard);
    host->free(state->vertices);
    host->free(state->indices);
    host->free(state->commands);
    state_ptr = 0;
    self->state = 0;
    host->free(state);
}

static b8 plugin_init(UI_PLUGIN* self, const UI_HOST_API* host, const void* config) {
    IMGUI_UI_STATE* state = host->allocate(sizeof(IMGUI_UI_STATE));
    if (!state) return false;
    state->host = host;
    if (config) state->config = *(const IMGUI_UI_CONFIG*)config;
    self->state = state;
    state_ptr = state;
    igSetAllocatorFunctions(memory_allocate, memory_free, (void*)host);
    state->context = igCreateContext(0);
    if (!state->context) {
        plugin_shutdown(self);
        return false;
    }
    ImGuiIO* io = igGetIO_Nil();
    io->IniFilename = 0;  // it would write a file next to the program
    io->LogFilename = 0;
    io->BackendFlags |= ImGuiBackendFlags_RendererHasVtxOffset | ImGuiBackendFlags_RendererHasTextures | ImGuiBackendFlags_HasMouseCursors;
    io->BackendPlatformName = "ywmaa_ui_host";
    io->BackendRendererName = "ywmaa_ui_host";
    ImGuiPlatformIO* platform = igGetPlatformIO_Nil();
    platform->Platform_GetClipboardTextFn = clipboard_get;
    platform->Platform_SetClipboardTextFn = clipboard_set;
    platform->Platform_OpenInShellFn = 0;

    f32 font_size = state->config.font_size;
    if (state->config.font) {
        u64 size = 0;
        state->font_file = host->font_file_load(state->config.font, &size);
        if (state->font_file) {
            ImFontConfig* font_config = ImFontConfig_ImFontConfig();
            font_config->FontDataOwnedByAtlas = false;
            ImFontAtlas_AddFontFromMemoryTTF(io->Fonts, state->font_file, (i32)size, font_size > 0.0f ? font_size : 16.0f, font_config, 0);
            ImFontConfig_destroy(font_config);
        } else {
            host->log(UI_LOG_WARNING, "imgui_ui: its font could not be loaded, using the built-in one.");
        }
    }
    state->config.font = 0;  // the caller's string
    if (!state->font_file) ImFontAtlas_AddFontDefault(io->Fonts, 0);
    if (font_size > 0.0f) igGetStyle()->FontSizeBase = font_size;
    return true;
}

static void plugin_frame_begin(UI_PLUGIN* self, const UI_FRAME_INPUT* input) {
    IMGUI_UI_STATE* state = self->state;
    igSetCurrentContext(state->context);
    f32 scale = state->config.scale > 0.0f ? state->config.scale : input->scale;
    scale_apply(state, scale > 0.0f ? scale : 1.0f);
    ImGuiIO* io = igGetIO_Nil();
    io->DisplaySize = (ImVec2_c){input->width, input->height};
    io->DeltaTime = input->delta_time > 0.0f ? input->delta_time : 1.0f / 1000.0f;
    if (input->pointers_cancelled) ImGuiIO_ClearInputKeys(io);
    pointer_send(state, io, input);
    events_send(state, io, input);
    igNewFrame();
    state->row_depth = 0;
    state->in_frame = true;
}

static E_UI_CURSOR cursor_from(ImGuiMouseCursor cursor) {
    switch (cursor) {
        case ImGuiMouseCursor_TextInput: return UI_CURSOR_TEXT;
        case ImGuiMouseCursor_ResizeAll: return UI_CURSOR_MOVE;
        case ImGuiMouseCursor_ResizeNESW: return UI_CURSOR_RESIZE_NESW;
        case ImGuiMouseCursor_ResizeNWSE: return UI_CURSOR_RESIZE_NWSE;
        case ImGuiMouseCursor_ResizeNS: return UI_CURSOR_RESIZE_VERTICAL;
        case ImGuiMouseCursor_ResizeEW: return UI_CURSOR_RESIZE_HORIZONTAL;
        case ImGuiMouseCursor_Hand: return UI_CURSOR_HAND;
        case ImGuiMouseCursor_NotAllowed: return UI_CURSOR_NOT_ALLOWED;
        default: return UI_CURSOR_ARROW;
    }
}

static void plugin_frame_end(UI_PLUGIN* self) {
    IMGUI_UI_STATE* state = self->state;
    if (!state->in_frame) return;
    state->in_frame = false;
    igSetCurrentContext(state->context);
    igRender();
    textures_update(state->host);
    draw_data_build(state, igGetDrawData());

    ImGuiIO* io = igGetIO_Nil();
    state->host->cursor_set(io->WantCaptureMouse ? cursor_from(igGetMouseCursor()) : UI_CURSOR_DEFAULT);
    const ImGuiPlatformImeData* ime = &state->context->PlatformImeData;
    if (io->WantTextInput) {
        state->host->text_input_set(&(UI_TEXT_INPUT_REQUEST){.caret = {ime->InputPos.x, ime->InputPos.y, state->scale, ime->InputLineHeight}});
    }
    if (state->frames_wanted) {
        state->frames_wanted--;
        state->host->redraw_request(0.0f);
    } else if (io->WantTextInput) {
        state->host->redraw_request(0.1f);  // the caret blinks
    }
}

static const UI_DRAW_DATA* plugin_draw_data_get(UI_PLUGIN* self) {
    return &((IMGUI_UI_STATE*)self->state)->draw_data;
}

static u32 plugin_wants(UI_PLUGIN* self) {
    igSetCurrentContext(((IMGUI_UI_STATE*)self->state)->context);
    const ImGuiIO* io = igGetIO_Nil();
    return (io->WantCaptureMouse ? UI_WANT_POINTER : 0) | (io->WantCaptureKeyboard || io->WantTextInput ? UI_WANT_KEYBOARD : 0);
}

static b8 plugin_contains_point(UI_PLUGIN* self, Vector2 point) {
    igSetCurrentContext(((IMGUI_UI_STATE*)self->state)->context);
    if (igGetTopMostPopupModal()) return true;  // it covers the whole window
    ImGuiWindow *window = 0, *under_moving = 0;
    igFindHoveredWindowEx((ImVec2_c){point.x, point.y}, false, &window, &under_moving);
    return window != 0;
}

static void plugin_keyboard_release(UI_PLUGIN* self) {
    igSetCurrentContext(((IMGUI_UI_STATE*)self->state)->context);
    igClearActiveID();
    igClosePopupsExceptModals();
    ImGuiIO* io = igGetIO_Nil();
    ImGuiIO_ClearInputKeys(io);
    io->WantCaptureKeyboard = io->WantTextInput = false;  // otherwise true until the next frame
}

b8 imgui_ui_create(void* out_interface) {
    if (!out_interface || state_ptr) return false;  // Dear ImGui has one current context
    *(UI_PLUGIN*)out_interface = (UI_PLUGIN){
        .api_version = UI_PLUGIN_API_VERSION,
        .name = "imgui_ui",
        .init = plugin_init,
        .shutdown = plugin_shutdown,
        .frame_begin = plugin_frame_begin,
        .frame_end = plugin_frame_end,
        .draw_data_get = plugin_draw_data_get,
        .wants = plugin_wants,
        .contains_point = plugin_contains_point,
        .keyboard_release = plugin_keyboard_release,
        .gpu_release = plugin_gpu_release,
        .common = &common_widgets,
    };
    return true;
}
//END Plugin
