#include "platform/win32_drag_out.h"

#if YPLATFORM_WINDOWS

#include "core/logger.h"
#include "platform/platform_drag_out.h"

#define WIN32_LEAN_AND_MEAN
#define COBJMACROS
#include <windows.h>
#include <ole2.h>
#include <shellapi.h>
#include <shlobj.h>
#include <string.h>

// Written out, as in win32_shell.c.
static const GUID INTERFACE_UNKNOWN = {0x00000000, 0x0000, 0x0000, {0xc0, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x46}};
static const GUID INTERFACE_DATA = {0x0000010e, 0x0000, 0x0000, {0xc0, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x46}};
static const GUID INTERFACE_SOURCE = {0x00000121, 0x0000, 0x0000, {0xc0, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x46}};

static b8 is_same(REFIID a, const GUID* b) {
    return memcmp(a, b, sizeof(GUID)) == 0;
}

// Another program may keep one of these after the drag. They have no memory of their own, so counting isn't needed.
static ULONG STDMETHODCALLTYPE count_nothing(void* self) {
    (void)self;
    return 1;
}

//START What is dragged
static u32 formats_get(FORMATETC out_formats[2]) {
    u32 count = 0, length;
    const FORMATETC format = {.dwAspect = DVASPECT_CONTENT, .lindex = -1, .tymed = TYMED_HGLOBAL};
    if (platform_drag_out_file_count()) {
        out_formats[count] = format;
        out_formats[count++].cfFormat = CF_HDROP;
    }
    if (platform_drag_out_text(&length)) {
        out_formats[count] = format;
        out_formats[count++].cfFormat = CF_UNICODETEXT;
    }
    return count;
}

// size: of what comes before the text, in bytes. units: with every 0.
static HGLOBAL memory_make(size_t size, size_t units, void** out_memory) {
    HGLOBAL handle = GlobalAlloc(GMEM_MOVEABLE | GMEM_ZEROINIT, size + units * sizeof(wchar_t));
    *out_memory = handle ? GlobalLock(handle) : 0;
    return handle;
}

static HGLOBAL files_make(void) {
    size_t units = 1;  // one more 0 ends the list
    for (u32 i = 0; i < platform_drag_out_file_count(); ++i) units += (size_t)MultiByteToWideChar(CP_UTF8, 0, platform_drag_out_file_get(i), -1, 0, 0);
    void* memory;
    HGLOBAL handle = memory_make(sizeof(DROPFILES), units, &memory);
    if (!memory) return handle;
    *(DROPFILES*)memory = (DROPFILES){.pFiles = sizeof(DROPFILES), .fWide = TRUE};
    wchar_t* at = (wchar_t*)((u8*)memory + sizeof(DROPFILES));
    for (u32 i = 0; i < platform_drag_out_file_count(); ++i) {
        const int length = MultiByteToWideChar(CP_UTF8, 0, platform_drag_out_file_get(i), -1, at, (int)units);
        for (int k = 0; k < length; ++k) if (at[k] == L'/') at[k] = L'\\';
        at += length;
        units -= (size_t)length;
    }
    GlobalUnlock(handle);
    return handle;
}

// Windows ends lines with two characters.
static HGLOBAL text_make(void) {
    u32 length;
    const char* text = platform_drag_out_text(&length);
    size_t lines = 0;
    for (u32 i = 0; i < length; ++i) lines += text[i] == '\n' && (!i || text[i - 1] != '\r');
    const int units = MultiByteToWideChar(CP_UTF8, 0, text, (int)length, 0, 0);
    void* memory;
    HGLOBAL handle = memory_make(0, (size_t)units + lines + 1, &memory);
    if (!memory) return handle;
    wchar_t *to = memory, *from = to + lines;  // it moves forward from here
    MultiByteToWideChar(CP_UTF8, 0, text, (int)length, from, units);
    wchar_t before = 0;
    for (int i = 0; i < units; ++i) {
        const wchar_t unit = from[i];
        if (unit == L'\n' && before != L'\r') *to++ = L'\r';
        *to++ = before = unit;
    }
    *to = 0;
    GlobalUnlock(handle);
    return handle;
}

static HRESULT STDMETHODCALLTYPE data_query(IDataObject* self, REFIID id, void** out) {
    const b8 has_it = is_same(id, &INTERFACE_UNKNOWN) || is_same(id, &INTERFACE_DATA);
    *out = has_it ? self : 0;
    return has_it ? S_OK : E_NOINTERFACE;
}
static HRESULT STDMETHODCALLTYPE data_has(IDataObject* self, FORMATETC* wanted) {
    (void)self;
    FORMATETC formats[2];
    const u32 count = formats_get(formats);
    for (u32 i = 0; i < count; ++i) {
        if (wanted->cfFormat == formats[i].cfFormat && (wanted->tymed & TYMED_HGLOBAL) && wanted->dwAspect == DVASPECT_CONTENT) return S_OK;
    }
    return DV_E_FORMATETC;
}
static HRESULT STDMETHODCALLTYPE data_get(IDataObject* self, FORMATETC* wanted, STGMEDIUM* out) {
    *out = (STGMEDIUM){0};
    const HRESULT result = data_has(self, wanted);
    if (FAILED(result)) return result;
    out->tymed = TYMED_HGLOBAL;
    out->hGlobal = wanted->cfFormat == CF_HDROP ? files_make() : text_make();
    return out->hGlobal ? S_OK : E_OUTOFMEMORY;
}
static HRESULT STDMETHODCALLTYPE data_get_here(IDataObject* self, FORMATETC* wanted, STGMEDIUM* out) {
    (void)self, (void)wanted, (void)out;
    return E_NOTIMPL;
}
static HRESULT STDMETHODCALLTYPE data_canonical(IDataObject* self, FORMATETC* wanted, FORMATETC* out) {
    (void)self;
    *out = *wanted;
    out->ptd = 0;
    return DATA_S_SAMEFORMATETC;
}
static HRESULT STDMETHODCALLTYPE data_set(IDataObject* self, FORMATETC* format, STGMEDIUM* medium, BOOL is_theirs) {
    (void)self, (void)format, (void)medium, (void)is_theirs;
    return E_NOTIMPL;
}
static HRESULT STDMETHODCALLTYPE data_formats(IDataObject* self, DWORD direction, IEnumFORMATETC** out) {
    (void)self;
    *out = 0;
    FORMATETC formats[2];
    const u32 count = formats_get(formats);
    return direction == DATADIR_GET ? SHCreateStdEnumFmtEtc(count, formats, out) : E_NOTIMPL;
}
static HRESULT STDMETHODCALLTYPE data_advise(IDataObject* self, FORMATETC* format, DWORD flags, IAdviseSink* sink, DWORD* out) {
    (void)self, (void)format, (void)flags, (void)sink, (void)out;
    return OLE_E_ADVISENOTSUPPORTED;
}
static HRESULT STDMETHODCALLTYPE data_unadvise(IDataObject* self, DWORD connection) {
    (void)self, (void)connection;
    return OLE_E_ADVISENOTSUPPORTED;
}
static HRESULT STDMETHODCALLTYPE data_advises(IDataObject* self, IEnumSTATDATA** out) {
    (void)self;
    *out = 0;
    return OLE_E_ADVISENOTSUPPORTED;
}
static IDataObjectVtbl data_functions = {
    data_query, (ULONG(STDMETHODCALLTYPE*)(IDataObject*))count_nothing, (ULONG(STDMETHODCALLTYPE*)(IDataObject*))count_nothing,
    data_get, data_get_here, data_has, data_canonical, data_set, data_formats, data_advise, data_unadvise, data_advises,
};
//END What is dragged

//START How it goes on
static struct {
    b8 (*follow)(void);
    b8 (*is_cancelled)(void);
    b8 is_here;  // over one of the program's windows
    b8 was_dropped_here;
} drag;

static HRESULT STDMETHODCALLTYPE source_query(IDropSource* self, REFIID id, void** out) {
    const b8 has_it = is_same(id, &INTERFACE_UNKNOWN) || is_same(id, &INTERFACE_SOURCE);
    *out = has_it ? self : 0;
    return has_it ? S_OK : E_NOINTERFACE;
}
static HRESULT STDMETHODCALLTYPE source_continue(IDropSource* self, BOOL escape_pressed, DWORD keys) {
    (void)self;
    drag.is_here = drag.follow();
    if (escape_pressed || (keys & MK_RBUTTON) || drag.is_cancelled()) return DRAGDROP_S_CANCEL;
    if (keys & MK_LBUTTON) return S_OK;
    drag.was_dropped_here = drag.is_here;
    return drag.is_here ? DRAGDROP_S_CANCEL : DRAGDROP_S_DROP;
}
static HRESULT STDMETHODCALLTYPE source_feedback(IDropSource* self, DWORD effect) {
    (void)self, (void)effect;
    drag.is_here = drag.follow();
    if (!drag.is_here) return DRAGDROP_S_USEDEFAULTCURSORS;
    SetCursor(LoadCursorW(0, (LPCWSTR)IDC_ARROW));  // OLE thinks that it can't be dropped here
    return S_OK;
}
static IDropSourceVtbl source_functions = {
    source_query, (ULONG(STDMETHODCALLTYPE*)(IDropSource*))count_nothing, (ULONG(STDMETHODCALLTYPE*)(IDropSource*))count_nothing,
    source_continue, source_feedback,
};
//END How it goes on

E_WIN32_DRAG_END win32_drag_out_run(b8 (*follow)(void), b8 (*is_cancelled)(void)) {
    static IDataObject data = {&data_functions};
    static IDropSource source = {&source_functions};
    // Only now, so that a program that drags nothing out doesn't pay for it.
    static b8 has_ole = false;
    if (!has_ole) has_ole = SUCCEEDED(OleInitialize(0));
    if (!has_ole) {
        PRINT_WARNING("Windows: nothing can be dragged to other programs, because this thread uses COM in another way.");
        return WIN32_DRAG_CANCELLED;
    }
    drag.follow = follow;
    drag.is_cancelled = is_cancelled;
    drag.is_here = drag.was_dropped_here = false;
    DWORD effect = DROPEFFECT_NONE;
    const HRESULT result = DoDragDrop(&data, &source, DROPEFFECT_COPY, &effect);
    // OLE stays: the other program may still read it.
    if (drag.was_dropped_here) return WIN32_DRAG_DROPPED_HERE;
    return result == DRAGDROP_S_DROP && (effect & DROPEFFECT_COPY) ? WIN32_DRAG_COPIED : WIN32_DRAG_CANCELLED;
}
#endif
