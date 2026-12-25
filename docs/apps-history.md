# Cross-Platform Apps: what is done

Finished steps of [roadmap-apps.md](roadmap-apps.md), with how they work, what was decided, and how they were checked.

## File dialogs, notifications and tray icon (2026-12-25)

`engine/src/platform/platform_shell.h`, on Linux (X11 and Wayland) and Windows. In the testbed: General > System.

- **Use:** a request returns at once. What the user does comes later as an event on the main thread: `EVENT_CODE_FILE_DIALOG`, `EVENT_CODE_NOTIFICATION`, `EVENT_CODE_TRAY`. Paths are read with `platform_file_dialog_path_get` during the event.
- **Whether the desktop has it:** `platform_shell_support_get`. The first question starts the connection on Linux and gives `PLATFORM_SHELL_CHECKING`; requests are taken meanwhile. `EVENT_CODE_SHELL_SUPPORT` tells when it changes, such as when a panel starts.
- **Cost if unused:** none. No thread, connection or library before the first call.

**Rules:**
- One file dialog per window. A second request for the same window gives `PLATFORM_ERROR_LIMIT_REACHED`.
- Each dialog is answered exactly once. Cancelled is an answer. If its window closes or the program cancels it, that answer comes at once. If the program ends, there is none.
- On Windows a dialog blocks clicks into its window, as usual there. Frames go on.
- For saving, Windows adds the extension of the chosen filter. Portals on Linux don't.
- Windows shows one notification at a time, and the next one closes it. It needs an icon next to the clock for that, so a program without a tray icon has one for as long as the notification.

**How it works:**
- `platform_shell.c` keeps the requests and is the same everywhere. Each platform gives a `PLATFORM_SHELL_BACKEND`.
- **Linux** (`shell_linux.c`): one thread speaks D-Bus: to the desktop portal for dialogs, to `org.freedesktop.Notifications`, and to a `StatusNotifierWatcher` for the tray, whose menu it answers itself (`com.canonical.dbusmenu`). If a service goes away, its open dialogs are answered as failed, and the tray icon comes back with the panel. Plain GNOME has no tray without an extension.
- **Wayland:** the portal gets the window's name through `xdg-foreign`. Without that protocol the dialog opens on its own.
- **Windows** (`win32_shell.c`): each dialog has a thread, because `IFileDialog` only returns when it is closed. Notifications and the tray share another one, because Explorer can take seconds to answer and an open menu keeps its thread.
- **At the end** of the program both wait 1 to 2 seconds at most for a system that hangs, then go on without it.

**Decided by the owner:** libdbus is loaded when it is needed and isn't linked (`dbus_loader.h`).

**Fixed on the way:** on Windows, files whose path has letters outside the system's old encoding, such as Arabic, couldn't be opened, saved, listed or watched (`filesystem.c`).

**Checked:**
- Linux on a D-Bus session of its own with a made-up portal, notification service and tray host, under X11 (Vulkan and WebGPU) and on sway (WebGPU): each kind of dialog, spaces and Arabic in names, English and Arabic, a second window, R and B with a dialog open, a portal that is missing, fails, is slow, hangs or goes away, and the program's end with a dialog open. The D-Bus part also ran under the address and thread sanitizers.
- Windows with Wine: the same with its own dialogs, tray and balloons. Wine never tells about clicks on balloons, so a small program sent those messages.
- **Not tried:** the dialogs and trays of real desktops, and a real Windows.
- **Tests:** `test/src/platform/shell_tests.c`.
