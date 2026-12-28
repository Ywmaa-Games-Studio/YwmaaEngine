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

## The system's file dialogs on web (2026-12-26)

The same request and the same event as on Linux and Windows. In the testbed: General > System.

- **What the program gets:** no path, but an address such as `picked://3/My photo.png`, because browsers don't tell where a file is. Everything in `io/filesystem.h` takes it. A chosen folder works like a mount: `picked://4/Pictures/2026/a.png`.
- **Without waiting:** `filesystem_read_async` reads a part of any file, also one with a real path, and answers with `EVENT_CODE_FILE_READ`.
- **Saving** ends after `filesystem_close`. `EVENT_CODE_FILE_SAVED` then says whether it worked. Real paths have no such event.
- **Which dialogs there are:** `platform_file_dialog_has`. **Whether a folder can be written:** `filesystem_is_writable`.
- **When the program is done with a file:** `filesystem_release` gives its memory back.

| | Chromium | Firefox |
|---|---|---|
| Open one or several | yes | yes |
| Save | where the user wants | a download: the program only hears that the browser has it |
| Folder | read and write, after the browser asks | read only |

**Rules:**
- A browser only shows a dialog shortly after a click or a key. Otherwise the answer is "failed".
- Files up to 256 MB for one dialog are in memory before the event, and any thread can open them. Bigger ones, and files in a folder, stay on the disk: only other threads than the main one can open them, because a browser doesn't let that one wait. `filesystem_read_async` works for all.
- Access ends with the page.
- An empty folder is answered as cancelled in Firefox, which says nothing else about it. In Chromium, so is "Don't allow" when it asks about changing files.
- Only endings work as filters (`*.png`). With others, such as `report*.txt`, the user sees all files.
- The program can't close the browser's dialog. After `platform_file_dialog_cancel`, what is chosen there is ignored.

**How it works:**
- `io/picked.c` keeps what was chosen, and each platform gives the streams (`PICKED_BACKEND`). `platform/web/shell_web.c` has the page's side.
- Opening is an `<input type="file">`. Browsers that don't tell about cancelling are noticed by the next click or key in the page.
- While something is being saved, the browser asks before the page is closed.

**Decided by the owner:** addresses that the filesystem opens instead of handing over contents, plus one asynchronous call; the loaders stay as they are. The limit of 256 MB. Saving on close with an event. Access for this run only, and read-only folders in Firefox.

**Checked** with real clicks in Chromium 159 and Firefox 162, each with a profile and screen of its own:
- One file, several, saving, cancelling and folders, with spaces and Arabic in names, and the testbed in Arabic. Checksums of what was read and saved are those of the files on the disk.
- 1.1 GB: read in 22 s, 4 MiB each time. Frames took 67 ms instead of 60 in the middle, the longest 214 ms, on a screen without a real GPU output. Opening it on the main thread fails with a message.
- Saving 100 MB from the main thread and 300 MB from another one.
- Made up in Chromium: no pickers, so that it has to be a download and a read-only folder; a browser that never tells about cancelling; a dialog without a click.
- **Size:** app.js 257 to 271 KB, app.wasm 2,093 to 2,111 KB. **Memory:** the same until the first dialog.
- **Not tried:** Safari, browsers on phones, a page inside another site's page.
- **Tests:** `test/src/io/picked_tests.c`, `shell_tests.c`.

## The system's file dialogs on Android (2026-12-26)

The same request, the same event and the same `picked://` addresses as on web. In the testbed: General > System. No new permission and no new library.

- **Reading, one or several:** any thread can open a chosen file, also a big one: it is read straight from where it is.
- **Saving:** the chosen file gets its content after `filesystem_close`, on another thread. `EVENT_CODE_FILE_SAVED` says whether it worked.
- **A folder** can be listed, read and written, with what is in it.
- **If Android stops the app while the dialog is open,** it is started again when the user has chosen, and gets the answer as usual. The program knows it only by the request's `purpose`, so give it one.
- **In the background the app now goes on living,** also without a dialog. Before, it ended as soon as another app covered it. The renderer is rebuilt when it comes back (`engine_window_lost`), and nothing is drawn or updated until then.

**Rules:**
- The dialog has no list of filters to choose from, so it shows the files of all of them. With "all files" among them, or an ending that Android doesn't know, it shows everything.
- When the name for saving is taken, Android adds a number to it: `My notes (1).txt`.
- The user can't choose everything as a folder: Android refuses `Download` itself and the top of the storage, but not folders in them.
- Starting the app again from its icon while the dialog is open closes it. The answer is cancelled.
- Access ends with the program.
- Of a folder with a great many files, those that were found within 3 seconds (at most 10,000) are known at the start. The other folders are read when they are asked for.

**How it works:**
- `android/src/FileDialogs.java` opens each dialog from a fragment without a view. Android brings that back with the app and gives it the answer. `shell_android.c` keeps answers until the engine is ready. A small file in the app's own folder says that there was a dialog.
- What is written goes to a file of the app first, so the chosen one is never half written because the program stopped. Files that can't jump, such as some from a cloud, are copied before they are read.

**Decided by the owner:** see web. The loaders and `io/filesystem.h` are the same for both.

**Checked** on a phone (Redmi Note 13 Pro+, Mali-G610), with real taps in Android's own dialog:
- One file, two at once, saving, cancelling, a folder, and a file written into it, with spaces and Arabic in names, and the testbed in Arabic. Checksums are those of the files on the phone, and what was saved was read outside the app.
- 200 MB read in 1.5 s with `filesystem_read_async`.
- The app was stopped with the dialog open: a new process got the answer and read the file.
- Three taps at once open one dialog. Home and the app's icon while it is open: cancelled, once.
- Home and back, 3 times slowly and once very quickly, each with Vulkan, WebGPU, and the Render Thread forced on. The renderer is back after about 0.5 s. In the background the app uses 0.1% of a core.
- **Cost while unused,** the testbed with and without this, in turns: start until the renderer is ready 0.70 and 0.74 s (single runs differ by 0.1 s), memory 843.8 and 844.8 MB, the APK 25 KB bigger. An APK that was signed by hand reads 2 to 3 MB lower than one from the build, because Android prepares its Java code differently: compare only APKs signed in the same way.
- **Not tried:** files in a cloud, an SD card, other phones and Android versions, turning the phone while the dialog is open, `platform_file_dialog_cancel` by the program, and the headset, where the code is the same but the dialog is a window in the room.
- **Tests:** `test/src/io/picked_tests.c`, `shell_tests.c`, with a made-up system.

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

## Dragging files and text out (2026-12-26)

One or several files, and text, from any box of the UI into other programs, on Linux (X11 and Wayland) and Windows. In the testbed: General > System > "Drag out two files" and "Drag out a text", and the Notes pane of the editor mock-up, also when it is a window of its own.

- **Use:** `ui_drag_out(box, &content)` in every frame, with full paths, a text, or both. How to use it: [UISystem.md](UISystem.md), section 8, "Interaction".
- **Answer, once, in the frame after the end:** another program took a copy, it was dropped, or it was cancelled. Programs only get to copy; nothing is moved or deleted.
- **In the program's own windows** it is a normal typed drag for `ui_drop_target`. Without a type they get the files as from a file manager.
- **Cost if unused:** none. Windows' OLE starts with the first drag, X11 and Wayland make nothing before it.

**How it works:**
- `platform_drag_out.c` keeps a copy of the paths and the text, because other programs can ask after the drop. The backend's part is `drag_out_begin`.
- **The own windows never use the system's way:** the platform layer finds the window under the pointer itself, as for docked tabs. On Wayland they know the drag by a private type.
- **X11:** XDND, with `XdndProxy`. The keyboard is grabbed during the drag so that Escape works wherever the pointer is.
- **Wayland:** `wl_data_source` with drag actions, version 3 of its manager or newer. Other programs read from a thread, so a slow one stops no frame.
- **Windows:** `DoDragDrop` on the main thread. It doesn't return before the end, so frames go on from a timer in its loop, and a message hook gives the window the keys that the loop would swallow.
- **A program that takes the drop and then says nothing** for 3 seconds counts as "dropped". One that never answers at all is "cancelled".
- **Keys during a drag:** only Escape is kept from the program. Before, all its shortcuts were off while a tab was dragged.

**Decided by the owner:** one call that carries both, files and text for other programs and the program's own item for its windows; `DoDragDrop` on the main thread with frames inside it.

**Limits:**
- Web, Android and macOS, and a finger or pen on Windows: the drag stays inside the program.
- Wayland: whether Escape cancels is up to the compositor. sway doesn't pass keys on during a drag.
- X11 without a compositing manager: the picture has a black border.

**Checked**, in both directions of "took it" and "refused it": a GTK program under X11 (Vulkan) and sway (WebGPU), and a small OLE program under Wine (Vulkan). Two files with spaces and Arabic letters arrived and could be read; text; a slow program; Escape; the desktop; the own box; a second window; R during the drag. B during the drag on X11 and Windows; the private sway can't run Vulkan. On Linux also a program that hangs.
- **Not tried:** real file managers, browsers and desktops, a real Windows, and a finger on X11.
- **Tests:** `test/src/ui/ui_drag_out_tests.c`, `file_drop_tests.c`, `window_tests.c`.

## Fractional scaling (2026-12-26)

Programs are sharp at 125%, 150% and 175%, and follow the scale while they run, on Linux (X11 and Wayland) and Windows. A program does nothing for it.

**What already worked:**
- Text was always drawn at its real size and put on whole pixels.
- Wayland: each window has its own scale (`wp_fractional_scale_v1` and `wp_viewporter`), which can change. Without both, the compositor enlarges the picture.
- X11: `Xft.dpi`, but only as it was at the start.
- Windows: DPI per window, also when it moves to another screen (`WM_DPICHANGED`).
- Pointer, title bars, second windows, the program's own file dialog and drag pictures use the scale of their window.

**What was missing:**
- **Boxes, borders and separators** ended between two pixels and were blurred, and rows of a list had thin seams between them. Now every edge goes to the nearest pixel and borders are whole pixels, at least one, as in browsers (`ui_draw.c`, "Whole pixels"). This is so at every scale: at 100%, too, edges below a text were between pixels, because a line of text isn't a whole number of units high. The owner decided that, as it changed 22 saved pictures.
- **X11 follows `Xft.dpi` while the program runs.** Windows keep their size to the eye. If the window manager refuses, such as for a maximized one, only the content changes.
- **Titles of docked tabs** were cut at 125%.

**Left as it was:**
- **Curves, graphs and other drawings** (`UI_ROLE_CUSTOM`) aren't rounded, so that they move and zoom smoothly.
- **X11** has one scale for all screens; that is how desktops set it.

**Checked:**
- X11 (Vulkan) at 100, 125, 150 and 200%, Wayland on sway (WebGPU) at 100, 125 and 150%, both changed while the program ran, and Windows under Wine (Vulkan) at 125 and 150%: what is drawn, and clicks a few pixels inside and outside the corner of a drop-down.
- A second window and the program's own file dialog on X11 when the scale changes; a second window on sway, and moving the program to a second screen with 150%.
- **Not tried:** a real Windows and moving between its screens, which Wine can't show; and GNOME and KDE.
- **Tests:** four new pictures at 125% and 150% in `test/ui_pictures`, and `test_scale_changes` in `window_tests.c`.

## Cost while unused (2026-12-26)

The testbed, ReleaseFast, Vulkan on X11, builds in turn, medians of 5 to 7 runs. The start is until the first update. Single runs differ by up to 40 ms, and rounds from each other as well, so only compare within one.

| Round | Build | Start | Own memory |
|---|---|---|---|
| 1 | `42effe5`, before all of it | 402 ms | 192.6 MiB |
| 1 | `e4d18bb`, with the system's dialogs, notifications and tray | 403 ms | 192.9 MiB |
| 1 | `cf2009e`, the next 11 commits, none of them about this | 398 ms | 196.3 MiB |
| 2 | `cf2009e` | 441 ms | 196.4 MiB |
| 2 | `927a7b3`, with the program's own dialog | 437 ms | 196.3 MiB |
| 2 | with the theme, dragging out and scaling, too | 435 ms | 196.5 MiB |

Threads: 25 in all of them. So all of this together costs about half a MiB and no time. The 3.4 MiB in round 1 came with other work, such as the new job system and scene files; which of it wasn't looked at.

## Density: Compact and Touch (2026-12-27)

The first part of adaptive UI (step 9): how large widgets are, apart from how they look and how they are arranged. How to use it, and all sizes: [UISystem.md](UISystem.md#density-compact-and-touch). In the testbed: General > Windows > Density.

**Decided:**
- **Sizes are part of `UI_THEME`**, not a setting beside it. So one push changes a window or a panel, popups and tooltips have the density of what opened them, and HTML gets it the same way as colors.
- **`ui_theme_density_set` writes only sizes**, so look and density can be chosen in any combination, also with a theme that a program made itself.
- **0 keeps the old size.** Programs that choose nothing are unchanged to the pixel; the 34 saved pictures from before are the proof.
- **The program chooses**, never a touch.
- **Two exceptions to 44 units in Touch:** edges that are dragged catch 24, because wider ones would cover what is beside them, and links are as high as their line.
- **A splitter in Touch** looks as thin as before. The wide area floats above both sides, so it takes no room.

**Compared:**

| | Mouse: row / text | Fingers: target / text |
|---|---|---|
| Here | 24 / 13 | 44 / 16 |
| Apple (macOS, iOS) | 28 by default, at least 20 / 13 | 44 by default, at least 28 / 17 |
| Windows | 32 | 40 |
| Android (Material) | no fixed height | 48 |
| WCAG 2.2 | 24 for level AA | 44 for level AAA |

Office lets the user switch the ribbon between mouse and touch, as programs can here. Godot has three steps of spacing, and for touchscreens larger scrollbars, splitters and menu rows, but not every control. A program that wants 48 units sets `control_height` afterwards.

**Checked:**
- **Tests:** three new ones in `ui_theme_tests.c`: the look stays, two densities at once and none by touch, and HTML.
- **Pictures:** 26 new ones, 12 in Compact and 14 in Touch, also in Arabic and at 150%. In Touch, everything that can be clicked is measured as well. That found the color picker's preview, which was 28 high.
- **In a browser (HTML):** all widgets measured in the page: 24 high in Compact, except the chosen tab with 25.5 because of its border, and 44 in Touch.
- **In the testbed:** clicks in the Touch half, and the whole program in each density.
- **Size for microcontrollers:** the library for Cortex-M7 (ReleaseSmall, `size -t` with musl's headers) went from 244.7 to 248.0 KB, by 1.4%.

**Left as it was:**
- The browser draws the thumb of a slider in its own size.
- Scrollbars and the node graph, see [UISystem.md](UISystem.md#density-compact-and-touch).
- The editor's panes had sizes of their own then. Since 2026-12-28 they have [both densities](editor-history.md#compact-and-touch-and-themes-2026-12-28), too.
