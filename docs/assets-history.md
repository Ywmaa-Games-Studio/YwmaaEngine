# Asset System History

Finished steps of the [asset system roadmap](roadmap-assets.md), what was learned, and why some things are as they are.

## Step 1: paths with mounts, asset IDs and names (2026-12-25)

**Paths** ([vfs.h](../engine/src/io/vfs.h)): `filesystem_open` and `filesystem_exists` take paths such as `res://textures/logo.png`.

| Mount | Shows |
|---|---|
| `res://` | The program's assets: `RESOURCE_SYSTEM_CONFIG.asset_base_path` |
| `engine://` | The engine's assets, read only. The same folder as `res://` for now |
| `cache://` | `.ywmaa/cache`, for what can be made again. Not in git |
| `user://` | Settings and saved games: `$XDG_DATA_HOME` or `~/.local/share` on Linux, `%APPDATA%` on Windows, `~/Library/Application Support` on macOS, each with a folder for the program; `user` in the app's own storage on Android. On the web it is gone when the page closes |

- Plugins and packages add their own with `vfs_mount`, up to 16 in all.
- A path has one normal form: forward slashes, no empty parts, `.` or `..`. A path that leaves its mount is refused.
- Finding a file doesn't allocate or take a lock. Writing one creates the folders it needs, so nothing appears in the user's folder before a program saves something. The compressed textures are in `cache://textures`, the same place as before.
- **Resources by name** come from `res://` first, then from `engine://`. A program can so replace a file of the engine, and the engine's files can move to their own folder without changing the code that loads them. A name can also be a whole path (`engine://shaders/shader.builtin.ui`). `RESOURCE.full_path` now has the mount.
- `resource_system_base_path` is gone. The mesh loader wrote textures to `assets/textures/` whatever the base path was; now it is `res://textures/`.

**Asset IDs** ([uuid.h](../engine/src/core/uuid.h)): `ASSET_ID` has 16 bytes, all zeros for no asset. New ones are UUIDs of version 4 from the system's random numbers. Before, `uuid_generate` used `rand`, which can repeat between computers.

**Names** ([yname.h](../engine/src/core/yname.h)): the number is a hash (FNV-1a, 64 bits) of the text, so it is the same in every run and on every platform and can be compared or calculated without the table. The table keeps the texts, to show them and to notice two texts with the same number. Upper and lower case differ, unlike Kohi's `kname`: bones and nodes in files can differ in only that.

**Fixed:** materials of `.obj` files weren't imported in an optimized build. The path was appended to itself with `sprintf`, which loses it. This also lost the names of the parts of a mesh, and only showed in a fresh `assets` folder: older ones still had the `.y_material` files.

**Checked:**
- Sponza, falcon, FlightHelmet (`.gltf` with a `.bin`) and Fox (`.glb`) imported from nothing: the same `.y_mesh` files, byte for byte, as before the change (compared before the names of parts were fixed).
- Unit tests, picture tests in all five modes, a Debug run with two renderer swaps, and builds for Windows, Android and the web. The parts for macOS only compile.
- **Not tried:** running on Windows, macOS, a phone, the Quest or in a browser.
