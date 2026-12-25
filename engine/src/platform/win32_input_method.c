#include "defines.h"

#if YPLATFORM_WINDOWS

// Before <windows.h>: its macros would break the E_KEYS enum.
#include "input/input.h"
#include "platform/ime_composition.h"
#include "platform/platform.h"
#include "platform/platform_text_input.h"
#include "platform/platform_window.h"
#include "platform/win32_input_method.h"

#include <imm.h>
#include <stdlib.h>

// As last asked for in each window, by its index.
static struct {
    b8 is_wanted;  // a text field has the focus there
    PLATFORM_TEXT_INPUT field;
} requests[PLATFORM_WINDOWS_MAX];

// Of the window that the input method works for: the last one with the focus.
static struct {
    u32 index;
    HWND window;
    b8 enabled;     // a text field has focus
    b8 composing;   // between WM_IME_STARTCOMPOSITION and WM_IME_ENDCOMPOSITION
    b8 cancelling;  // what the input method still sends is dropped
    PLATFORM_TEXT_INPUT field;
    RECT caret;  // as last sent
} state;

//START What the input method sends
// The caller frees it. out_size is in bytes, without the 0 at the end.
static void* composition_get(HIMC context, DWORD what, u32* out_size) {
    *out_size = 0;
    const LONG size = ImmGetCompositionStringW(context, what, 0, 0);
    if (size <= 0) return 0;
    u8* data = calloc(1, (size_t)size + sizeof(wchar_t));
    if (!data) return 0;
    const LONG got = ImmGetCompositionStringW(context, what, data, (DWORD)size);
    if (got <= 0) {
        free(data);
        return 0;
    }
    *out_size = (u32)got;
    return data;
}

static void composition_show(HIMC context) {
    u32 text_size, attribute_count;
    u16* units = composition_get(context, GCS_COMPSTR, &text_size);
    u8* attributes = composition_get(context, GCS_COMPATTR, &attribute_count);
    const LONG caret = ImmGetCompositionStringW(context, GCS_CURSORPOS, 0, 0);
    char text[1024];
    u32 start, end;
    const u32 length = ime_composition_convert(units, text_size / sizeof(u16), attributes, attribute_count, caret < 0 ? 0 : (u32)caret & 0xFFFF,
                                               text, sizeof(text), &start, &end);
    input_process_composition(text, length, start, end);
    free(units);
    free(attributes);
}

static void result_type(HIMC context) {
    u32 size;
    wchar_t* wide = composition_get(context, GCS_RESULTSTR, &size);
    if (!wide) return;
    const int bytes = WideCharToMultiByte(CP_UTF8, 0, wide, -1, 0, 0, 0, 0);  // includes the 0
    char* text = bytes > 0 ? malloc((size_t)bytes) : 0;
    if (text && WideCharToMultiByte(CP_UTF8, 0, wide, -1, text, bytes, 0, 0)) platform_text_type(text);
    free(text);
    free(wide);
}

static void composition_changed(LPARAM what) {
    HIMC context = ImmGetContext(state.window);
    if (!context) return;
    // Both can come at once: a word is done, and the next one has begun.
    if (what & GCS_RESULTSTR) {
        input_process_composition(0, 0, 0, 0);  // first without the composition it came from
        result_type(context);
    }
    if (what & (GCS_COMPSTR | GCS_COMPATTR | GCS_CURSORPOS)) composition_show(context);
    else input_process_composition(0, 0, 0, 0);
    ImmReleaseContext(state.window, context);
}
//END What the input method sends

//START Text fields
// Where the suggestions open: next to the caret, without covering it.
static void caret_send(void) {
    HIMC context = ImmGetContext(state.window);
    if (!context) return;
    const RECT* caret = &state.caret;
    COMPOSITIONFORM composition = {.dwStyle = CFS_FORCE_POSITION, .ptCurrentPos = {caret->left, caret->top}};
    ImmSetCompositionWindow(context, &composition);
    CANDIDATEFORM candidates = {.dwStyle = CFS_EXCLUDE, .ptCurrentPos = {caret->left, caret->top}, .rcArea = *caret};
    ImmSetCandidateWindow(context, &candidates);
    ImmReleaseContext(state.window, context);
}

static b8 caret_update(void) {
    const PLATFORM_TEXT_INPUT* field = &state.field;
    const RECT caret = {(LONG)field->caret_x, (LONG)field->caret_y, (LONG)(field->caret_x + field->caret_width) + 1, (LONG)(field->caret_y + field->caret_height)};
    if (EqualRect(&caret, &state.caret)) return false;
    state.caret = caret;
    return true;
}

static void composition_cancel(void) {
    if (state.composing) {
        HIMC context = ImmGetContext(state.window);
        if (context) {
            state.cancelling = true;
            ImmNotifyIME(context, NI_COMPOSITIONSTR, CPS_CANCEL, 0);
            state.cancelling = false;
            ImmReleaseContext(state.window, context);
        }
    }
    input_process_composition(0, 0, 0, 0);
}

static void request_apply(const PLATFORM_TEXT_INPUT* request) {
    if (!state.window) return;
    // What is typed as a password is nobody's business.
    if (request && request->type == PLATFORM_TEXT_INPUT_TYPE_PASSWORD) request = 0;
    if (!request) {
        if (!state.enabled) return;
        composition_cancel();
        state.enabled = false;
        ImmAssociateContextEx(state.window, 0, 0);
        return;
    }
    const PLATFORM_TEXT_INPUT old = state.field;
    state.field = *request;
    const b8 caret_moved = caret_update();
    if (!state.enabled) {
        state.enabled = true;
        ImmAssociateContextEx(state.window, 0, IACE_DEFAULT);
        caret_send();
        return;
    }
    if (old.type != request->type || old.is_multiline != request->is_multiline) composition_cancel();
    if (caret_moved) caret_send();
}

void platform_text_input_set(const PLATFORM_TEXT_INPUT* request) {
    const u32 index = platform_window_input_index();
    if (index == INVALID_ID) return;
    requests[index].is_wanted = request != 0;
    if (request) requests[index].field = *request;
    if (index == state.index) request_apply(request);  // for others once they have the focus
}

void platform_text_input_cancel(void) {
    if (state.enabled && platform_window_input_index() == state.index) composition_cancel();
}
//END Text fields

//START Windows
void win32_input_method_window_opened(u32 index, HWND window) {
    requests[index].is_wanted = false;
    ImmAssociateContextEx(window, 0, 0);
}

void win32_input_method_window_focused(u32 index, HWND window) {
    if (state.window == window) return;
    INPUT_STATE* before = input_state_get_current();
    if (platform_window_input_use(state.index)) request_apply(0);
    input_state_set_current(before);
    ZeroMemory(&state, sizeof(state));
    state.index = index;
    state.window = window;
    request_apply(requests[index].is_wanted ? &requests[index].field : 0);
}

void win32_input_method_window_closed(u32 index) {
    requests[index].is_wanted = false;
    if (state.index != index) return;
    ZeroMemory(&state, sizeof(state));
    state.index = INVALID_ID;
}
//END Windows

b8 win32_input_method_message(HWND window, UINT message, WPARAM w_param, LPARAM l_param, LRESULT* out_result) {
    if (!state.window || window != state.window) return false;
    *out_result = 0;
    switch (message) {
        case WM_IME_SETCONTEXT:
            // The text field shows what is composed; the suggestions stay the input method's.
            *out_result = DefWindowProcW(window, message, w_param, l_param & ~(LPARAM)ISC_SHOWUICOMPOSITIONWINDOW);
            return true;
        case WM_IME_STARTCOMPOSITION:
            state.composing = true;
            caret_send();  // some forget it between words
            return true;
        case WM_IME_COMPOSITION:
            // Not for the default handler: it would send the finished text again, as WM_CHAR.
            if (state.enabled && !state.cancelling) composition_changed(l_param);
            return true;
        case WM_IME_ENDCOMPOSITION:
            state.composing = false;
            input_process_composition(0, 0, 0, 0);
            return true;
        case WM_KEYDOWN:
        case WM_KEYUP:
        case WM_SYSKEYDOWN:
        case WM_SYSKEYUP:
            return w_param == VK_PROCESSKEY;  // the input method took the key
        case WM_KILLFOCUS:
            composition_cancel();
            return false;
        default: return false;
    }
}

void win32_input_method_start(HWND window) {
    ZeroMemory(&state, sizeof(state));
    state.window = window;
    win32_input_method_window_opened(0, window);
}

void win32_input_method_stop(void) {
    ZeroMemory(&state, sizeof(state));
}

#endif
