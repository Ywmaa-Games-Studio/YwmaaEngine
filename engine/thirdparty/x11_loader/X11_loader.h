/* clang-format off */
#pragma once

#include <X11/Xlib.h>
#include <X11/Xutil.h>
#include <X11/keysym.h>
// The Xkb extension provides improved keyboard support
#include <X11/XKBlib.h>
// Pens, touch, touchpad gestures and fine scrolling
#include <X11/extensions/XInput2.h>
/* #include <xkbcommon/xkbcommon.h> */
#include <xcb/xcb.h>


/* #include <X11/Xatom.h>
#include <X11/Xresource.h>
#include <X11/Xcursor/Xcursor.h>
// The XRandR extension provides mode setting and gamma control
#include <X11/extensions/Xrandr.h>

// The Xinerama extension provides legacy monitor indices
#include <X11/extensions/Xinerama.h>

// The XInput extension provides raw mouse motion input
#include <X11/extensions/XInput2.h>

// The Shape extension provides custom window shapes
#include <X11/extensions/shape.h> */

typedef Display* (* PFN_XOpenDisplay)(const char*);
typedef Cursor (* PFN_XCreateFontCursor)(Display*,unsigned int);
typedef int (* PFN_XDefineCursor)(Display*,Window,Cursor);
typedef int (* PFN_XFlush)(Display*);
typedef Pixmap (* PFN_XCreateBitmapFromData)(Display*,Drawable,const char*,unsigned int,unsigned int);
typedef Cursor (* PFN_XCreatePixmapCursor)(Display*,Pixmap,Pixmap,XColor*,XColor*,unsigned int,unsigned int);
typedef int (* PFN_XFreePixmap)(Display*,Pixmap);
// The picture that follows a drag
typedef Bool (* PFN_XQueryPointer)(Display*,Window,Window*,Window*,int*,int*,int*,int*,unsigned int*);
typedef Bool (* PFN_XTranslateCoordinates)(Display*,Window,Window,int,int,int*,int*,Window*);
typedef Status (* PFN_XMatchVisualInfo)(Display*,int,int,int,XVisualInfo*);
typedef Colormap (* PFN_XCreateColormap)(Display*,Window,Visual*,int);
typedef int (* PFN_XFreeColormap)(Display*,Colormap);
typedef Window (* PFN_XCreateWindow)(Display*,Window,int,int,unsigned int,unsigned int,unsigned int,int,unsigned int,Visual*,unsigned long,XSetWindowAttributes*);
typedef int (* PFN_XDestroyWindow)(Display*,Window);
typedef int (* PFN_XMapRaised)(Display*,Window);
typedef int (* PFN_XMoveWindow)(Display*,Window,int,int);
typedef int (* PFN_XGrabKeyboard)(Display*,Window,Bool,int,int,Time);
typedef int (* PFN_XSelectInput)(Display*,Window,long);
typedef int (* PFN_XUngrabKeyboard)(Display*,Time);
typedef Pixmap (* PFN_XCreatePixmap)(Display*,Drawable,unsigned int,unsigned int,unsigned int);
typedef GC (* PFN_XCreateGC)(Display*,Drawable,unsigned long,XGCValues*);
typedef int (* PFN_XFreeGC)(Display*,GC);
typedef int (* PFN_XPutImage)(Display*,Drawable,GC,XImage*,int,int,int,int,unsigned int,unsigned int);
typedef Status (* PFN_XInitImage)(XImage*);

// Events and input methods
typedef int (* PFN_XPending_live)(Display*);
typedef int (* PFN_XNextEvent_live)(Display*, XEvent*);
typedef Bool (* PFN_XFilterEvent_live)(XEvent*, Window);
typedef XErrorHandler (* PFN_XSetErrorHandler_live)(XErrorHandler);
typedef int (* PFN_XFree_live)(void*);
typedef char* (* PFN_XSetLocaleModifiers_live)(const char*);
typedef XIM (* PFN_XOpenIM_live)(Display*, struct _XrmHashBucketRec*, char*, char*);
typedef Status (* PFN_XCloseIM_live)(XIM);
typedef char* (* PFN_XGetIMValues_live)(XIM, ...);
typedef char* (* PFN_XSetIMValues_live)(XIM, ...);
typedef XIC (* PFN_XCreateIC_live)(XIM, ...);
typedef void (* PFN_XDestroyIC_live)(XIC);
typedef char* (* PFN_XSetICValues_live)(XIC, ...);
typedef void (* PFN_XSetICFocus_live)(XIC);
typedef void (* PFN_XUnsetICFocus_live)(XIC);
typedef char* (* PFN_Xutf8ResetIC_live)(XIC);
typedef int (* PFN_Xutf8LookupString_live)(XIC, XKeyPressedEvent*, char*, int, KeySym*, Status*);
typedef XVaNestedList (* PFN_XVaCreateNestedList_live)(int, ...);
typedef Bool (* PFN_XRegisterIMInstantiateCallback_live)(Display*, struct _XrmHashBucketRec*, char*, char*, XIDProc, XPointer);
typedef Bool (* PFN_XUnregisterIMInstantiateCallback_live)(Display*, struct _XrmHashBucketRec*, char*, char*, XIDProc, XPointer);

/* typedef XID GLXWindow;
typedef XID GLXDrawable;
typedef struct __GLXFBConfig* GLXFBConfig;
typedef struct __GLXcontext* GLXContext;
typedef void (*__GLXextproc)(void);
typedef XClassHint* (* PFN_XAllocClassHint)(void);
typedef XSizeHints* (* PFN_XAllocSizeHints)(void);
typedef XWMHints* (* PFN_XAllocWMHints)(void);
typedef int (* PFN_XChangeProperty)(Display*,Window,Atom,Atom,int,int,const unsigned char*,int);
typedef int (* PFN_XChangeWindowAttributes)(Display*,Window,unsigned long,XSetWindowAttributes*);
typedef Bool (* PFN_XCheckIfEvent)(Display*,XEvent*,Bool(*)(Display*,XEvent*,XPointer),XPointer);
typedef Bool (* PFN_XCheckTypedWindowEvent)(Display*,Window,int,XEvent*);
typedef int (* PFN_XCloseDisplay)(Display*);
typedef Status (* PFN_XCloseIM)(XIM);
typedef int (* PFN_XConvertSelection)(Display*,Atom,Atom,Atom,Window,Time);
typedef Colormap (* PFN_XCreateColormap)(Display*,Window,Visual*,int);
typedef Cursor (* PFN_XCreateFontCursor)(Display*,unsigned int);
typedef XIC (* PFN_XCreateIC)(XIM,...);
typedef Region (* PFN_XCreateRegion)(void);
typedef Window (* PFN_XCreateWindow)(Display*,Window,int,int,unsigned int,unsigned int,unsigned int,int,unsigned int,Visual*,unsigned long,XSetWindowAttributes*);
typedef int (* PFN_XDefineCursor)(Display*,Window,Cursor);
typedef int (* PFN_XDeleteContext)(Display*,XID,XContext);
typedef int (* PFN_XDeleteProperty)(Display*,Window,Atom);
typedef void (* PFN_XDestroyIC)(XIC);
typedef int (* PFN_XDestroyRegion)(Region);
typedef int (* PFN_XDestroyWindow)(Display*,Window);
typedef int (* PFN_XDisplayKeycodes)(Display*,int*,int*);
typedef int (* PFN_XEventsQueued)(Display*,int);
typedef Bool (* PFN_XFilterEvent)(XEvent*,Window);
typedef int (* PFN_XFindContext)(Display*,XID,XContext,XPointer*);
typedef int (* PFN_XFlush)(Display*);
typedef int (* PFN_XFree)(void*);
typedef int (* PFN_XFreeColormap)(Display*,Colormap);
typedef int (* PFN_XFreeCursor)(Display*,Cursor);
typedef void (* PFN_XFreeEventData)(Display*,XGenericEventCookie*);
typedef int (* PFN_XGetErrorText)(Display*,int,char*,int);
typedef Bool (* PFN_XGetEventData)(Display*,XGenericEventCookie*);
typedef char* (* PFN_XGetICValues)(XIC,...);
typedef char* (* PFN_XGetIMValues)(XIM,...);
typedef int (* PFN_XGetInputFocus)(Display*,Window*,int*);
typedef KeySym* (* PFN_XGetKeyboardMapping)(Display*,KeyCode,int,int*);
typedef int (* PFN_XGetScreenSaver)(Display*,int*,int*,int*,int*);
typedef Window (* PFN_XGetSelectionOwner)(Display*,Atom);
typedef XVisualInfo* (* PFN_XGetVisualInfo)(Display*,long,XVisualInfo*,int*);
typedef Status (* PFN_XGetWMNormalHints)(Display*,Window,XSizeHints*,long*);
typedef Status (* PFN_XGetWindowAttributes)(Display*,Window,XWindowAttributes*);
typedef int (* PFN_XGetWindowProperty)(Display*,Window,Atom,long,long,Bool,Atom,Atom*,int*,unsigned long*,unsigned long*,unsigned char**);
typedef int (* PFN_XGrabPointer)(Display*,Window,Bool,unsigned int,int,int,Window,Cursor,Time);
typedef Status (* PFN_XIconifyWindow)(Display*,Window,int);
typedef Status (* PFN_XInitThreads)(void);
typedef Atom (* PFN_XInternAtom)(Display*,const char*,Bool);
typedef int (* PFN_XLookupString)(XKeyEvent*,char*,int,KeySym*,XComposeStatus*);
typedef int (* PFN_XMapRaised)(Display*,Window);
typedef int (* PFN_XMapWindow)(Display*,Window);
typedef int (* PFN_XMoveResizeWindow)(Display*,Window,int,int,unsigned int,unsigned int);
typedef int (* PFN_XMoveWindow)(Display*,Window,int,int);
typedef int (* PFN_XNextEvent)(Display*,XEvent*);
typedef XIM (* PFN_XOpenIM)(Display*,XrmDatabase*,char*,char*);
typedef int (* PFN_XPeekEvent)(Display*,XEvent*);
typedef int (* PFN_XPending)(Display*);
typedef Bool (* PFN_XQueryExtension)(Display*,const char*,int*,int*,int*);
typedef Bool (* PFN_XQueryPointer)(Display*,Window,Window*,Window*,int*,int*,int*,int*,unsigned int*);
typedef int (* PFN_XRaiseWindow)(Display*,Window);
typedef Bool (* PFN_XRegisterIMInstantiateCallback)(Display*,void*,char*,char*,XIDProc,XPointer);
typedef int (* PFN_XResizeWindow)(Display*,Window,unsigned int,unsigned int);
typedef char* (* PFN_XResourceManagerString)(Display*);
typedef int (* PFN_XSaveContext)(Display*,XID,XContext,const char*);
typedef Status (* PFN_XSendEvent)(Display*,Window,Bool,long,XEvent*);
typedef int (* PFN_XSetClassHint)(Display*,Window,XClassHint*);
typedef XErrorHandler (* PFN_XSetErrorHandler)(XErrorHandler);
typedef void (* PFN_XSetICFocus)(XIC);
typedef char* (* PFN_XSetIMValues)(XIM,...);
typedef int (* PFN_XSetInputFocus)(Display*,Window,int,Time);
typedef char* (* PFN_XSetLocaleModifiers)(const char*);
typedef int (* PFN_XSetScreenSaver)(Display*,int,int,int,int);
typedef int (* PFN_XSetSelectionOwner)(Display*,Atom,Window,Time);
typedef int (* PFN_XSetWMHints)(Display*,Window,XWMHints*);
typedef void (* PFN_XSetWMNormalHints)(Display*,Window,XSizeHints*);
typedef Status (* PFN_XSetWMProtocols)(Display*,Window,Atom*,int);
typedef Bool (* PFN_XSupportsLocale)(void);
typedef int (* PFN_XSync)(Display*,Bool);
typedef Bool (* PFN_XTranslateCoordinates)(Display*,Window,Window,int,int,int*,int*,Window*);
typedef int (* PFN_XUndefineCursor)(Display*,Window);
typedef int (* PFN_XUngrabPointer)(Display*,Time);
typedef int (* PFN_XUnmapWindow)(Display*,Window);
typedef void (* PFN_XUnsetICFocus)(XIC);
typedef VisualID (* PFN_XVisualIDFromVisual)(Visual*);
typedef int (* PFN_XWarpPointer)(Display*,Window,Window,int,int,unsigned int,unsigned int,int,int);
typedef void (* PFN_XkbFreeKeyboard)(XkbDescPtr,unsigned int,Bool);
typedef void (* PFN_XkbFreeNames)(XkbDescPtr,unsigned int,Bool);
typedef XkbDescPtr (* PFN_XkbGetMap)(Display*,unsigned int,unsigned int);
typedef Status (* PFN_XkbGetNames)(Display*,unsigned int,XkbDescPtr);
typedef Status (* PFN_XkbGetState)(Display*,unsigned int,XkbStatePtr);
typedef KeySym (* PFN_XkbKeycodeToKeysym)(Display*,KeyCode,int,int);
typedef Bool (* PFN_XkbQueryExtension)(Display*,int*,int*,int*,int*,int*);
typedef Bool (* PFN_XkbSelectEventDetails)(Display*,unsigned int,unsigned int,unsigned long,unsigned long);
typedef Bool (* PFN_XkbSetDetectableAutoRepeat)(Display*,Bool,Bool*);
typedef void (* PFN_XrmDestroyDatabase)(XrmDatabase);
typedef Bool (* PFN_XrmGetResource)(XrmDatabase,const char*,const char*,char**,XrmValue*);
typedef XrmDatabase (* PFN_XrmGetStringDatabase)(const char*);
typedef void (* PFN_XrmInitialize)(void);
typedef XrmQuark (* PFN_XrmUniqueQuark)(void);
typedef Bool (* PFN_XUnregisterIMInstantiateCallback)(Display*,void*,char*,char*,XIDProc,XPointer);
typedef int (* PFN_Xutf8LookupString)(XIC,XKeyPressedEvent*,char*,int,KeySym*,Status*);
typedef void (* PFN_Xutf8SetWMProperties)(Display*,Window,const char*,const char*,char**,int,XSizeHints*,XWMHints*,XClassHint*);
 */

/* typedef XRRCrtcGamma* (* PFN_XRRAllocGamma)(int);
typedef void (* PFN_XRRFreeCrtcInfo)(XRRCrtcInfo*);
typedef void (* PFN_XRRFreeGamma)(XRRCrtcGamma*);
typedef void (* PFN_XRRFreeOutputInfo)(XRROutputInfo*);
typedef void (* PFN_XRRFreeScreenResources)(XRRScreenResources*);
typedef XRRCrtcGamma* (* PFN_XRRGetCrtcGamma)(Display*,RRCrtc);
typedef int (* PFN_XRRGetCrtcGammaSize)(Display*,RRCrtc);
typedef XRRCrtcInfo* (* PFN_XRRGetCrtcInfo) (Display*,XRRScreenResources*,RRCrtc);
typedef XRROutputInfo* (* PFN_XRRGetOutputInfo)(Display*,XRRScreenResources*,RROutput);
typedef RROutput (* PFN_XRRGetOutputPrimary)(Display*,Window);
typedef XRRScreenResources* (* PFN_XRRGetScreenResourcesCurrent)(Display*,Window);
typedef Bool (* PFN_XRRQueryExtension)(Display*,int*,int*);
typedef Status (* PFN_XRRQueryVersion)(Display*,int*,int*);
typedef void (* PFN_XRRSelectInput)(Display*,Window,int);
typedef Status (* PFN_XRRSetCrtcConfig)(Display*,XRRScreenResources*,RRCrtc,Time,int,int,RRMode,Rotation,RROutput*,int);
typedef void (* PFN_XRRSetCrtcGamma)(Display*,RRCrtc,XRRCrtcGamma*);
typedef int (* PFN_XRRUpdateConfiguration)(XEvent*);

typedef XcursorImage* (* PFN_XcursorImageCreate)(int,int);
typedef void (* PFN_XcursorImageDestroy)(XcursorImage*);
typedef Cursor (* PFN_XcursorImageLoadCursor)(Display*,const XcursorImage*);
typedef char* (* PFN_XcursorGetTheme)(Display*);
typedef int (* PFN_XcursorGetDefaultSize)(Display*);
typedef XcursorImage* (* PFN_XcursorLibraryLoadImage)(const char*,const char*,int);

typedef Bool (* PFN_XineramaIsActive)(Display*);
typedef Bool (* PFN_XineramaQueryExtension)(Display*,int*,int*);
typedef XineramaScreenInfo* (* PFN_XineramaQueryScreens)(Display*,int*); */
typedef KeySym (* PFN_XkbKeycodeToKeysym)(Display*,KeyCode,int,int);
typedef	Bool (* PFN_XkbLookupKeySym)(Display*, KeyCode, unsigned int, unsigned int*, KeySym*);

//xcb_connection_t *XGetXCBConnection(Display *dpy);
typedef xcb_connection_t* (* PFN_XGetXCBConnection)(Display*);
//int xcb_connection_has_error(xcb_connection_t *c);
typedef int (* PFN_xcb_connection_has_error)(xcb_connection_t*);
typedef void (* PFN_xcb_screen_next)(xcb_screen_iterator_t*);
typedef const xcb_setup_t* (* PFN_xcb_get_setup)(const xcb_connection_t*);
typedef xcb_screen_iterator_t (* PFN_xcb_setup_roots_iterator)(const xcb_setup_t*);
typedef uint32_t (* PFN_xcb_generate_id)(xcb_connection_t*);
typedef xcb_void_cookie_t (* PFN_xcb_create_window) (xcb_connection_t*, uint8_t, xcb_window_t, xcb_window_t, int16_t, int16_t, uint16_t, uint16_t, uint16_t, uint16_t, xcb_visualid_t, uint32_t, const void*);
typedef xcb_void_cookie_t (* PFN_xcb_change_property) (xcb_connection_t*, uint8_t, xcb_window_t, xcb_atom_t, xcb_atom_t, uint8_t, uint32_t, const void*);
typedef xcb_intern_atom_cookie_t (* PFN_xcb_intern_atom) (xcb_connection_t*, uint8_t , uint16_t , const char* );
typedef xcb_intern_atom_reply_t* (* PFN_xcb_intern_atom_reply) (xcb_connection_t*, xcb_intern_atom_cookie_t, xcb_generic_error_t**);
typedef xcb_void_cookie_t (* PFN_xcb_map_window) (xcb_connection_t*, xcb_window_t);
typedef xcb_void_cookie_t (* PFN_xcb_destroy_window) (xcb_connection_t*, xcb_window_t);
typedef xcb_void_cookie_t (* PFN_xcb_configure_window) (xcb_connection_t*, xcb_window_t, uint16_t, const void*);
typedef int (* PFN_xcb_flush) (xcb_connection_t*);

// Keyboard: report held keys once, not as release/press pairs.
typedef Bool (* PFN_XkbSetDetectableAutoRepeat_live)(Display*, Bool, Bool*);

// XInput 2. The functions from libXi are 0 without it, and XIGrabPinchGestureBegin before its version 1.8.
typedef Bool (* PFN_XQueryExtension_live)(Display*, const char*, int*, int*, int*);
typedef Bool (* PFN_XGetEventData_live)(Display*, XGenericEventCookie*);
typedef void (* PFN_XFreeEventData_live)(Display*, XGenericEventCookie*);
typedef Atom (* PFN_XInternAtom_live)(Display*, const char*, Bool);
typedef Status (* PFN_XIQueryVersion_live)(Display*, int*, int*);
typedef int (* PFN_XISelectEvents_live)(Display*, Window, XIEventMask*, int);
typedef XIDeviceInfo* (* PFN_XIQueryDevice_live)(Display*, int, int*);
typedef void (* PFN_XIFreeDeviceInfo_live)(XIDeviceInfo*);
typedef Status (* PFN_XIGetClientPointer_live)(Display*, Window, int*);
typedef Status (* PFN_XIGrabDevice_live)(Display*, int, Window, Time, Cursor, int, int, Bool, XIEventMask*);
typedef Status (* PFN_XIUngrabDevice_live)(Display*, int, Time);
typedef Status (* PFN_XIAllowTouchEvents_live)(Display*, int, unsigned int, Window, int);
typedef int (* PFN_XIGrabPinchGestureBegin_live)(Display*, int, Window, int, int, Bool, XIEventMask*, int, XIGrabModifiers*);

// Clipboard (selections)
typedef xcb_void_cookie_t (* PFN_xcb_set_selection_owner)(xcb_connection_t*, xcb_window_t, xcb_atom_t, xcb_timestamp_t);
typedef xcb_void_cookie_t (* PFN_xcb_convert_selection)(xcb_connection_t*, xcb_window_t, xcb_atom_t, xcb_atom_t, xcb_atom_t, xcb_timestamp_t);
typedef xcb_void_cookie_t (* PFN_xcb_send_event)(xcb_connection_t*, uint8_t, xcb_window_t, uint32_t, const char*);
typedef xcb_get_property_cookie_t (* PFN_xcb_get_property)(xcb_connection_t*, uint8_t, xcb_window_t, xcb_atom_t, xcb_atom_t, uint32_t, uint32_t);
typedef xcb_get_property_reply_t* (* PFN_xcb_get_property_reply)(xcb_connection_t*, xcb_get_property_cookie_t, xcb_generic_error_t**);
typedef void* (* PFN_xcb_get_property_value)(const xcb_get_property_reply_t*);
typedef int (* PFN_xcb_get_property_value_length)(const xcb_get_property_reply_t*);

// Locking the mouse
typedef xcb_grab_pointer_cookie_t (* PFN_xcb_grab_pointer)(xcb_connection_t*, uint8_t, xcb_window_t, uint16_t, uint8_t, uint8_t, xcb_window_t, xcb_cursor_t, xcb_timestamp_t);
typedef xcb_grab_pointer_reply_t* (* PFN_xcb_grab_pointer_reply)(xcb_connection_t*, xcb_grab_pointer_cookie_t, xcb_generic_error_t**);
typedef xcb_void_cookie_t (* PFN_xcb_ungrab_pointer)(xcb_connection_t*, xcb_timestamp_t);
typedef xcb_translate_coordinates_cookie_t (* PFN_xcb_translate_coordinates)(xcb_connection_t*, xcb_window_t, xcb_window_t, int16_t, int16_t);
typedef xcb_translate_coordinates_reply_t* (* PFN_xcb_translate_coordinates_reply)(xcb_connection_t*, xcb_translate_coordinates_cookie_t, xcb_generic_error_t**);
typedef xcb_void_cookie_t (* PFN_xcb_warp_pointer)(xcb_connection_t*, xcb_window_t, xcb_window_t, int16_t, int16_t, uint16_t, uint16_t, int16_t, int16_t);


/* typedef Bool (* PFN_XF86VidModeQueryExtension)(Display*,int*,int*);
typedef Bool (* PFN_XF86VidModeGetGammaRamp)(Display*,int,int,unsigned short*,unsigned short*,unsigned short*);
typedef Bool (* PFN_XF86VidModeSetGammaRamp)(Display*,int,int,unsigned short*,unsigned short*,unsigned short*);
typedef Bool (* PFN_XF86VidModeGetGammaRampSize)(Display*,int,int*);

typedef Status (* PFN_XIQueryVersion)(Display*,int*,int*);
typedef int (* PFN_XISelectEvents)(Display*,Window,XIEventMask*,int);

typedef Bool (* PFN_XRenderQueryExtension)(Display*,int*,int*);
typedef Status (* PFN_XRenderQueryVersion)(Display*dpy,int*,int*);
typedef XRenderPictFormat* (* PFN_XRenderFindVisualFormat)(Display*,Visual const*);

typedef Bool (* PFN_XShapeQueryExtension)(Display*,int*,int*);
typedef Status (* PFN_XShapeQueryVersion)(Display*dpy,int*,int*);
typedef void (* PFN_XShapeCombineRegion)(Display*,Window,int,int,int,Region,int);
typedef void (* PFN_XShapeCombineMask)(Display*,Window,int,int,int,Pixmap,int);

typedef int (*PFNGLXGETFBCONFIGATTRIBPROC)(Display*,GLXFBConfig,int,int*);
typedef const char* (*PFNGLXGETCLIENTSTRINGPROC)(Display*,int);
typedef Bool (*PFNGLXQUERYEXTENSIONPROC)(Display*,int*,int*);
typedef Bool (*PFNGLXQUERYVERSIONPROC)(Display*,int*,int*);
typedef void (*PFNGLXDESTROYCONTEXTPROC)(Display*,GLXContext);
typedef Bool (*PFNGLXMAKECURRENTPROC)(Display*,GLXDrawable,GLXContext);
typedef void (*PFNGLXSWAPBUFFERSPROC)(Display*,GLXDrawable);
typedef const char* (*PFNGLXQUERYEXTENSIONSSTRINGPROC)(Display*,int);
typedef GLXFBConfig* (*PFNGLXGETFBCONFIGSPROC)(Display*,int,int*);
typedef GLXContext (*PFNGLXCREATENEWCONTEXTPROC)(Display*,GLXFBConfig,int,GLXContext,Bool);
typedef void (*PFNGLXSWAPINTERVALEXTPROC)(Display*,GLXDrawable,int);
typedef XVisualInfo* (*PFNGLXGETVISUALFROMFBCONFIGPROC)(Display*,GLXFBConfig);
typedef GLXWindow (*PFNGLXCREATEWINDOWPROC)(Display*,GLXFBConfig,Window,const int*);
typedef void (*PFNGLXDESTROYWINDOWPROC)(Display*,GLXWindow);

typedef int (*PFNGLXSWAPINTERVALMESAPROC)(int);
typedef int (*PFNGLXSWAPINTERVALSGIPROC)(int);
typedef GLXContext (*PFNGLXCREATECONTEXTATTRIBSARBPROC)(Display*,GLXFBConfig,GLXContext,Bool,const int*); */

#if defined(__GNUC__)
#    define X11_DISABLE_GCC_PEDANTIC_WARNINGS \
		_Pragma("GCC diagnostic push") \
		_Pragma("GCC diagnostic ignored \"-Wpedantic\"")
#    define X11_RESTORE_GCC_PEDANTIC_WARNINGS \
		_Pragma("GCC diagnostic pop")
#else
#    define X11_DISABLE_GCC_PEDANTIC_WARNINGS
#    define X11_RESTORE_GCC_PEDANTIC_WARNINGS
#endif

/**
 * Initialize library by loading x11 loader; call this function before creating the x11 stuff.
 */
int x11_initialize(void);

/**
 * Finalize library by unloading X11 loader and resetting global symbols to NULL.
 *
 * This function does not need to be called on process exit (as loader will be unloaded automatically) or if x11_initialize failed.
 * In general this function is optional to call but may be useful in rare cases eg if x11 needs to be reinitialized multiple times.
 */
void x11_finalize(void);

extern PFN_XOpenDisplay loader_XOpenDisplay;
extern PFN_XCreateFontCursor loader_XCreateFontCursor;
extern PFN_XDefineCursor loader_XDefineCursor;
extern PFN_XFlush loader_XFlush;
extern PFN_XCreateBitmapFromData loader_XCreateBitmapFromData;
extern PFN_XCreatePixmapCursor loader_XCreatePixmapCursor;
extern PFN_XFreePixmap loader_XFreePixmap;
extern PFN_XQueryPointer loader_XQueryPointer;
extern PFN_XGrabKeyboard loader_XGrabKeyboard;
extern PFN_XSelectInput loader_XSelectInput;
extern PFN_XUngrabKeyboard loader_XUngrabKeyboard;
extern PFN_XTranslateCoordinates loader_XTranslateCoordinates;
extern PFN_XMatchVisualInfo loader_XMatchVisualInfo;
extern PFN_XCreateColormap loader_XCreateColormap;
extern PFN_XFreeColormap loader_XFreeColormap;
extern PFN_XCreateWindow loader_XCreateWindow;
extern PFN_XDestroyWindow loader_XDestroyWindow;
extern PFN_XMapRaised loader_XMapRaised;
extern PFN_XMoveWindow loader_XMoveWindow;
extern PFN_XCreatePixmap loader_XCreatePixmap;
extern PFN_XCreateGC loader_XCreateGC;
extern PFN_XFreeGC loader_XFreeGC;
extern PFN_XPutImage loader_XPutImage;
extern PFN_XInitImage loader_XInitImage;

extern PFN_XPending_live loader_XPending;
extern PFN_XNextEvent_live loader_XNextEvent;
extern PFN_XFilterEvent_live loader_XFilterEvent;
extern PFN_XSetErrorHandler_live loader_XSetErrorHandler;
extern PFN_XFree_live loader_XFree;
extern PFN_XSetLocaleModifiers_live loader_XSetLocaleModifiers;
extern PFN_XOpenIM_live loader_XOpenIM;
extern PFN_XCloseIM_live loader_XCloseIM;
extern PFN_XGetIMValues_live loader_XGetIMValues;
extern PFN_XSetIMValues_live loader_XSetIMValues;
extern PFN_XCreateIC_live loader_XCreateIC;
extern PFN_XDestroyIC_live loader_XDestroyIC;
extern PFN_XSetICValues_live loader_XSetICValues;
extern PFN_XSetICFocus_live loader_XSetICFocus;
extern PFN_XUnsetICFocus_live loader_XUnsetICFocus;
extern PFN_Xutf8ResetIC_live loader_Xutf8ResetIC;
extern PFN_Xutf8LookupString_live loader_Xutf8LookupString;
extern PFN_XVaCreateNestedList_live loader_XVaCreateNestedList;
extern PFN_XRegisterIMInstantiateCallback_live loader_XRegisterIMInstantiateCallback;
extern PFN_XUnregisterIMInstantiateCallback_live loader_XUnregisterIMInstantiateCallback;

extern PFN_XQueryExtension_live loader_XQueryExtension;
extern PFN_XGetEventData_live loader_XGetEventData;
extern PFN_XFreeEventData_live loader_XFreeEventData;
extern PFN_XInternAtom_live loader_XInternAtom;
extern PFN_XIQueryVersion_live loader_XIQueryVersion;
extern PFN_XISelectEvents_live loader_XISelectEvents;
extern PFN_XIQueryDevice_live loader_XIQueryDevice;
extern PFN_XIFreeDeviceInfo_live loader_XIFreeDeviceInfo;
extern PFN_XIGetClientPointer_live loader_XIGetClientPointer;
extern PFN_XIGrabDevice_live loader_XIGrabDevice;
extern PFN_XIUngrabDevice_live loader_XIUngrabDevice;
extern PFN_XIAllowTouchEvents_live loader_XIAllowTouchEvents;
extern PFN_XIGrabPinchGestureBegin_live loader_XIGrabPinchGestureBegin;

extern PFN_XkbKeycodeToKeysym loader_XkbKeycodeToKeysym;
extern PFN_XkbLookupKeySym loader_XkbLookupKeySym;

extern PFN_XGetXCBConnection loader_XGetXCBConnection;

extern PFN_xcb_connection_has_error loader_xcb_connection_has_error;
extern PFN_xcb_get_setup loader_xcb_get_setup;
extern PFN_xcb_setup_roots_iterator loader_xcb_setup_roots_iterator;
extern PFN_xcb_screen_next loader_xcb_screen_next;
extern PFN_xcb_generate_id loader_xcb_generate_id;
extern PFN_xcb_create_window loader_xcb_create_window;
extern PFN_xcb_change_property loader_xcb_change_property;
extern PFN_xcb_intern_atom loader_xcb_intern_atom;
extern PFN_xcb_intern_atom_reply loader_xcb_intern_atom_reply;
extern PFN_xcb_map_window loader_xcb_map_window;
extern PFN_xcb_flush loader_xcb_flush;
extern PFN_xcb_destroy_window loader_xcb_destroy_window;
extern PFN_xcb_configure_window loader_xcb_configure_window;

extern PFN_XkbSetDetectableAutoRepeat_live loader_XkbSetDetectableAutoRepeat;
extern PFN_xcb_set_selection_owner loader_xcb_set_selection_owner;
extern PFN_xcb_convert_selection loader_xcb_convert_selection;
extern PFN_xcb_send_event loader_xcb_send_event;
extern PFN_xcb_get_property loader_xcb_get_property;
extern PFN_xcb_get_property_reply loader_xcb_get_property_reply;
extern PFN_xcb_get_property_value loader_xcb_get_property_value;
extern PFN_xcb_get_property_value_length loader_xcb_get_property_value_length;
extern PFN_xcb_grab_pointer loader_xcb_grab_pointer;
extern PFN_xcb_grab_pointer_reply loader_xcb_grab_pointer_reply;
extern PFN_xcb_ungrab_pointer loader_xcb_ungrab_pointer;
extern PFN_xcb_translate_coordinates loader_xcb_translate_coordinates;
extern PFN_xcb_translate_coordinates_reply loader_xcb_translate_coordinates_reply;
extern PFN_xcb_warp_pointer loader_xcb_warp_pointer;

#ifdef X11_DYNAMIC_LOAD_IMPLEMENTATION
#undef X11_DYNAMIC_LOAD_IMPLEMENTATION
/* Prevent tools like dependency checkers from detecting a cyclic dependency */
#define X11_SOURCE "X11_loader.c"
#include X11_SOURCE
#endif

/* clang-format on */
