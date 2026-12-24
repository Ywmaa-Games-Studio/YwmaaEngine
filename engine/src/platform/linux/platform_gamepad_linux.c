#include "platform/platform_gamepad.h"

#if defined(YPLATFORM_LINUX) && !defined(YPLATFORM_ANDROID)

// Before <linux/input.h>: its KEY_ macros would break the E_KEYS enum.
#include "core/logger.h"
#include "core/ymemory.h"
#include "input/input.h"
#include "platform/linux/gamepad_evdev.h"

#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <linux/input.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/inotify.h>
#include <sys/ioctl.h>
#include <unistd.h>

// Reads /dev/input/event* directly. The desktop gives the logged-in user access to gamepads;
// other devices usually can't be opened, and are skipped.

#define DEVICE_DIRECTORY "/dev/input"
#define EVENT_NAME_LENGTH 32

typedef struct GAMEPAD_DEVICE {
    b8 open;
    int fd;
    char name[EVENT_NAME_LENGTH];  // "event5"
    i32 rumble_id;                 // -1: none uploaded yet
    b8 can_rumble;
    b8 dropped;                    // the kernel lost events; read it all again at the next report
    INPUT_GAMEPAD_INFO info;
    EVDEV_GAMEPAD gamepad;
} GAMEPAD_DEVICE;

static struct {
    b8 started;
    int watch_fd;  // tells when devices come and go, -1 if unavailable
    GAMEPAD_DEVICE devices[INPUT_MAX_GAMEPADS];
} state = {.watch_fd = -1};

//START Finding devices
// A look at sysfs first: opening and closing every keyboard and mouse is slow.
static b8 sysfs_may_be_gamepad(const char* event_name) {
    char path[128];
    snprintf(path, sizeof(path), "/sys/class/input/%s/device/capabilities/key", event_name);
    FILE* file = fopen(path, "r");
    if (!file) return true;  // no sysfs: ask the device itself
    // Words of the key bits in hexadecimal, the highest first.
    unsigned long words[16];
    u32 count = 0;
    while (count < 16 && fscanf(file, "%lx", &words[count]) == 1) ++count;
    fclose(file);
    const u32 word_bits = sizeof(unsigned long) * 8;
    const u32 word = BTN_GAMEPAD / word_bits;
    return word < count && ((words[count - 1 - word] >> (BTN_GAMEPAD % word_bits)) & 1);
}

static b8 driver_is_xpad(const char* event_name) {
    char path[128];
    char target[256];
    snprintf(path, sizeof(path), "/sys/class/input/%s/device/device/driver", event_name);
    ssize_t length = readlink(path, target, sizeof(target) - 1);
    if (length <= 0) return false;
    target[length] = 0;
    const char* name = strrchr(target, '/');
    return name && strcmp(name + 1, "xpad") == 0;
}

// Reads the whole state: at the start, and after the kernel dropped events.
static void device_sync(GAMEPAD_DEVICE* device) {
    u8 keys[EVDEV_KEY_COUNT / 8] = {0};
    if (ioctl(device->fd, EVIOCGKEY(sizeof(keys)), keys) >= 0) {
        for (u32 code = BTN_GAMEPAD; code < EVDEV_KEY_COUNT; ++code) {
            evdev_gamepad_event(&device->gamepad, EV_KEY, (u16)code, (keys[code / 8] >> (code % 8)) & 1);
        }
    }
    for (u32 code = 0; code < EVDEV_ABS_COUNT; ++code) {
        struct input_absinfo info;
        // Hats too: they have no target axis, but set the d-pad. Absent axes give an error.
        const b8 used = device->gamepad.axis_targets[code] != 0 || code == ABS_HAT0X || code == ABS_HAT0Y;
        if (used && ioctl(device->fd, EVIOCGABS(code), &info) >= 0 && info.maximum > info.minimum) {
            evdev_gamepad_event(&device->gamepad, EV_ABS, (u16)code, info.value);
        }
    }
}

static void device_open(const char* event_name) {
    u32 slot = INPUT_MAX_GAMEPADS;
    for (u32 i = 0; i < INPUT_MAX_GAMEPADS; ++i) {
        if (!state.devices[i].open) {
            if (slot == INPUT_MAX_GAMEPADS) slot = i;
        } else if (strcmp(state.devices[i].name, event_name) == 0) {
            return;
        }
    }
    if (slot == INPUT_MAX_GAMEPADS || strlen(event_name) >= EVENT_NAME_LENGTH || !sysfs_may_be_gamepad(event_name)) return;

    char path[128];
    snprintf(path, sizeof(path), DEVICE_DIRECTORY "/%s", event_name);
    b8 writable = true;  // needed for rumble
    int fd = open(path, O_RDWR | O_NONBLOCK | O_CLOEXEC);
    if (fd < 0) {
        writable = false;
        fd = open(path, O_RDONLY | O_NONBLOCK | O_CLOEXEC);
    }
    if (fd < 0) return;

    EVDEV_CAPS caps = {0};
    struct input_id id = {0};
    ioctl(fd, EVIOCGBIT(EV_KEY, sizeof(caps.keys)), caps.keys);
    ioctl(fd, EVIOCGBIT(EV_ABS, sizeof(caps.axes)), caps.axes);
    ioctl(fd, EVIOCGID, &id);
    for (u32 code = 0; code < EVDEV_ABS_COUNT; ++code) {
        struct input_absinfo info;
        if (((caps.axes[code / 8] >> (code % 8)) & 1) && ioctl(fd, EVIOCGABS(code), &info) >= 0) {
            caps.axis_min[code] = info.minimum;
            caps.axis_max[code] = info.maximum;
        }
    }
    caps.swap_north_west = id.vendor == INPUT_VENDOR_MICROSOFT || id.vendor == INPUT_VENDOR_VALVE || driver_is_xpad(event_name);

    GAMEPAD_DEVICE device = {.open = true, .fd = fd, .rumble_id = -1};
    if (!evdev_gamepad_init(&caps, &device.gamepad)) {
        close(fd);
        return;
    }
    snprintf(device.name, sizeof(device.name), "%s", event_name);
    if (ioctl(fd, EVIOCGNAME(sizeof(device.info.name) - 1), device.info.name) < 0) snprintf(device.info.name, sizeof(device.info.name), "Gamepad");
    device.info.vendor = id.vendor;
    device.info.product = id.product;
    u8 effects[FF_CNT / 8 + 1] = {0};
    device.can_rumble = writable && ioctl(fd, EVIOCGBIT(EV_FF, sizeof(effects)), effects) >= 0 && ((effects[FF_RUMBLE / 8] >> (FF_RUMBLE % 8)) & 1);
    device_sync(&device);
    state.devices[slot] = device;
    PRINT_INFO("Gamepad %u connected: %s (%04x:%04x, %s).", slot, device.info.name, id.vendor, id.product, event_name);
}

static void device_close(u32 slot) {
    GAMEPAD_DEVICE* device = &state.devices[slot];
    PRINT_INFO("Gamepad %u disconnected: %s.", slot, device->info.name);
    close(device->fd);
    *device = (GAMEPAD_DEVICE){0};
}

static b8 is_event_name(const char* name) {
    return strncmp(name, "event", 5) == 0;
}

static void devices_find(void) {
    DIR* directory = opendir(DEVICE_DIRECTORY);
    if (!directory) return;
    // By number, so the pads keep their order from run to run.
    u32 numbers[128];
    u32 count = 0;
    struct dirent* entry;
    while ((entry = readdir(directory)) && count < 128) {
        if (!is_event_name(entry->d_name)) continue;
        u32 number = (u32)strtoul(entry->d_name + 5, 0, 10);
        u32 at = count++;
        for (; at > 0 && numbers[at - 1] > number; --at) numbers[at] = numbers[at - 1];
        numbers[at] = number;
    }
    closedir(directory);
    for (u32 i = 0; i < count; ++i) {
        char name[EVENT_NAME_LENGTH];
        snprintf(name, sizeof(name), "event%u", numbers[i]);
        device_open(name);
    }
}

static void watch_update(void) {
    if (state.watch_fd < 0) return;
    _Alignas(struct inotify_event) char buffer[4096];
    ssize_t length;
    while ((length = read(state.watch_fd, buffer, sizeof(buffer))) > 0) {
        for (char* at = buffer; at < buffer + length;) {
            const struct inotify_event* event = (const struct inotify_event*)at;
            if (event->mask & IN_Q_OVERFLOW) devices_find();
            // A new device first can't be opened; access is given a moment later (IN_ATTRIB).
            else if (event->len > 0 && is_event_name(event->name)) device_open(event->name);
            at += sizeof(struct inotify_event) + event->len;
        }
    }
}
//END Finding devices

static void device_read(u32 slot) {
    GAMEPAD_DEVICE* device = &state.devices[slot];
    struct input_event events[64];
    for (;;) {
        ssize_t length = read(device->fd, events, sizeof(events));
        if (length < 0 && errno == EINTR) continue;
        if (length < 0 && errno != EAGAIN) {
            device_close(slot);  // ENODEV: unplugged
            return;
        }
        if (length <= 0) return;
        for (u32 i = 0; i < (u32)length / sizeof(events[0]); ++i) {
            const struct input_event* event = &events[i];
            if (event->type == EV_SYN && event->code == SYN_DROPPED) {
                device->dropped = true;
            } else if (event->type == EV_SYN && event->code == SYN_REPORT) {
                if (device->dropped) device_sync(device);
                device->dropped = false;
                // Each report on its own, so a tap within one frame isn't lost.
                input_process_gamepad(slot, device->gamepad.buttons, device->gamepad.axes);
            } else if (!device->dropped) {
                evdev_gamepad_event(&device->gamepad, event->type, event->code, event->value);
            }
        }
    }
}

void platform_gamepads_update(void) {
    if (!state.started) {
        state.started = true;
        // Watch before looking, so nothing is missed in between.
        state.watch_fd = inotify_init1(IN_NONBLOCK | IN_CLOEXEC);
        if (state.watch_fd >= 0) inotify_add_watch(state.watch_fd, DEVICE_DIRECTORY, IN_CREATE | IN_ATTRIB);
        devices_find();
    }
    for (u32 i = 0; i < INPUT_MAX_GAMEPADS; ++i) {
        if (!state.devices[i].open) continue;
        input_process_gamepad_connected(i, &state.devices[i].info);
        device_read(i);
    }
    // After reading, which closes unplugged ones: a new device can have the same name.
    watch_update();
    for (u32 i = 0; i < INPUT_MAX_GAMEPADS; ++i) {
        GAMEPAD_DEVICE* device = &state.devices[i];
        if (device->open) {
            // Also the state as it is, for input that missed the changes (a replay, no focus).
            input_process_gamepad_connected(i, &device->info);
            input_process_gamepad(i, device->gamepad.buttons, device->gamepad.axes);
        } else {
            input_process_gamepad_disconnected(i);
        }
    }
}

void platform_gamepads_shutdown(void) {
    for (u32 i = 0; i < INPUT_MAX_GAMEPADS; ++i) {
        if (state.devices[i].open) close(state.devices[i].fd);  // stops its rumble as well
        state.devices[i] = (GAMEPAD_DEVICE){0};
    }
    if (state.watch_fd >= 0) close(state.watch_fd);
    state.watch_fd = -1;
    state.started = false;
}

b8 platform_gamepad_rumble(u32 index, f32 low, f32 high, f32 seconds) {
    if (index >= INPUT_MAX_GAMEPADS) return false;
    GAMEPAD_DEVICE* device = &state.devices[index];
    if (!device->open || !device->can_rumble) return false;

    struct ff_effect effect = {0};
    effect.type = FF_RUMBLE;
    effect.id = (i16)device->rumble_id;
    effect.u.rumble.strong_magnitude = (u16)(low * 65535.0f);
    effect.u.rumble.weak_magnitude = (u16)(high * 65535.0f);
    effect.replay.length = (u16)(seconds * 1000.0f);
    if (ioctl(device->fd, EVIOCSFF, &effect) < 0) return false;
    device->rumble_id = effect.id;

    struct input_event play = {0};
    play.type = EV_FF;
    play.code = (u16)effect.id;
    play.value = (low > 0.0f || high > 0.0f) && seconds > 0.0f ? 1 : 0;
    return write(device->fd, &play, sizeof(play)) == (ssize_t)sizeof(play);
}

#endif
