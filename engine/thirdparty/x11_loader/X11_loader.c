/* clang-format off */
#include "X11_loader.h"
#include <dlfcn.h>

typedef enum X11_LOADER_RESULT {
    X11_LOADER_SUCCESS,
    X11_LOADER_LIBX11_ERROR,
    X11_LOADER_LIBXCB_ERROR,
    X11_LOADER_LIBX11XCB_ERROR
} X11_LOADER_RESULT;
static void* x11_loaded_module = NULL;
static void* libxcb_loaded_module = NULL;
static void* libx11xcb_loaded_module = NULL;
static void* libxi_loaded_module = NULL;
int x11_initialize(void)
{
	void* x11_module = dlopen("libX11.so.6", RTLD_LAZY | RTLD_LOCAL);
	if (!x11_module)
		x11_module = dlopen("libX11.so", RTLD_LAZY | RTLD_LOCAL);
	if (!x11_module)
		x11_module = dlopen("libX11-6.so", RTLD_LAZY | RTLD_LOCAL);
	if (!x11_module)
		return X11_LOADER_LIBX11_ERROR;

	loader_XOpenDisplay = (PFN_XOpenDisplay)dlsym(x11_module, "XOpenDisplay");
	loader_XCreateFontCursor = (PFN_XCreateFontCursor)dlsym(x11_module, "XCreateFontCursor");
	loader_XDefineCursor = (PFN_XDefineCursor)dlsym(x11_module, "XDefineCursor");
	loader_XFlush = (PFN_XFlush)dlsym(x11_module, "XFlush");
	loader_XCreateBitmapFromData = (PFN_XCreateBitmapFromData)dlsym(x11_module, "XCreateBitmapFromData");
	loader_XCreatePixmapCursor = (PFN_XCreatePixmapCursor)dlsym(x11_module, "XCreatePixmapCursor");
	loader_XFreePixmap = (PFN_XFreePixmap)dlsym(x11_module, "XFreePixmap");
	loader_XQueryPointer = (PFN_XQueryPointer)dlsym(x11_module, "XQueryPointer");
	loader_XSelectInput = (PFN_XSelectInput)dlsym(x11_module, "XSelectInput");
	loader_XGrabKeyboard = (PFN_XGrabKeyboard)dlsym(x11_module, "XGrabKeyboard");
	loader_XUngrabKeyboard = (PFN_XUngrabKeyboard)dlsym(x11_module, "XUngrabKeyboard");
	loader_XTranslateCoordinates = (PFN_XTranslateCoordinates)dlsym(x11_module, "XTranslateCoordinates");
	loader_XMatchVisualInfo = (PFN_XMatchVisualInfo)dlsym(x11_module, "XMatchVisualInfo");
	loader_XCreateColormap = (PFN_XCreateColormap)dlsym(x11_module, "XCreateColormap");
	loader_XFreeColormap = (PFN_XFreeColormap)dlsym(x11_module, "XFreeColormap");
	loader_XCreateWindow = (PFN_XCreateWindow)dlsym(x11_module, "XCreateWindow");
	loader_XDestroyWindow = (PFN_XDestroyWindow)dlsym(x11_module, "XDestroyWindow");
	loader_XMapRaised = (PFN_XMapRaised)dlsym(x11_module, "XMapRaised");
	loader_XMoveWindow = (PFN_XMoveWindow)dlsym(x11_module, "XMoveWindow");
	loader_XCreatePixmap = (PFN_XCreatePixmap)dlsym(x11_module, "XCreatePixmap");
	loader_XCreateGC = (PFN_XCreateGC)dlsym(x11_module, "XCreateGC");
	loader_XFreeGC = (PFN_XFreeGC)dlsym(x11_module, "XFreeGC");
	loader_XPutImage = (PFN_XPutImage)dlsym(x11_module, "XPutImage");
	loader_XInitImage = (PFN_XInitImage)dlsym(x11_module, "XInitImage");
	loader_XPending = (PFN_XPending_live)dlsym(x11_module, "XPending");
	loader_XNextEvent = (PFN_XNextEvent_live)dlsym(x11_module, "XNextEvent");
	loader_XFilterEvent = (PFN_XFilterEvent_live)dlsym(x11_module, "XFilterEvent");
	loader_XSetErrorHandler = (PFN_XSetErrorHandler_live)dlsym(x11_module, "XSetErrorHandler");
	loader_XFree = (PFN_XFree_live)dlsym(x11_module, "XFree");
	loader_XSetLocaleModifiers = (PFN_XSetLocaleModifiers_live)dlsym(x11_module, "XSetLocaleModifiers");
	loader_XOpenIM = (PFN_XOpenIM_live)dlsym(x11_module, "XOpenIM");
	loader_XCloseIM = (PFN_XCloseIM_live)dlsym(x11_module, "XCloseIM");
	loader_XGetIMValues = (PFN_XGetIMValues_live)dlsym(x11_module, "XGetIMValues");
	loader_XSetIMValues = (PFN_XSetIMValues_live)dlsym(x11_module, "XSetIMValues");
	loader_XCreateIC = (PFN_XCreateIC_live)dlsym(x11_module, "XCreateIC");
	loader_XDestroyIC = (PFN_XDestroyIC_live)dlsym(x11_module, "XDestroyIC");
	loader_XSetICValues = (PFN_XSetICValues_live)dlsym(x11_module, "XSetICValues");
	loader_XSetICFocus = (PFN_XSetICFocus_live)dlsym(x11_module, "XSetICFocus");
	loader_XUnsetICFocus = (PFN_XUnsetICFocus_live)dlsym(x11_module, "XUnsetICFocus");
	loader_Xutf8ResetIC = (PFN_Xutf8ResetIC_live)dlsym(x11_module, "Xutf8ResetIC");
	loader_Xutf8LookupString = (PFN_Xutf8LookupString_live)dlsym(x11_module, "Xutf8LookupString");
	loader_XVaCreateNestedList = (PFN_XVaCreateNestedList_live)dlsym(x11_module, "XVaCreateNestedList");
	loader_XRegisterIMInstantiateCallback = (PFN_XRegisterIMInstantiateCallback_live)dlsym(x11_module, "XRegisterIMInstantiateCallback");
	loader_XUnregisterIMInstantiateCallback = (PFN_XUnregisterIMInstantiateCallback_live)dlsym(x11_module, "XUnregisterIMInstantiateCallback");
	loader_XkbKeycodeToKeysym = (PFN_XkbKeycodeToKeysym)dlsym(x11_module, "XkbKeycodeToKeysym");
	loader_XkbLookupKeySym = (PFN_XkbLookupKeySym)dlsym(x11_module, "XkbLookupKeySym");
	loader_XkbSetDetectableAutoRepeat = (PFN_XkbSetDetectableAutoRepeat_live)dlsym(x11_module, "XkbSetDetectableAutoRepeat");
	loader_XQueryExtension = (PFN_XQueryExtension_live)dlsym(x11_module, "XQueryExtension");
	loader_XGetEventData = (PFN_XGetEventData_live)dlsym(x11_module, "XGetEventData");
	loader_XFreeEventData = (PFN_XFreeEventData_live)dlsym(x11_module, "XFreeEventData");
	loader_XInternAtom = (PFN_XInternAtom_live)dlsym(x11_module, "XInternAtom");

	void* libxcb_module = dlopen("libxcb.so.1", RTLD_LAZY | RTLD_LOCAL);
	if (!libxcb_module)
		libxcb_module = dlopen("libxcb.so", RTLD_LAZY | RTLD_LOCAL);
	if (!libxcb_module)
		libxcb_module = dlopen("libxcb-1.so", RTLD_LAZY | RTLD_LOCAL);
	if (!libxcb_module)
		return X11_LOADER_LIBXCB_ERROR;
	loader_xcb_connection_has_error = (PFN_xcb_connection_has_error)dlsym(libxcb_module, "xcb_connection_has_error");
	loader_xcb_get_setup = (PFN_xcb_get_setup)dlsym(libxcb_module, "xcb_get_setup");
	loader_xcb_setup_roots_iterator = (PFN_xcb_setup_roots_iterator)dlsym(libxcb_module, "xcb_setup_roots_iterator");
	loader_xcb_screen_next = (PFN_xcb_screen_next)dlsym(libxcb_module, "xcb_screen_next");
	loader_xcb_generate_id = (PFN_xcb_generate_id)dlsym(libxcb_module, "xcb_generate_id");
	loader_xcb_create_window = (PFN_xcb_create_window)dlsym(libxcb_module, "xcb_create_window");
	loader_xcb_change_property = (PFN_xcb_change_property)dlsym(libxcb_module, "xcb_change_property");
	loader_xcb_intern_atom = (PFN_xcb_intern_atom)dlsym(libxcb_module, "xcb_intern_atom");
	loader_xcb_intern_atom_reply = (PFN_xcb_intern_atom_reply)dlsym(libxcb_module, "xcb_intern_atom_reply");
	loader_xcb_map_window = (PFN_xcb_map_window)dlsym(libxcb_module, "xcb_map_window");	
	loader_xcb_flush = (PFN_xcb_flush)dlsym(libxcb_module, "xcb_flush");
	loader_xcb_destroy_window = (PFN_xcb_destroy_window)dlsym(libxcb_module, "xcb_destroy_window");	
	loader_xcb_configure_window = (PFN_xcb_configure_window)dlsym(libxcb_module, "xcb_configure_window");
	loader_xcb_set_selection_owner = (PFN_xcb_set_selection_owner)dlsym(libxcb_module, "xcb_set_selection_owner");
	loader_xcb_convert_selection = (PFN_xcb_convert_selection)dlsym(libxcb_module, "xcb_convert_selection");
	loader_xcb_send_event = (PFN_xcb_send_event)dlsym(libxcb_module, "xcb_send_event");
	loader_xcb_get_property = (PFN_xcb_get_property)dlsym(libxcb_module, "xcb_get_property");
	loader_xcb_get_property_reply = (PFN_xcb_get_property_reply)dlsym(libxcb_module, "xcb_get_property_reply");
	loader_xcb_get_property_value = (PFN_xcb_get_property_value)dlsym(libxcb_module, "xcb_get_property_value");
	loader_xcb_get_property_value_length = (PFN_xcb_get_property_value_length)dlsym(libxcb_module, "xcb_get_property_value_length");
	loader_xcb_grab_pointer = (PFN_xcb_grab_pointer)dlsym(libxcb_module, "xcb_grab_pointer");
	loader_xcb_grab_pointer_reply = (PFN_xcb_grab_pointer_reply)dlsym(libxcb_module, "xcb_grab_pointer_reply");
	loader_xcb_ungrab_pointer = (PFN_xcb_ungrab_pointer)dlsym(libxcb_module, "xcb_ungrab_pointer");
	loader_xcb_translate_coordinates = (PFN_xcb_translate_coordinates)dlsym(libxcb_module, "xcb_translate_coordinates");
	loader_xcb_translate_coordinates_reply = (PFN_xcb_translate_coordinates_reply)dlsym(libxcb_module, "xcb_translate_coordinates_reply");
	loader_xcb_warp_pointer = (PFN_xcb_warp_pointer)dlsym(libxcb_module, "xcb_warp_pointer");

	void* libx11xcb_module = dlopen("libX11-xcb-1.so", RTLD_LAZY | RTLD_LOCAL);
	if (!libx11xcb_module)
		libx11xcb_module = dlopen("libX11-xcb.so", RTLD_LAZY | RTLD_LOCAL);
	if (!libx11xcb_module)
		libx11xcb_module = dlopen("libX11-xcb.so.1", RTLD_LAZY | RTLD_LOCAL);
	if (!libx11xcb_module)
		return X11_LOADER_LIBX11XCB_ERROR;
	loader_XGetXCBConnection = (PFN_XGetXCBConnection)dlsym(libx11xcb_module, "XGetXCBConnection");

	// Not needed: without it there are no pens, touch and fine scrolling.
	void* libxi_module = dlopen("libXi.so.6", RTLD_LAZY | RTLD_LOCAL);
	if (!libxi_module)
		libxi_module = dlopen("libXi.so", RTLD_LAZY | RTLD_LOCAL);
	if (libxi_module) {
		loader_XIQueryVersion = (PFN_XIQueryVersion_live)dlsym(libxi_module, "XIQueryVersion");
		loader_XISelectEvents = (PFN_XISelectEvents_live)dlsym(libxi_module, "XISelectEvents");
		loader_XIQueryDevice = (PFN_XIQueryDevice_live)dlsym(libxi_module, "XIQueryDevice");
		loader_XIFreeDeviceInfo = (PFN_XIFreeDeviceInfo_live)dlsym(libxi_module, "XIFreeDeviceInfo");
		loader_XIGetClientPointer = (PFN_XIGetClientPointer_live)dlsym(libxi_module, "XIGetClientPointer");
		loader_XIGrabDevice = (PFN_XIGrabDevice_live)dlsym(libxi_module, "XIGrabDevice");
		loader_XIUngrabDevice = (PFN_XIUngrabDevice_live)dlsym(libxi_module, "XIUngrabDevice");
		loader_XIAllowTouchEvents = (PFN_XIAllowTouchEvents_live)dlsym(libxi_module, "XIAllowTouchEvents");
		loader_XIGrabPinchGestureBegin = (PFN_XIGrabPinchGestureBegin_live)dlsym(libxi_module, "XIGrabPinchGestureBegin");
	}

	x11_loaded_module = x11_module;
	libxcb_loaded_module = libxcb_module;
	libx11xcb_loaded_module = libx11xcb_module;
	libxi_loaded_module = libxi_module;

	return X11_LOADER_SUCCESS;
}

void x11_finalize(void)
{
	if (x11_loaded_module)
		dlclose(x11_loaded_module);
	if (libxcb_loaded_module)
		dlclose(libxcb_loaded_module);
	if (libx11xcb_loaded_module)
		dlclose(libx11xcb_loaded_module);
	if (libxi_loaded_module)
		dlclose(libxi_loaded_module);

	x11_loaded_module = NULL;
	libxcb_loaded_module = NULL;
	libx11xcb_loaded_module = NULL;
	libxi_loaded_module = NULL;
}


/* X11_GENERATE_PROTOTYPES_C */
#ifdef __GNUC__
#ifdef X11_DEFAULT_VISIBILITY
#	pragma GCC visibility push(default)
#else
#	pragma GCC visibility push(hidden)
#endif
#endif

PFN_XOpenDisplay loader_XOpenDisplay;
PFN_XCreateFontCursor loader_XCreateFontCursor;
PFN_XDefineCursor loader_XDefineCursor;
PFN_XFlush loader_XFlush;
PFN_XCreateBitmapFromData loader_XCreateBitmapFromData;
PFN_XCreatePixmapCursor loader_XCreatePixmapCursor;
PFN_XFreePixmap loader_XFreePixmap;
PFN_XQueryPointer loader_XQueryPointer;
PFN_XGrabKeyboard loader_XGrabKeyboard;
PFN_XSelectInput loader_XSelectInput;
PFN_XUngrabKeyboard loader_XUngrabKeyboard;
PFN_XTranslateCoordinates loader_XTranslateCoordinates;
PFN_XMatchVisualInfo loader_XMatchVisualInfo;
PFN_XCreateColormap loader_XCreateColormap;
PFN_XFreeColormap loader_XFreeColormap;
PFN_XCreateWindow loader_XCreateWindow;
PFN_XDestroyWindow loader_XDestroyWindow;
PFN_XMapRaised loader_XMapRaised;
PFN_XMoveWindow loader_XMoveWindow;
PFN_XCreatePixmap loader_XCreatePixmap;
PFN_XCreateGC loader_XCreateGC;
PFN_XFreeGC loader_XFreeGC;
PFN_XPutImage loader_XPutImage;
PFN_XInitImage loader_XInitImage;

PFN_XPending_live loader_XPending;
PFN_XNextEvent_live loader_XNextEvent;
PFN_XFilterEvent_live loader_XFilterEvent;
PFN_XSetErrorHandler_live loader_XSetErrorHandler;
PFN_XFree_live loader_XFree;
PFN_XSetLocaleModifiers_live loader_XSetLocaleModifiers;
PFN_XOpenIM_live loader_XOpenIM;
PFN_XCloseIM_live loader_XCloseIM;
PFN_XGetIMValues_live loader_XGetIMValues;
PFN_XSetIMValues_live loader_XSetIMValues;
PFN_XCreateIC_live loader_XCreateIC;
PFN_XDestroyIC_live loader_XDestroyIC;
PFN_XSetICValues_live loader_XSetICValues;
PFN_XSetICFocus_live loader_XSetICFocus;
PFN_XUnsetICFocus_live loader_XUnsetICFocus;
PFN_Xutf8ResetIC_live loader_Xutf8ResetIC;
PFN_Xutf8LookupString_live loader_Xutf8LookupString;
PFN_XVaCreateNestedList_live loader_XVaCreateNestedList;
PFN_XRegisterIMInstantiateCallback_live loader_XRegisterIMInstantiateCallback;
PFN_XUnregisterIMInstantiateCallback_live loader_XUnregisterIMInstantiateCallback;

PFN_XQueryExtension_live loader_XQueryExtension;
PFN_XGetEventData_live loader_XGetEventData;
PFN_XFreeEventData_live loader_XFreeEventData;
PFN_XInternAtom_live loader_XInternAtom;
PFN_XIQueryVersion_live loader_XIQueryVersion;
PFN_XISelectEvents_live loader_XISelectEvents;
PFN_XIQueryDevice_live loader_XIQueryDevice;
PFN_XIFreeDeviceInfo_live loader_XIFreeDeviceInfo;
PFN_XIGetClientPointer_live loader_XIGetClientPointer;
PFN_XIGrabDevice_live loader_XIGrabDevice;
PFN_XIUngrabDevice_live loader_XIUngrabDevice;
PFN_XIAllowTouchEvents_live loader_XIAllowTouchEvents;
PFN_XIGrabPinchGestureBegin_live loader_XIGrabPinchGestureBegin;

PFN_XkbKeycodeToKeysym loader_XkbKeycodeToKeysym;
PFN_XkbLookupKeySym loader_XkbLookupKeySym;

PFN_XGetXCBConnection loader_XGetXCBConnection;

PFN_xcb_connection_has_error loader_xcb_connection_has_error;
PFN_xcb_get_setup loader_xcb_get_setup;
PFN_xcb_setup_roots_iterator loader_xcb_setup_roots_iterator;
PFN_xcb_screen_next loader_xcb_screen_next;
PFN_xcb_generate_id loader_xcb_generate_id;
PFN_xcb_create_window loader_xcb_create_window;
PFN_xcb_change_property loader_xcb_change_property;
PFN_xcb_intern_atom loader_xcb_intern_atom;
PFN_xcb_intern_atom_reply loader_xcb_intern_atom_reply;
PFN_xcb_map_window loader_xcb_map_window;
PFN_xcb_flush loader_xcb_flush;
PFN_xcb_destroy_window loader_xcb_destroy_window;
PFN_xcb_configure_window loader_xcb_configure_window;

PFN_XkbSetDetectableAutoRepeat_live loader_XkbSetDetectableAutoRepeat;
PFN_xcb_set_selection_owner loader_xcb_set_selection_owner;
PFN_xcb_convert_selection loader_xcb_convert_selection;
PFN_xcb_send_event loader_xcb_send_event;
PFN_xcb_get_property loader_xcb_get_property;
PFN_xcb_get_property_reply loader_xcb_get_property_reply;
PFN_xcb_get_property_value loader_xcb_get_property_value;
PFN_xcb_get_property_value_length loader_xcb_get_property_value_length;
PFN_xcb_grab_pointer loader_xcb_grab_pointer;
PFN_xcb_grab_pointer_reply loader_xcb_grab_pointer_reply;
PFN_xcb_ungrab_pointer loader_xcb_ungrab_pointer;
PFN_xcb_translate_coordinates loader_xcb_translate_coordinates;
PFN_xcb_translate_coordinates_reply loader_xcb_translate_coordinates_reply;
PFN_xcb_warp_pointer loader_xcb_warp_pointer;

#ifdef __GNUC__
#	pragma GCC visibility pop
#endif

/* clang-format on */
