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
- For saving, Windows and the program's own dialog add the extension of the chosen filter. Portals on Linux don't.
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

### The program's own file dialog (2026-12-25)

Drawn by `ywmaa_ui`. It opens by itself where the system has no file dialog, such as Linux without a portal, or when the system's one fails. `is_own` in `PLATFORM_FILE_DIALOG_CONFIG` asks for it always. For the program it is the same request with the same answers. In the testbed: General > System > The program's own dialogs.

- **It has:** the user's folders and the drives, a path to click or type, back, forward and up, search, a new folder, hidden files, sorting by name, size and date, and several files at once. Saving asks before it replaces a file. English and Arabic.
- **By keyboard:** arrows, Page Up and Down, Home and End move, with Shift for a range. Letters find a file. Enter opens, Backspace goes up, Ctrl+A marks all files, Escape cancels. `/` or `~` starts a path, on Windows also `C:`.
- **Where:** in a window of the system that belongs to the window that asked. Where a program has no such windows, and in VR, it is inside the main window. Not on web and Android, whose files work differently.
- **For the editor:** the list is a widget of its own, `ui_file_picker` (`ui_file_picker.h`), and can also be in a pane.

**How it works:**
- `io/folder_view.h` reads, sorts and makes folders on threads of its own. A disk that doesn't answer never stops a frame, and the program can end meanwhile. "file 9" comes before "file 10".
- `ywmaa_ui_file_dialog.c` gives the UI's dialog to `platform_shell_own_dialog_set`. A program with another UI can give its own there.
- `platform_window_open` has an `owner`: the window that a new one belongs to and stays in front of.

**Decided by the owner:** without a portal there is a dialog of our own, instead of only "unsupported".

**Checked:**
- X11 (Vulkan and WebGPU), sway (WebGPU) and Wine (Vulkan): opening and saving, names with spaces and Arabic, B and R with it open, and the program's end with it open. On X11 also a folder with 20,000 files, a new folder, the language changing while it is open, a second window that closes, and a portal that refuses or goes away. A frame takes as long with it open as without.
- `folder_view.c` ran under the address and thread sanitizers.
- **Not tried:** inside the main window and in VR on a screen, network drives, macOS, and a real Windows.
- **Tests:** `folder_view_tests.c`, `ui_file_picker_tests.c`, `shell_tests.c`, and the pictures `file-picker*`.

## The system's theme and reduced motion (2026-12-26)

A program looks as the user chose for the whole desktop, and changes with it while it runs. On Linux and Windows. In the testbed: General > System > Follow the system.

- **Use:** one call, `ui_theme_follow_system(&light, &dark)`. The theme follows, and with reduced motion the UI's animations stop. Without ywmaa_ui: `platform_appearance_get` and `EVENT_CODE_APPEARANCE`.
- **Reduced motion** (`ui_motion_reduce_set`): hovers and switches change at once, toasts don't fade, and a progress bar without an end gets brighter and darker instead of moving. Scrolling on with a finger stays.
- **What the system says:** light, dark or unknown, and full, reduced or unknown. A user without a preference counts as light, because GNOME reports its light theme that way. With "unknown" the program's theme stays.
- **Cost if unused:** none, as for the rest of `platform_shell.h`.
- **At the start** no frame waits for the answer, which takes some milliseconds on Linux. A program that remembers its last theme avoids a flash.

**How it works:**
- **Linux:** the portal's `Settings`, on the thread that is there for the dialogs. Reduced motion is said in one of three places: `reduced-motion` in new portals, `enable-animations` on GNOME, and `AnimationDurationFactor` 0 on KDE. If the portal goes away, the last values stay.
- **Windows:** `AppsUseLightTheme` in the registry (since Windows 10 1809) and `SPI_GETCLIENTAREAANIMATION`, read again after `WM_SETTINGCHANGE`.

**Decided by the owner:** the program asks for it with one call. Qt and GTK always follow, but on Linux that would start D-Bus in every program.

**Checked:**
- Linux with a made-up portal: every value, as each desktop says it, changed while the program runs; a portal that is missing, slow, hangs, goes away or is replaced by another; R and B while it follows.
- Windows with Wine: the theme while it runs, and reduced motion at the start. Wine doesn't tell a running program when that one changes.
- **Not tried:** real desktops and a real Windows.
- **Tests:** `shell_tests.c` and `ui_widget_tests.c`.
