#include "x11_input_method.h"

#if defined(YPLATFORM_LINUX) && !defined(YPLATFORM_ANDROID)

#include <langinfo.h>
#include <locale.h>
#include <stdlib.h>
#include <string.h>

#include "../platform_text_input.h"
#include "core/logger.h"
#include "input/input.h"

//START What the input method calls
static void preedit_clear(X11_INPUT_METHOD* method) {
    method->preedit.length = method->preedit.caret = 0;
    input_process_composition(0, 0, 0, 0);
}

static void preedit_show(X11_INPUT_METHOD* method, u32 selection_start, u32 selection_end) {
    const X11_PREEDIT* preedit = &method->preedit;
    // A cancelled or finished one can still send something.
    if (!method->focused) return;
    input_process_composition(preedit->text, preedit->length, x11_preedit_offset(preedit, selection_start), x11_preedit_offset(preedit, selection_end));
}

static int handle_preedit_start(XIC ic, XPointer data, XPointer call) {
    preedit_clear((X11_INPUT_METHOD*)data);
    return -1;  // any length
}

static void handle_preedit_done(XIC ic, XPointer data, XPointer call) {
    preedit_clear((X11_INPUT_METHOD*)data);
}

static void handle_preedit_draw(XIC ic, XPointer data, XPointer call) {
    X11_INPUT_METHOD* method = (X11_INPUT_METHOD*)data;
    const XIMPreeditDrawCallbackStruct* draw = (const XIMPreeditDrawCallbackStruct*)call;
    if (!draw) return;
    const XIMText* text = draw->text;
    // Without a string only the look changed.
    const b8 has_string = text && !text->encoding_is_wchar && text->string.multi_byte;
    if (!text || has_string) {
        x11_preedit_replace(&method->preedit, (u32)draw->chg_first, (u32)draw->chg_length, has_string ? text->string.multi_byte : 0);
    }
    method->preedit.caret = draw->caret < 0 ? 0 : (u32)draw->caret;

    // The part that is being converted, in Japanese, is shown like a selection. Some mark all of it, which says nothing.
    u32 start = method->preedit.caret, end = start;
    if (text && text->feedback) {
        const XIMFeedback marked = XIMReverse | XIMHighlight;
        u32 first = 0;
        while (first < text->length && !(text->feedback[first] & marked)) ++first;
        u32 last = first;
        while (last < text->length && (text->feedback[last] & marked)) ++last;
        if (last > first && last - first < text->length) {
            start = (u32)draw->chg_first + first;
            end = (u32)draw->chg_first + last;
        }
    }
    preedit_show(method, start, end);
}

static void handle_preedit_caret(XIC ic, XPointer data, XPointer call) {
    X11_INPUT_METHOD* method = (X11_INPUT_METHOD*)data;
    XIMPreeditCaretCallbackStruct* move = (XIMPreeditCaretCallbackStruct*)call;
    if (!move) return;
    u32* caret = &method->preedit.caret;
    switch (move->direction) {
        case XIMAbsolutePosition: *caret = move->position < 0 ? 0 : (u32)move->position; break;
        case XIMForwardChar: ++*caret; break;
        case XIMBackwardChar: *caret -= *caret > 0; break;
        case XIMLineStart: *caret = 0; break;
        case XIMLineEnd: *caret = X11_PREEDIT_MAX; break;
        default: break;
    }
    move->position = (int)*caret;
    preedit_show(method, *caret, *caret);
}

// The input method stopped. Xlib has freed both already.
static void handle_im_destroyed(XIM im, XPointer data, XPointer call) {
    X11_INPUT_METHOD* method = (X11_INPUT_METHOD*)data;
    method->im = 0;
    method->ic = 0;
    method->focused = false;
    method->reopen = true;
    preedit_clear(method);
}

static void handle_im_started(Display* display, XPointer data, XPointer call) {
    ((X11_INPUT_METHOD*)data)->reopen = true;
}
//END What the input method calls

//START Opening
// XIM converts text to the locale's encoding, which has to be UTF-8. Only for characters: numbers keep their dots.
static void locale_prepare(void) {
    if (strcmp(nl_langinfo(CODESET), "UTF-8") == 0) return;
    if (setlocale(LC_CTYPE, "") && strcmp(nl_langinfo(CODESET), "UTF-8") == 0) return;
    setlocale(LC_CTYPE, "C.UTF-8");
}

static b8 context_create(X11_INPUT_METHOD* method, XIMStyle style) {
    XIMCallback start = {(XPointer)method, (XIMProc)handle_preedit_start}, done = {(XPointer)method, (XIMProc)handle_preedit_done};
    XIMCallback draw = {(XPointer)method, (XIMProc)handle_preedit_draw}, caret = {(XPointer)method, (XIMProc)handle_preedit_caret};
    XVaNestedList preedit = 0;
    if (style & XIMPreeditCallbacks) {
        preedit = loader_XVaCreateNestedList(0, XNSpotLocation, &method->spot, XNPreeditStartCallback, &start, XNPreeditDoneCallback, &done,
                                             XNPreeditDrawCallback, &draw, XNPreeditCaretCallback, &caret, NULL);
    }
    method->ic = loader_XCreateIC(method->im, XNInputStyle, style, XNClientWindow, method->window, XNFocusWindow, method->window,
                                  preedit ? XNPreeditAttributes : NULL, preedit, NULL);
    if (preedit) loader_XFree(preedit);
    method->style = method->ic ? style : 0;
    return method->ic != 0;
}

static void input_method_close(X11_INPUT_METHOD* method) {
    if (method->ic) loader_XDestroyIC(method->ic);
    if (method->im) loader_XCloseIM(method->im);
    method->ic = 0;
    method->im = 0;
    method->focused = false;
}

static void input_method_open(X11_INPUT_METHOD* method) {
    method->opened = true;
    locale_prepare();
    loader_XSetLocaleModifiers("");  // the user's, from XMODIFIERS
    method->im = loader_XOpenIM(method->display, 0, 0, 0);
    const b8 is_missing = !method->im;
    if (is_missing) {
        // It isn't running. Xlib's own handles dead keys and Compose meanwhile.
        loader_XSetLocaleModifiers("@im=none");
        method->im = loader_XOpenIM(method->display, 0, 0, 0);
        loader_XSetLocaleModifiers("");
    }

    if (method->im) {
        XIMCallback destroyed = {(XPointer)method, handle_im_destroyed};
        loader_XSetIMValues(method->im, XNDestroyCallback, &destroyed, NULL);

        // Best first: the text field shows what is composed, or the input method's own window does. XIMPreeditPosition is
        // meant for a window at the caret, but it needs a font set, and input methods take the caret without it, too.
        static const XIMStyle wanted[] = {XIMPreeditCallbacks | XIMStatusNothing, XIMPreeditCallbacks | XIMStatusNone,
                                          XIMPreeditNothing | XIMStatusNothing, XIMPreeditNone | XIMStatusNone};
        XIMStyles* styles = 0;
        loader_XGetIMValues(method->im, XNQueryInputStyle, &styles, NULL);
        for (u32 i = 0; styles && !method->ic && i < sizeof(wanted) / sizeof(wanted[0]); ++i) {
            for (u32 k = 0; k < styles->count_styles; ++k) {
                if (styles->supported_styles[k] == wanted[i]) {
                    context_create(method, wanted[i]);
                    break;
                }
            }
        }
        if (styles) loader_XFree(styles);
        if (!method->ic) input_method_close(method);
    }
    if (!method->ic) PRINT_WARNING("X11: no input method could be opened; keys type without one.");

    // Last: when it has started just now, this calls back at once.
    if (is_missing && !method->is_waiting) {
        method->is_waiting = loader_XRegisterIMInstantiateCallback(method->display, 0, 0, 0, handle_im_started, (XPointer)method);
    }
}
//END Opening

//START Text fields
static b8 spot_update(X11_INPUT_METHOD* method) {
    // Below the caret, where the suggestions open.
    const XPoint spot = {(short)method->field.caret_x, (short)(method->field.caret_y + method->field.caret_height)};
    if (spot.x == method->spot.x && spot.y == method->spot.y) return false;
    method->spot = spot;
    return true;
}

static void spot_send(X11_INPUT_METHOD* method) {
    if (method->style & XIMPreeditNone) return;
    XVaNestedList preedit = loader_XVaCreateNestedList(0, XNSpotLocation, &method->spot, NULL);
    loader_XSetICValues(method->ic, XNPreeditAttributes, preedit, NULL);
    loader_XFree(preedit);
}

// Drops what is being composed.
static void context_reset(X11_INPUT_METHOD* method) {
    if (method->focused) {
        method->focused = false;  // what it still draws isn't shown
        char* left = loader_Xutf8ResetIC(method->ic);
        if (left) loader_XFree(left);
        method->focused = method->ic != 0;  // it can stop meanwhile
    }
    preedit_clear(method);
}

// Gives the input method the keys while a text field has focus in a window that has focus.
static void focus_update(X11_INPUT_METHOD* method) {
    const b8 focused = method->ic && method->wanted && method->window_focused;
    if (focused == method->focused) return;
    if (focused) {
        spot_update(method);
        loader_XSetICFocus(method->ic);
        spot_send(method);
        method->focused = true;
    } else {
        context_reset(method);
        if (method->ic) loader_XUnsetICFocus(method->ic);
        method->focused = false;
    }
}

void x11_input_method_set(X11_INPUT_METHOD* method, const PLATFORM_TEXT_INPUT* request) {
    if (!method->display) return;
    // XIM can't say that it's a password, and what is typed there is nobody's business.
    if (request && request->type == PLATFORM_TEXT_INPUT_TYPE_PASSWORD) request = 0;
    const PLATFORM_TEXT_INPUT old = method->field;
    const b8 was_wanted = method->wanted;
    method->wanted = request != 0;
    if (request) {
        method->field = *request;
        if (!method->opened) input_method_open(method);
        if (was_wanted && (old.type != request->type || old.is_multiline != request->is_multiline)) context_reset(method);
        // Not while composing: what the input method draws while XSetICValues waits for its answer, Xlib keeps until it draws
        // again, so the last letter would be missing. The suggestions stay where the word starts.
        if (method->focused && !method->preedit.length && spot_update(method)) spot_send(method);
    }
    focus_update(method);
}

void x11_input_method_cancel(X11_INPUT_METHOD* method) {
    if (method->wanted) context_reset(method);
}

void x11_input_method_window_focus(X11_INPUT_METHOD* method, b8 focused) {
    method->window_focused = focused;
    focus_update(method);
}

void x11_input_method_window_set(X11_INPUT_METHOD* method, Window window) {
    if (!method->display || method->window == window) return;
    x11_input_method_window_focus(method, false);
    method->window = window;
    if (!method->ic) return;
    // It belongs to one window for good.
    const XIMStyle style = method->style;
    loader_XDestroyIC(method->ic);
    method->ic = 0;
    context_create(method, style);
}
//END Text fields

//START Events
b8 x11_input_method_filter(X11_INPUT_METHOD* method, XEvent* event) {
    if (!method->display) return false;
    // Outside of text fields the keys are the game's.
    if ((event->type == KeyPress || event->type == KeyRelease) && !method->focused) return false;
    return loader_XFilterEvent(event, None) != 0;
}

void x11_input_method_type(X11_INPUT_METHOD* method, XKeyEvent* event) {
    if (!method->ic) return;
    char small[256];
    char* text = small;
    KeySym key = 0;
    Status status = 0;
    int length = loader_Xutf8LookupString(method->ic, event, small, sizeof(small) - 1, &key, &status);
    if (status == XBufferOverflow) {
        text = malloc((size_t)length + 1);
        if (!text) return;
        length = loader_Xutf8LookupString(method->ic, event, text, length, &key, &status);
    }
    if (length > 0 && (status == XLookupChars || status == XLookupBoth)) {
        text[length] = 0;
        // First without the composition it came from.
        preedit_clear(method);
        platform_text_type(text);
    }
    if (text != small) free(text);
}

void x11_input_method_update(X11_INPUT_METHOD* method) {
    if (!method->reopen) return;
    method->reopen = false;
    if (method->is_waiting) {
        loader_XUnregisterIMInstantiateCallback(method->display, 0, 0, 0, handle_im_started, (XPointer)method);
        method->is_waiting = false;
    }
    context_reset(method);
    input_method_close(method);
    input_method_open(method);
    focus_update(method);
}

void x11_input_method_start(X11_INPUT_METHOD* method, Display* display, Window window) {
    *method = (X11_INPUT_METHOD){0};
    if (!loader_XOpenIM || !loader_XCloseIM || !loader_XSetLocaleModifiers || !loader_XCreateIC || !loader_XDestroyIC || !loader_XSetICValues ||
        !loader_XGetIMValues || !loader_XSetIMValues || !loader_XSetICFocus || !loader_XUnsetICFocus || !loader_Xutf8LookupString ||
        !loader_Xutf8ResetIC || !loader_XVaCreateNestedList || !loader_XFree || !loader_XFilterEvent || !loader_XRegisterIMInstantiateCallback ||
        !loader_XUnregisterIMInstantiateCallback) {
        return;
    }
    method->display = display;
    method->window = window;
}

void x11_input_method_stop(X11_INPUT_METHOD* method) {
    if (!method->display) return;
    if (method->is_waiting) loader_XUnregisterIMInstantiateCallback(method->display, 0, 0, 0, handle_im_started, (XPointer)method);
    input_method_close(method);
    *method = (X11_INPUT_METHOD){0};
}
//END Events

#endif
