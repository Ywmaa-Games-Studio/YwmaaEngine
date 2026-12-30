#include "platform/platform.h"
#include "math/ysim_math.h"
#include "platform/platform_window.h"

#if defined(YPLATFORM_APPLE)

#include "core/logger.h"
#include "core/event.h"
#include "input/input.h"
#include "core/ythread.h"
#include "core/ymutex.h"
#include "core/ymemory.h"
#include "core/ystring.h"
#include "platform/platform_clipboard.h"
#include "platform/platform_file_drop.h"

#include "data_structures/darray.h"

#include <mach/mach_time.h>
#include <crt_externs.h>

#include <copyfile.h>
#include <errno.h>
#include <sys/stat.h>

#import <Foundation/Foundation.h>
#import <Cocoa/Cocoa.h>
#import <QuartzCore/QuartzCore.h>
#import <QuartzCore/CAMetalLayer.h>

#include <pthread.h>
#include <errno.h>        // For error reporting


@class ApplicationDelegate;
@class WindowDelegate;
@class ContentView;

typedef struct MACOS_HANDLE_INFO {
    CAMetalLayer* layer;
} MACOS_HANDLE_INFO;

typedef struct MACOS_FILE_WATCH {
    u32 id;
    const char *file_path;
    long last_write_time;
} MACOS_FILE_WATCH;

typedef struct PLATFORM_STATE {
    ApplicationDelegate* app_delegate;
    WindowDelegate* wnd_delegate;
    NSWindow* window;
    ContentView* view;
    MACOS_HANDLE_INFO handle;
    b8 quit_flagged;
    u8  modifier_key_states;
    // darray
    MACOS_FILE_WATCH *watches;
} PLATFORM_STATE;

enum E_MACOS_MODIFIER_KEYS {
    MACOS_MODIFIER_KEY_LSHIFT = 0x01,
    MACOS_MODIFIER_KEY_RSHIFT = 0x02,
    MACOS_MODIFIER_KEY_LCTRL = 0x04,
    MACOS_MODIFIER_KEY_RCTRL = 0x08,
    MACOS_MODIFIER_KEY_LOPTION = 0x10,
    MACOS_MODIFIER_KEY_ROPTION = 0x20,
    MACOS_MODIFIER_KEY_LCOMMAND = 0x40,
    MACOS_MODIFIER_KEY_RCOMMAND = 0x80
} E_MACOS_MODIFIER_KEYS;

static PLATFORM_STATE* state_ptr;
static E_PLATFORM_CURSOR cursor_shape = PLATFORM_CURSOR_ARROW;  // as last asked for

static b8 mouse_locked = false;

static NSCursor* cursor_current(void) {
    switch (cursor_shape) {
        case PLATFORM_CURSOR_TEXT: return [NSCursor IBeamCursor];
        case PLATFORM_CURSOR_HAND: return [NSCursor pointingHandCursor];
        case PLATFORM_CURSOR_RESIZE_HORIZONTAL: return [NSCursor resizeLeftRightCursor];
        case PLATFORM_CURSOR_RESIZE_VERTICAL: return [NSCursor resizeUpDownCursor];
        case PLATFORM_CURSOR_MOVE: return [NSCursor openHandCursor];
        case PLATFORM_CURSOR_CROSSHAIR: return [NSCursor crosshairCursor];
        // macOS has no public diagonal ones before version 15.
        case PLATFORM_CURSOR_RESIZE_NWSE:
        case PLATFORM_CURSOR_RESIZE_NESW: return [NSCursor resizeLeftRightCursor];
        case PLATFORM_CURSOR_NOT_ALLOWED: return [NSCursor operationNotAllowedCursor];
        default: return [NSCursor arrowCursor];
    }
}

// Key translation
static E_KEYS translate_keycode(u32 ns_keycode);
// Modifier key handling
static void handle_modifier_keys(u32 ns_keycode, u32 modifier_flags);
static void platform_update_watches(void);
static void watches_free(void);

@interface WindowDelegate : NSObject <NSWindowDelegate> {
    PLATFORM_STATE* state;
}

- (instancetype)initWithState:(PLATFORM_STATE*)init_state;

@end // WindowDelegate


@interface ContentView : NSView <NSTextInputClient> {
    NSWindow* window;
    NSTrackingArea* trackingArea;
    NSMutableAttributedString* markedText;
}

- (instancetype)initWithWindow:(NSWindow*)initWindow;

@end // ContentView

@implementation ContentView

- (instancetype)initWithWindow:(NSWindow*)initWindow {
    self = [super init];
    if (self != nil) {
        window = initWindow;
    }

    return self;
}

// AppKit asks for this again after the window's cursor rectangles are invalidated.
- (void)resetCursorRects {
    [self addCursorRect:[self bounds] cursor:cursor_current()];
}

- (BOOL)canBecomeKeyView {
    return YES;
}

- (BOOL)acceptsFirstResponder {
    return YES;
}

- (BOOL)wantsUpdateLayer {
    return YES;
}

- (BOOL)acceptsFirstMouse:(NSEvent *)event {
    return YES;
}

- (void)mouseDown:(NSEvent *)event {
    input_process_button(BUTTON_LEFT, true);
}

- (void)mouseDragged:(NSEvent *)event {
    // Equivalent to moving the mouse for now
    [self mouseMoved:event];
}

- (void)mouseUp:(NSEvent *)event {
    input_process_button(BUTTON_LEFT, false);
}

- (void)mouseMoved:(NSEvent *)event {
    if (mouse_locked) {
        // Down is positive here, unlike in window positions.
        const f32 scale = state_ptr->handle.layer.contentsScale;
        input_process_mouse_motion((f32)[event deltaX] * scale, (f32)[event deltaY] * scale);
        return;
    }
    const NSPoint pos = [event locationInWindow];

    // Need to invert Y on macOS, since origin is bottom-left.
    // Also need to scale the mouse position by the device pixel ratio so screen lookups are correct.
    NSSize window_size = state_ptr->handle.layer.drawableSize;
    i16 x = pos.x * state_ptr->handle.layer.contentsScale;
    i16 y = window_size.height - (pos.y * state_ptr->handle.layer.contentsScale);

    input_process_mouse_move(x, y);
}

- (void)rightMouseDown:(NSEvent *)event {
    input_process_button(BUTTON_RIGHT, true);
}

- (void)rightMouseDragged:(NSEvent *)event  {
    // Equivalent to moving the mouse for now
    [self mouseMoved:event];
}

- (void)rightMouseUp:(NSEvent *)event {
    input_process_button(BUTTON_RIGHT, false);
}

- (void)otherMouseDown:(NSEvent *)event {
    // Interpreted as middle click
    input_process_button(BUTTON_MIDDLE, true);
}

- (void)otherMouseDragged:(NSEvent *)event {
    // Equivalent to moving the mouse for now
    [self mouseMoved:event];
}

- (void)otherMouseUp:(NSEvent *)event {
    // Interpreted as middle click
    input_process_button(BUTTON_MIDDLE, false);
}

// Handle modifier keys since they are only registered via modifier flags being set/unset.
- (void) flagsChanged:(NSEvent *) event {
    handle_modifier_keys([event keyCode], [event modifierFlags]);
}

- (void)keyDown:(NSEvent *)event {
    // OS repeats are dropped: the engine times repeats itself.
    if ([event isARepeat]) {
        return;
    }
    E_KEYS key = translate_keycode((u32)[event keyCode]);

    input_process_key(key, true);

    // Typed text (UTF-16), but not Cmd/Ctrl shortcuts. Function and arrow keys type
    // private-use codes (U+F700..U+F8FF), which are skipped.
    NSEventModifierFlags flags = [event modifierFlags];
    if (!(flags & NSEventModifierFlagCommand) && !(flags & NSEventModifierFlagControl)) {
        NSString* chars = [event characters];
        NSUInteger count = [chars length];
        for (NSUInteger i = 0; i < count; ++i) {
            unichar unit = [chars characterAtIndex:i];
            u32 codepoint = unit;
            if (CFStringIsSurrogateHighCharacter(unit) && i + 1 < count) {
                unichar low = [chars characterAtIndex:++i];
                codepoint = (u32)CFStringGetLongCharacterForSurrogatePair(unit, low);
            }
            if (codepoint < 0xF700 || codepoint > 0xF8FF) {
                input_process_char(codepoint);
            }
        }
    }

    // [self interpretKeyEvents:@[event]];
}

- (void)keyUp:(NSEvent *)event {
    E_KEYS key = translate_keycode((u32)[event keyCode]);

    input_process_key(key, false);
}

- (void)scrollWheel:(NSEvent *)event {
    // Touchpads give points, wheels give lines. Left is positive here.
    const f32 step = [event hasPreciseScrollingDeltas] ? INPUT_WHEEL_STEP_PIXELS : 1.0f;
    input_process_mouse_wheel((f32)-[event scrollingDeltaX] / step, (f32)[event scrollingDeltaY] / step);
}

//START Touchpad pinch
// Zooming and turning come as two gestures that can overlap, each with its own beginning and end.
static u32 pinch_parts;  // 1: zooming, 2: turning

static void pinch_part_send(NSEvent* event, u32 part, f32 scale, f32 rotation) {
    const NSEventPhase phase = [event phase];
    if (phase & (NSEventPhaseBegan | NSEventPhaseChanged)) {
        pinch_parts |= part;
        input_process_touchpad_pinch_began();
    }
    input_process_touchpad_pinch_moved(0.0f, 0.0f, scale, rotation);
    if (phase & (NSEventPhaseEnded | NSEventPhaseCancelled)) {
        pinch_parts &= ~part;
        if (!pinch_parts) input_process_touchpad_pinch_ended((phase & NSEventPhaseCancelled) != 0);
    }
}

- (void)magnifyWithEvent:(NSEvent *)event {
    pinch_part_send(event, 1, 1.0f + (f32)[event magnification], 0.0f);
}

- (void)rotateWithEvent:(NSEvent *)event {
    // Degrees, counterclockwise.
    pinch_part_send(event, 2, 1.0f, -(f32)[event rotation] * 0.0174532925f);
}
//END Touchpad pinch

//START Files dragged onto the window
// In pixels from the top left, like the mouse.
static NSPoint drag_position(id<NSDraggingInfo> sender) {
    const NSPoint pos = [sender draggingLocation];
    const CGFloat scale = state_ptr->handle.layer.contentsScale;
    return NSMakePoint(pos.x * scale, state_ptr->handle.layer.drawableSize.height - pos.y * scale);
}

- (NSDragOperation)draggingEntered:(id<NSDraggingInfo>)sender {
    return [self draggingUpdated:sender];
}

- (NSDragOperation)draggingUpdated:(id<NSDraggingInfo>)sender {
    const NSPoint pos = drag_position(sender);
    platform_files_dragged((f32)pos.x, (f32)pos.y);
    return NSDragOperationCopy;
}

- (void)draggingExited:(id<NSDraggingInfo>)sender {
    platform_files_drag_ended();
}

- (BOOL)performDragOperation:(id<NSDraggingInfo>)sender {
    NSArray<NSURL*>* urls = [[sender draggingPasteboard] readObjectsForClasses:@[[NSURL class]]
                                                                       options:@{NSPasteboardURLReadingFileURLsOnlyKey : @YES}];
    platform_files_drop_begin();
    for (NSURL* url in urls) {
        const char* path = [url fileSystemRepresentation];
        if (path) platform_files_drop_add(path, (u32)strlen(path));
    }
    const NSPoint pos = drag_position(sender);
    platform_files_drop_finish((f32)pos.x, (f32)pos.y);
    return [urls count] > 0;
}
//END Files dragged onto the window

- (void)insertText:(id)string replacementRange:(NSRange)replacementRange {}

- (void)setMarkedText:(id)string selectedRange:(NSRange)selectedRange replacementRange:(NSRange)replacementRange {}

- (void)unmarkText {}

// Defines a constant for empty ranges in NSTextInputClient
static const NSRange kEmptyRange = { NSNotFound, 0 };

- (NSRange)selectedRange {return kEmptyRange;}

- (NSRange)markedRange {return kEmptyRange;}

- (BOOL)hasMarkedText {return false;}

- (nullable NSAttributedString *)attributedSubstringForProposedRange:(NSRange)range actualRange:(nullable NSRangePointer)actualRange {return nil;}

- (NSArray<NSAttributedStringKey> *)validAttributesForMarkedText {return [NSArray array];}

- (NSRect)firstRectForCharacterRange:(NSRange)range actualRange:(nullable NSRangePointer)actualRange {return NSMakeRect(0, 0, 0, 0);}

- (NSUInteger)characterIndexForPoint:(NSPoint)point {return 0;}

@end // ContentView

@interface ApplicationDelegate : NSObject <NSApplicationDelegate> {}

@end // ApplicationDelegate

@implementation ApplicationDelegate

- (void)applicationDidFinishLaunching:(NSNotification *)notification {
    // Posting an empty event at start
    @autoreleasepool {

    NSEvent* event = [NSEvent otherEventWithType:NSEventTypeApplicationDefined
                                        location:NSMakePoint(0, 0)
                                   modifierFlags:0
                                       timestamp:0
                                    windowNumber:0
                                         context:nil
                                         subtype:0
                                           data1:0
                                           data2:0];
    [NSApp postEvent:event atStart:YES];

    } // autoreleasepool

    [NSApp stop:nil];
}

@end // ApplicationDelegate

/**
 * WindowDelegate implementation
 */
@implementation WindowDelegate

- (instancetype)initWithState:(PLATFORM_STATE*)init_state {
    self = [super init];

    if (self != nil) {
        state = init_state;
        state_ptr->quit_flagged = false;
    }

    return self;
}

- (BOOL)windowShouldClose:(id)sender {
    if (!platform_window_close_requested(0)) return NO;
    state_ptr->quit_flagged = true;

    EVENT_CONTEXT data = {0};
    event_fire(EVENT_CODE_APPLICATION_QUIT, 0, data);

    return YES;
}

- (void)windowDidResize:(NSNotification *)notification {
    CGSize viewSize = state_ptr->view.bounds.size;
    NSSize newDrawableSize = [state_ptr->view convertSizeToBacking:viewSize];
    state_ptr->handle.layer.drawableSize = newDrawableSize;
    state_ptr->handle.layer.contentsScale = state_ptr->view.window.backingScaleFactor;

    platform_window_resized(0, (u32)newDrawableSize.width, (u32)newDrawableSize.height, platform_display_scale_get());
}

// Moved to a screen with another density.
- (void)windowDidChangeBackingProperties:(NSNotification *)notification {
    [self windowDidResize:notification];
}

- (void)windowDidBecomeKey:(NSNotification *)notification {
    platform_window_focus_changed(0, true);
    input_process_focus_gained();
}

- (void)windowDidResignKey:(NSNotification *)notification {
    // Modifiers held now are reported again on the next flags change.
    state_ptr->modifier_key_states = 0;
    platform_window_focus_changed(0, false);
    input_process_focus_lost();
}

- (void)windowDidMiniaturize:(NSNotification *)notification {
    // Send a size of 0, which tells the application it was minimized.
    platform_window_resized(0, 0, 0, platform_display_scale_get());

    [state_ptr->window miniaturize:nil];
}

- (void)windowDidDeminiaturize:(NSNotification *)notification {
    CGSize viewSize = state_ptr->view.bounds.size;
    NSSize newDrawableSize = [state_ptr->view convertSizeToBacking:viewSize];
    state_ptr->handle.layer.drawableSize = newDrawableSize;
    state_ptr->handle.layer.contentsScale = state_ptr->view.window.backingScaleFactor;

    platform_window_resized(0, (u32)newDrawableSize.width, (u32)newDrawableSize.height, platform_display_scale_get());

    [state_ptr->window deminiaturize:nil];
}

@end // WindowDelegate

//START Display
f32 platform_display_scale_get(void) {
    f32 scale = state_ptr && state_ptr->handle.layer ? (f32)state_ptr->handle.layer.contentsScale : 1.0f;
    return scale > 0.0f ? scale : 1.0f;
}

// A window with a title bar stays below the notch.
void platform_safe_area_get(f32* out_left, f32* out_top, f32* out_right, f32* out_bottom) {
    *out_left = *out_top = *out_right = *out_bottom = 0.0f;
}
//END Display

b8 platform_system_startup(u64* memory_requirement, void* state, void* config) {
    PLATFORM_SYSTEM_CONFIG* typed_config = (PLATFORM_SYSTEM_CONFIG*)config;
    *memory_requirement = sizeof(PLATFORM_STATE);
    if (state == 0) {
        return true;
    }

    platform_windows_start(0);
    state_ptr = state;

    @autoreleasepool {

    [NSApplication sharedApplication];

    // App delegate creation
    state_ptr->app_delegate = [[ApplicationDelegate alloc] init];
    if (!state_ptr->app_delegate) {
        PRINT_ERROR("Failed to create application delegate")
        return false;
    }
    [NSApp setDelegate:state_ptr->app_delegate];

    // Window delegate creation
    state_ptr->wnd_delegate = [[WindowDelegate alloc] initWithState:state];
    if (!state_ptr->wnd_delegate) {
        PRINT_ERROR("Failed to create window delegate")
        return false;
    }

    // Window creation
    state_ptr->window = [[NSWindow alloc]
        initWithContentRect:NSMakeRect(typed_config->x, typed_config->y, typed_config->width, typed_config->height)
        styleMask:NSWindowStyleMaskMiniaturizable|NSWindowStyleMaskTitled|NSWindowStyleMaskClosable|NSWindowStyleMaskResizable
        backing:NSBackingStoreBuffered
        defer:NO];
    if (!state_ptr->window) {
        PRINT_ERROR("Failed to create window");
        return false;
    }

    // View creation
    state_ptr->view = [[ContentView alloc] initWithWindow:state_ptr->window];
    [state_ptr->view setWantsLayer:YES];

    // Layer creation
    state_ptr->handle.layer = [CAMetalLayer layer];
    if (!state_ptr->handle.layer) {
        PRINT_ERROR("Failed to create layer for view");
    }


    // Setting window properties
    [state_ptr->window setLevel:NSNormalWindowLevel];
    [state_ptr->window setContentView:state_ptr->view];
    [state_ptr->view registerForDraggedTypes:@[NSPasteboardTypeFileURL]];
    [state_ptr->window makeFirstResponder:state_ptr->view];
    [state_ptr->window setTitle:@(typed_config->application_name)];
    [state_ptr->window setDelegate:state_ptr->wnd_delegate];
    [state_ptr->window setAcceptsMouseMovedEvents:YES];
    [state_ptr->window setRestorable:NO];

    if (![[NSRunningApplication currentApplication] isFinishedLaunching])
        [NSApp run];

    // Making the app a proper UI app since we're unbundled
    [NSApp setActivationPolicy:NSApplicationActivationPolicyRegular];

    // Putting window in front on launch
    [NSApp activateIgnoringOtherApps:YES];
    [state_ptr->window makeKeyAndOrderFront:nil];

    // Handle content scaling for various fidelity displays (i.e. Retina)
    state_ptr->handle.layer.bounds = state_ptr->view.bounds;
    // It's important to set the drawableSize to the actual backing pixels. When rendering
    // full-screen, we can skip the macOS compositor if the size matches the display size.
    state_ptr->handle.layer.drawableSize = [state_ptr->view convertSizeToBacking:state_ptr->view.bounds.size];

    // In its implementation of vkGetPhysicalDeviceSurfaceCapabilitiesKHR, MoltenVK takes into
    // consideration both the size (in points) of the bounds, and the contentsScale of the
    // CAMetalLayer from which the Vulkan surface was created.
    // See also https://github.com/KhronosGroup/MoltenVK/issues/428
    state_ptr->handle.layer.contentsScale = state_ptr->view.window.backingScaleFactor;
    PRINT_DEBUG("contentScale: %f", state_ptr->handle.layer.contentsScale);

    [state_ptr->view setLayer:state_ptr->handle.layer];

    // This is set to NO by default, but is also important to ensure we can bypass the compositor
    // in full-screen mode
    // See "Direct to Display" http://metalkit.org/2017/06/30/introducing-metal-2.html.
    state_ptr->handle.layer.opaque = YES;

    // Fire off a resize event to make sure the framebuffer is the right size.
    // Again, this should be the actual backing framebuffer size (taking into account pixel density).
    const NSSize drawable_size = state_ptr->handle.layer.drawableSize;
    platform_window_resized(0, (u32)drawable_size.width, (u32)drawable_size.height, platform_display_scale_get());

    return true;

    } // autoreleasepool
}

void platform_system_shutdown(void* platform_state) {
    platform_windows_stop();
    if (state_ptr) {
    watches_free();
    @autoreleasepool {

        [state_ptr->window orderOut:nil];

        [state_ptr->window setDelegate:nil];
        [state_ptr->wnd_delegate release];

        [state_ptr->view release];
        state_ptr->view = nil;

        [state_ptr->window close];
        state_ptr->window = nil;

        [NSApp setDelegate:nil];
        [state_ptr->app_delegate release];
        state_ptr->app_delegate = nil;

        } // autoreleasepool
    }
    state_ptr = 0;
}

//START macOS clipboard
void platform_cursor_set(E_PLATFORM_CURSOR cursor) {
    if (cursor == cursor_shape || (u32)cursor >= PLATFORM_CURSOR_COUNT) return;
    cursor_shape = cursor;
    if (state_ptr && state_ptr->window && state_ptr->view) [state_ptr->window invalidateCursorRectsForView:state_ptr->view];
}

// For platform_trash.c.
b8 macos_trash(const char* path) {
    @autoreleasepool {
        NSURL* url = [NSURL fileURLWithPath:[NSString stringWithUTF8String:path]];
        return [[NSFileManager defaultManager] trashItemAtURL:url resultingItemURL:nil error:nil] ? true : false;
    }
}

b8 platform_mouse_lock(b8 lock) {
    lock = lock && state_ptr && state_ptr->window && [state_ptr->window isKeyWindow];
    if (lock == mouse_locked) return lock;
    mouse_locked = lock;
    // Keeps the cursor in place; movement still arrives as deltas.
    CGAssociateMouseAndMouseCursorPosition(!lock);
    // These count their calls, so exactly one of each.
    if (lock) [NSCursor hide];
    else [NSCursor unhide];
    return lock;
}

void platform_clipboard_set_text(const char* text, u32 length) {
    clipboard_own_set(text, length);
    @autoreleasepool {
        NSString* value = [[NSString alloc] initWithBytes:(text ? text : "") length:(text ? length : 0) encoding:NSUTF8StringEncoding];
        if (!value) return;
        NSPasteboard* board = [NSPasteboard generalPasteboard];
        [board clearContents];
        [board setString:value forType:NSPasteboardTypeString];
    }
}

void platform_clipboard_request_text(void) {
    @autoreleasepool {
        NSString* value = [[NSPasteboard generalPasteboard] stringForType:NSPasteboardTypeString];
        const char* utf8 = value ? [value UTF8String] : 0;
        if (utf8) clipboard_deliver(utf8, (u32)strlen(utf8));
        else clipboard_deliver("", 0);
    }
}
//END macOS clipboard

b8 platform_pump_messages(void) {
    if (state_ptr) {
        @autoreleasepool {

        NSEvent* event;

        for (;;) {
            event = [NSApp
                nextEventMatchingMask:NSEventMaskAny
                untilDate:[NSDate distantPast]
                inMode:NSDefaultRunLoopMode
                dequeue:YES];

            if (!event)
                break;

            [NSApp sendEvent:event];
        }

        } // autoreleasepool

        platform_update_watches();

        return !state_ptr->quit_flagged;
    }
    return true;
}

void* platform_allocate(u64 size, b8 aligned) {
    return malloc(size);
}

void platform_free(void *block, b8 aligned) {
    free(block);
}

void* platform_zero_memory(void *block, u64 size) {
    return memset(block, 0, size);
}

void* platform_copy_memory(void *dest, const void *source, u64 size) {
    return memcpy(dest, source, size);
}

void* platform_set_memory(void *dest, i32 value, u64 size) {
    return memset(dest, value, size);
}

void platform_console_write(const char *message, u8 color) {
    // FATAL,ERROR,WARN,INFO,DEBUG,TRACE
    const char* color_strings[] = {"0;41", "1;31", "1;33", "1;32", "1;34", "1;30"};
    printf("\033[%sm%s\033[0m", color_strings[color], message);
}

void platform_console_write_error(const char *message, u8 color) {
    // FATAL,ERROR,WARN,INFO,DEBUG,TRACE
    const char* color_strings[] = {"0;41", "1;31", "1;33", "1;32", "1;34", "1;30"};
    printf("\033[%sm%s\033[0m", color_strings[color], message);
}

f64 platform_get_absolute_time(void) {
    ysim_tick_guard_check("platform_get_absolute_time", "the fixed tick index or fixed_dt");
    mach_timebase_info_data_t clock_timebase;
    mach_timebase_info(&clock_timebase);

    u64 mach_absolute = mach_absolute_time();

    u64 nanos = (f64)(mach_absolute * (u64)clock_timebase.numer) / (f64)clock_timebase.denom;
    return nanos / 1.0e9; // Convert to seconds
}

void platform_sleep(u64 ms) {
#if _POSIX_C_SOURCE >= 199309L
    struct timespec ts;
    ts.tv_sec = ms / 1000;
    ts.tv_nsec = (ms % 1000) * 1000 * 1000;
    nanosleep(&ts, 0);
#else
    if (ms >= 1000) {
        sleep(ms / 1000);
    }
    usleep((ms % 1000) * 1000);
#endif
}

i32 platform_get_processor_count(void) {
    return [[NSProcessInfo processInfo] processorCount];
}

void platform_get_handle_info(u64 *out_size, void *memory) {

    *out_size = sizeof(MACOS_HANDLE_INFO);
    if (!memory) {
        return;
    }

    ycopy_memory(memory, &state_ptr->handle, *out_size);
}

// NOTE: Begin threads.

b8 ythread_create(PFN_THREAD_START start_function_ptr, void* params, b8 auto_detach, YTHREAD* out_thread) {
    if (!start_function_ptr) {
        return false;
    }

    // pthread_create uses a function pointer that returns void*, so cold-cast to this type.
    i32 result = pthread_create((pthread_t*)&out_thread->thread_id, 0, (void* (*)(void*))start_function_ptr, params);
    if (result != 0) {
        switch (result) {
            case EAGAIN:
                PRINT_ERROR("Failed to create thread: insufficient resources to create another thread.");
                return false;
            case EINVAL:
                PRINT_ERROR("Failed to create thread: invalid settings were passed in attributes..");
                return false;
            default:
                PRINT_ERROR("Failed to create thread: an unhandled error has occurred. errno=%i", result);
                return false;
        }
    }
    PRINT_DEBUG("Starting process on thread id: %#x", out_thread->thread_id);

    // Only save off the handle if not auto-detaching.
    if (!auto_detach) {
        out_thread->internal_data = platform_allocate(sizeof(u64), false);
        *(u64*)out_thread->internal_data = out_thread->thread_id;
    } else {
        // If immediately detaching, make sure the operation is a success.
        result = pthread_detach((pthread_t)out_thread->thread_id);
        if (result != 0) {
            switch (result) {
                case EINVAL:
                    PRINT_ERROR("Failed to detach newly-created thread: thread is not a joinable thread.");
                    return false;
                case ESRCH:
                    PRINT_ERROR("Failed to detach newly-created thread: no thread with the id %#x could be found.", out_thread->thread_id);
                    return false;
                default:
                    PRINT_ERROR("Failed to detach newly-created thread: an unknown error has occurred. errno=%i", result);
                    return false;
            }
        }
    }

    return true;
}

void ythread_destroy(YTHREAD* thread) {
    ythread_cancel(thread);
}

b8 ythread_join(YTHREAD* thread) {
    if (!thread || !thread->internal_data) {
        return false;
    }
    i32 result = pthread_join(*(pthread_t*)thread->internal_data, 0);
    platform_free(thread->internal_data, false);
    thread->internal_data = 0;
    thread->thread_id = 0;
    if (result != 0) {
        PRINT_ERROR("Failed to join thread. errno=%i", result);
        return false;
    }
    return true;
}

void ythread_detach(YTHREAD* thread) {
    if (thread->internal_data) {
        i32 result = pthread_detach(*(pthread_t*)thread->internal_data);
        if (result != 0) {
            switch (result) {
                case EINVAL:
                    PRINT_ERROR("Failed to detach thread: thread is not a joinable thread.");
                    break;
                case ESRCH:
                    PRINT_ERROR("Failed to detach thread: no thread with the id %#x could be found.", thread->thread_id);
                    break;
                default:
                    PRINT_ERROR("Failed to detach thread: an unknown error has occurred. errno=%i", result);
                    break;
            }
        }
        platform_free(thread->internal_data, false);
        thread->internal_data = 0;
    }
}

void ythread_cancel(YTHREAD* thread) {
    if (thread->internal_data) {
        i32 result = pthread_cancel(*(pthread_t*)thread->internal_data);
        if (result != 0) {
            switch (result) {
                case ESRCH:
                    PRINT_ERROR("Failed to cancel thread: no thread with the id %#x could be found.", thread->thread_id);
                    break;
                default:
                    PRINT_ERROR("Failed to cancel thread: an unknown error has occurred. errno=%i", result);
                    break;
            }
        }
        platform_free(thread->internal_data, false);
        thread->internal_data = 0;
        thread->thread_id = 0;
    }
}

b8 ythread_is_active(YTHREAD* thread) {
    // TODO: Find a better way to verify this.
    return thread->internal_data != 0;
}

void ythread_sleep(YTHREAD* thread, u64 ms) {
    platform_sleep(ms);
}

u64 platform_current_thread_id(void) {
    return (u64)pthread_self();
}
// NOTE: End threads.


// NOTE: Begin mutexes
b8 ymutex_create(YMUTEX* out_mutex) {
    if (!out_mutex) {
        return false;
    }

    // Initialize
    pthread_mutex_t mutex;
    i32 result = pthread_mutex_init(&mutex, 0);
    if (result != 0) {
        PRINT_ERROR("Mutex creation failure!");
        return false;
    }

    // Save off the mutex handle.
    out_mutex->internal_data = platform_allocate(sizeof(pthread_mutex_t), false);
    *(pthread_mutex_t*)out_mutex->internal_data = mutex;

    return true;
}

void ymutex_destroy(YMUTEX* mutex) {
    if (mutex) {
        i32 result = pthread_mutex_destroy((pthread_mutex_t*)mutex->internal_data);
        switch (result) {
            case 0:
                // PRINT_TRACE("Mutex destroyed.");
                break;
            case EBUSY:
                PRINT_ERROR("Unable to destroy mutex: mutex is locked or referenced.");
                break;
            case EINVAL:
                PRINT_ERROR("Unable to destroy mutex: the value specified by mutex is invalid.");
                break;
            default:
                PRINT_ERROR("An handled error has occurred while destroy a mutex: errno=%i", result);
                break;
        }

        platform_free(mutex->internal_data, false);
        mutex->internal_data = 0;
    }
}

b8 ymutex_lock(YMUTEX* mutex) {
    if (!mutex) {
        return false;
    }
    // Lock
    i32 result = pthread_mutex_lock((pthread_mutex_t*)mutex->internal_data);
    switch (result) {
        case 0:
            // Success, everything else is a failure.
            // PRINT_TRACE("Obtained mutex lock.");
            return true;
        case EOWNERDEAD:
            PRINT_ERROR("Owning thread terminated while mutex still active.");
            return false;
        case EAGAIN:
            PRINT_ERROR("Unable to obtain mutex lock: the maximum number of recursive mutex locks has been reached.");
            return false;
        case EBUSY:
            PRINT_ERROR("Unable to obtain mutex lock: a mutex lock already exists.");
            return false;
        case EDEADLK:
            PRINT_ERROR("Unable to obtain mutex lock: a mutex deadlock was detected.");
            return false;
        default:
            PRINT_ERROR("An handled error has occurred while obtaining a mutex lock: errno=%i", result);
            return false;
    }
}

b8 ymutex_unlock(YMUTEX* mutex) {
    if (!mutex) {
        return false;
    }
    if (mutex->internal_data) {
        i32 result = pthread_mutex_unlock((pthread_mutex_t*)mutex->internal_data);
        switch (result) {
            case 0:
                // PRINT_TRACE("Freed mutex lock.");
                return true;
            case EOWNERDEAD:
                PRINT_ERROR("Unable to unlock mutex: owning thread terminated while mutex still active.");
                return false;
            case EPERM:
                PRINT_ERROR("Unable to unlock mutex: mutex not owned by current thread.");
                return false;
            default:
                PRINT_ERROR("An handled error has occurred while unlocking a mutex lock: errno=%i", result);
                return false;
        }
    }

    return false;
}
// NOTE: End mutexes

const char *platform_dynamic_library_extension(void) {
    return ".dylib";
}

const char *platform_dynamic_library_prefix(void) {
    return "lib";
}

E_PLATFORM_ERROR_CODE platform_copy_file(const char *source, const char *dest, b8 overwrite_if_exists) {
    u32 flags = COPYFILE_ALL;
    if(!overwrite_if_exists) {
        flags |= overwrite_if_exists;
    }
    int result = copyfile(source, dest, 0, flags);
    if(result != 0) {
        if(result == ENOENT) {
            return PLATFORM_ERROR_FILE_NOT_FOUND;
        } else if (result == EEXIST) {
            // file exists and overwrite is off
            return PLATFORM_ERROR_FILE_EXISTS;
        } else {
            return PLATFORM_ERROR_UNKNOWN;
        }
    }
    return PLATFORM_ERROR_SUCCESS;
}

static b8 register_watch(const char *file_path, u32 *out_watch_id) {
    if (!state_ptr || !file_path || !out_watch_id) {
        if (out_watch_id) {
            *out_watch_id = INVALID_ID;
        }
        return false;
    }
    *out_watch_id = INVALID_ID;

    if (!state_ptr->watches) {
        state_ptr->watches = darray_create(MACOS_FILE_WATCH);
    }

    struct stat info;
    int result = stat(file_path, &info);
    if(result != 0) {
        if(errno == ENOENT) {
            // File doesn't exist. TODO: report?
        }
        return false;
    }

    u32 count = darray_length(state_ptr->watches);
    for (u32 i = 0; i < count; ++i) {
        MACOS_FILE_WATCH *w = &state_ptr->watches[i];
        if (w->id == INVALID_ID) {
            // Found a free slot to use.
            w->id = i;
            w->file_path = string_duplicate(file_path);
            w->last_write_time = info.st_mtime;
            *out_watch_id = i;
            return true;
        }
    }

    // If no empty slot is available, create and push a new entry.
    MACOS_FILE_WATCH w = {0};
    w.id = count;
    w.file_path = string_duplicate(file_path);
    w.last_write_time = info.st_mtime;
    *out_watch_id = count;
    darray_push(state_ptr->watches, w);

    return true;
}

static b8 unregister_watch(u32 watch_id) {
    if (!state_ptr || !state_ptr->watches) {
        return false;
    }

    u32 count = darray_length(state_ptr->watches);
    if (count == 0 || watch_id > (count - 1)) {
        return false;
    }

    MACOS_FILE_WATCH *w = &state_ptr->watches[watch_id];
    w->id = INVALID_ID;
    yfree((void *)w->file_path);
    w->file_path = 0;
    yzero_memory(&w->last_write_time, sizeof(long));

    return true;
}

static void watches_free(void) {
    if (!state_ptr->watches) return;
    const u32 count = darray_length(state_ptr->watches);
    for (u32 i = 0; i < count; ++i) {
        if (state_ptr->watches[i].file_path) yfree((void*)state_ptr->watches[i].file_path);
    }
    darray_destroy(state_ptr->watches);
    state_ptr->watches = 0;
}

b8 platform_watch_file(const char *file_path, u32 *out_watch_id) {
    return register_watch(file_path, out_watch_id);
}

b8 platform_unwatch_file(u32 watch_id) {
    return unregister_watch(watch_id);
}

static void platform_update_watches(void) {
    if (!state_ptr || !state_ptr->watches) {
        return;
    }

    u32 count = darray_length(state_ptr->watches);
    for (u32 i = 0; i < count; ++i) {
        MACOS_FILE_WATCH *f = &state_ptr->watches[i];
        if (f->id != INVALID_ID) {

            struct stat info;
            int result = stat(f->file_path, &info);
            if(result != 0) {
                if(errno == ENOENT) {
                    // File doesn't exist. Which means it was deleted. Remove the watch.
                    EVENT_CONTEXT context = {0};
                    context.data.u32[0] = f->id;
                    event_fire(EVENT_CODE_WATCHED_FILE_DELETED, 0, context);
                    PRINT_INFO("File watch id %d has been removed.", f->id);
                    unregister_watch(f->id);
                    continue;
                } else {
                    PRINT_WARNING("Some other error occurred on file watch id %d", f->id);
                }
                // NOTE: some other error has occurred. TODO: Handle?
                continue;
            }

            // Check the file time to see if it has been changed and update/notify if so.
            if (info.st_mtime - f->last_write_time != 0) {
                PRINT_TRACE("File update found.");
                f->last_write_time = info.st_mtime;
                // Notify listeners.
                EVENT_CONTEXT context = {0};
                context.data.u32[0] = f->id;
                event_fire(EVENT_CODE_WATCHED_FILE_WRITTEN, 0, context);
            }
        }
    }
}


static E_KEYS translate_keycode(u32 ns_keycode) {
    // https://boredzo.org/blog/wp-content/uploads/2007/05/IMTx-virtual-keycodes.pdf
    // https://learn.microsoft.com/en-us/windows/win32/inputdev/virtual-key-codes
    switch (ns_keycode) {
        case 0x52:
            return KEY_NUMPAD0;
        case 0x53:
            return KEY_NUMPAD1;
        case 0x54:
            return KEY_NUMPAD2;
        case 0x55:
            return KEY_NUMPAD3;
        case 0x56:
            return KEY_NUMPAD4;
        case 0x57:
            return KEY_NUMPAD5;
        case 0x58:
            return KEY_NUMPAD6;
        case 0x59:
            return KEY_NUMPAD7;
        case 0x5B:
            return KEY_NUMPAD8;
        case 0x5C:
            return KEY_NUMPAD9;

        case 0x12:
            return KEY_1;
        case 0x13:
            return KEY_2;
        case 0x14:
            return KEY_3;
        case 0x15:
            return KEY_4;
        case 0x17:
            return KEY_5;
        case 0x16:
            return KEY_6;
        case 0x1A:
            return KEY_7;
        case 0x1C:
            return KEY_8;
        case 0x19:
            return KEY_9;
        case 0x1D:
            return KEY_0;

        case 0x00:
            return KEY_A;
        case 0x0B:
            return KEY_B;
        case 0x08:
            return KEY_C;
        case 0x02:
            return KEY_D;
        case 0x0E:
            return KEY_E;
        case 0x03:
            return KEY_F;
        case 0x05:
            return KEY_G;
        case 0x04:
            return KEY_H;
        case 0x22:
            return KEY_I;
        case 0x26:
            return KEY_J;
        case 0x28:
            return KEY_K;
        case 0x25:
            return KEY_L;
        case 0x2E:
            return KEY_M;
        case 0x2D:
            return KEY_N;
        case 0x1F:
            return KEY_O;
        case 0x23:
            return KEY_P;
        case 0x0C:
            return KEY_Q;
        case 0x0F:
            return KEY_R;
        case 0x01:
            return KEY_S;
        case 0x11:
            return KEY_T;
        case 0x20:
            return KEY_U;
        case 0x09:
            return KEY_V;
        case 0x0D:
            return KEY_W;
        case 0x07:
            return KEY_X;
        case 0x10:
            return KEY_Y;
        case 0x06:
            return KEY_Z;

        case 0x27:
            return KEY_APOSTROPHE;
        case 0x2A:
            return KEY_BACKSLASH;
        case 0x2B:
            return KEY_COMMA;
        case 0x18:
            return KEY_EQUAL; // Equal/Plus
        case 0x32:
            return KEY_GRAVE;
        case 0x21:
            return KEY_LBRACKET;
        case 0x1B:
            return KEY_MINUS;
        case 0x2F:
            return KEY_PERIOD;
        case 0x1E:
            return KEY_RBRACKET;
        case 0x29:
            return KEY_SEMICOLON;
        case 0x2C:
            return KEY_SLASH;
        case 0x0A:
            return KEYS_MAX_KEYS; // ?

        case 0x33:
            return KEY_BACKSPACE;
        case 0x39:
            return KEY_CAPITAL;
        case 0x75:
            return KEY_DELETE;
        case 0x7D:
            return KEY_DOWN;
        case 0x77:
            return KEY_END;
        case 0x24:
            return KEY_ENTER;
        case 0x35:
            return KEY_ESCAPE;
        case 0x7A:
            return KEY_F1;
        case 0x78:
            return KEY_F2;
        case 0x63:
            return KEY_F3;
        case 0x76:
            return KEY_F4;
        case 0x60:
            return KEY_F5;
        case 0x61:
            return KEY_F6;
        case 0x62:
            return KEY_F7;
        case 0x64:
            return KEY_F8;
        case 0x65:
            return KEY_F9;
        case 0x6D:
            return KEY_F10;
        case 0x67:
            return KEY_F11;
        case 0x6F:
            return KEY_F12;
        case 0x69:
            return KEY_PRINT;
        case 0x6B:
            return KEY_F14;
        case 0x71:
            return KEY_F15;
        case 0x6A:
            return KEY_F16;
        case 0x40:
            return KEY_F17;
        case 0x4F:
            return KEY_F18;
        case 0x50:
            return KEY_F19;
        case 0x5A:
            return KEY_F20;
        case 0x73:
            return KEY_HOME;
        case 0x72:
            return KEY_INSERT;
        case 0x7B:
            return KEY_LEFT;
        case 0x3A:
            return KEY_LALT;
        case 0x3B:
            return KEY_LCONTROL;
        case 0x38:
            return KEY_LSHIFT;
        case 0x37:
            return KEY_LSUPER;
        case 0x6E:
            return KEY_APPS; // Menu
        case 0x47:
            return KEY_NUMLOCK;
        case 0x79:
            return KEY_PAGEDOWN;
        case 0x74:
            return KEY_PAGEUP;
        case 0x7C:
            return KEY_RIGHT;
        case 0x3D:
            return KEY_RALT;
        case 0x3E:
            return KEY_RCONTROL;
        case 0x3C:
            return KEY_RSHIFT;
        case 0x36:
            return KEY_RSUPER;
        case 0x31:
            return KEY_SPACE;
        case 0x30:
            return KEY_TAB;
        case 0x7E:
            return KEY_UP;

        case 0x45:
            return KEY_ADD;
        case 0x41:
            return KEY_DECIMAL;
        case 0x4B:
            return KEY_DIVIDE;
        case 0x4C:
            return KEY_ENTER;
        case 0x51:
            return KEY_NUMPAD_EQUAL;
        case 0x43:
            return KEY_MULTIPLY;
        case 0x4E:
            return KEY_SUBTRACT;

        default:
            return KEYS_MAX_KEYS;
    }
}


// Bit masks for left and right versions of these keys.
#define MACOS_LSHIFT_MASK (1 << 1)
#define MACOS_RSHIFT_MASK (1 << 2)
#define MACOS_LCTRL_MASK (1 << 0)
#define MACOS_RCTRL_MASK (1 << 13)
#define MACOS_LCOMMAND_MASK (1 << 3)
#define MACOS_RCOMMAND_MASK (1 << 4)
#define MACOS_LALT_MASK (1 << 5)
#define MACOS_RALT_MASK (1 << 6)

static void handle_modifier_key(
    u32 ns_keycode,
    u32 ns_key_mask,
    u32 ns_l_keycode,
    u32 ns_r_keycode,
    u32 k_l_keycode,
    u32 k_r_keycode,
    u32 modifier_flags,
    u32 l_mod,
    u32 r_mod,
    u32 l_mask,
    u32 r_mask) {
    if(modifier_flags & ns_key_mask){
        // Check left variant
        if(modifier_flags & l_mask) {
            if(!(state_ptr->modifier_key_states & l_mod)) {
                state_ptr->modifier_key_states |= l_mod;
                // Report the keypress
                input_process_key(k_l_keycode, true);
            }
        }

        // Check right variant
        if(modifier_flags & r_mask) {
            if(!(state_ptr->modifier_key_states & r_mod)) {
                state_ptr->modifier_key_states |= r_mod;
                // Report the keypress
                input_process_key(k_r_keycode, true);
            }
        }
    } else {
        if(ns_keycode == ns_l_keycode) {
            if(state_ptr->modifier_key_states & l_mod) {
                state_ptr->modifier_key_states &= ~(l_mod);
                // Report the release.
                input_process_key(k_l_keycode, false);
            }
        }

        if(ns_keycode == ns_r_keycode) {
            if(state_ptr->modifier_key_states & r_mod) {
                state_ptr->modifier_key_states &= ~(r_mod);
                // Report the release.
                input_process_key(k_r_keycode, false);
            }
        }
    }
}

static void handle_modifier_keys(u32 ns_keycode, u32 modifier_flags) {
    // Shift
    handle_modifier_key(
        ns_keycode,
        NSEventModifierFlagShift,
        0x38,
        0x3C,
        KEY_LSHIFT,
        KEY_RSHIFT,
        modifier_flags,
        MACOS_MODIFIER_KEY_LSHIFT,
        MACOS_MODIFIER_KEY_RSHIFT,
        MACOS_LSHIFT_MASK,
        MACOS_RSHIFT_MASK);

    PRINT_TRACE("modifier flags keycode: %u", ns_keycode);

    // Ctrl
    handle_modifier_key(
        ns_keycode,
        NSEventModifierFlagControl,
        0x3B,
        0x3E,
        KEY_LCONTROL,
        KEY_RCONTROL,
        modifier_flags,
        MACOS_MODIFIER_KEY_LCTRL,
        MACOS_MODIFIER_KEY_RCTRL,
        MACOS_LCTRL_MASK,
        MACOS_RCTRL_MASK);

    // Alt/Option
    handle_modifier_key(
        ns_keycode,
        NSEventModifierFlagOption,
        0x3A,
        0x3D,
        KEY_LALT,
        KEY_RALT,
        modifier_flags,
        MACOS_MODIFIER_KEY_LOPTION,
        MACOS_MODIFIER_KEY_ROPTION,
        MACOS_LALT_MASK,
        MACOS_RALT_MASK);

    // Command/Super
    handle_modifier_key(
        ns_keycode,
        NSEventModifierFlagCommand,
        0x37,
        0x36,
        KEY_LSUPER,
        KEY_RSUPER,
        modifier_flags,
        MACOS_MODIFIER_KEY_LCOMMAND,
        MACOS_MODIFIER_KEY_RCOMMAND,
        MACOS_LCOMMAND_MASK,
        MACOS_RCOMMAND_MASK);

    // Caps lock - handled a bit differently than other keys.
    if(ns_keycode == 0x39) {
        if(modifier_flags & NSEventModifierFlagCapsLock) {
            // Report as a keypress. This notifies the system
            // that caps lock has been turned on.
            input_process_key(KEY_CAPITAL, true);
        } else {
            // Report as a release. This notifies the system
            // that caps lock has been turned off.
            input_process_key(KEY_CAPITAL, false);
        }
    }
}

#endif
