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

## Step 2: text format, `.import` files, parts and the asset registry (2026-12-25)

**Text format** ([ytext.h](../engine/src/core/ytext.h)): one parser and writer for `.import`, `.y_material` and, later, scenes, prefabs and projects.

- The same data always gives the same bytes: keys are sorted (`id` first, then numbers by size, then the rest), floats have their shortest exact form, empty sections are left out. Sections keep their order, with `[ext_resource]` and `[sub_resource]` first. A file is only written if its bytes change.
- `@ext(1)` refers to an entry of `[ext_resource]`. Unknown keys and sections stay. Duplicate keys, broken UTF-8 and the markers of an unfinished git merge are errors with a line number.
- The headers can be read alone, which is all the registry needs.
- **Comments are lost when a program saves a file.** Adding a missing `id` keeps them, because that only inserts a line.

**`.import` files** ([asset_import.h](../engine/src/assets/asset_import.h)): `zig build assets` writes one for every file without it: 140 in `assets/`, and the 5 materials have their ID inside. They have to be committed, and moved together with their file.

- Parts of a model have keys such as `mesh:Fox` or `anim:Run`. Without a name it is the number (`"tex:#0"`), and a second part with the same name is `"mesh:Fox#2"`. `.obj` files use the names of their groups, or of their objects if there are no groups.
- A part that vanishes from a model keeps its ID, so it is the same one if it comes back.
- `[settings]` and `[sub_asset_overrides]` are kept, but nothing applies them before the cooker of step 3.

**Registry** ([asset_registry.h](../engine/src/assets/asset_registry.h)): finds an asset or a part by ID or path, and what uses it. An ID wins over the path beside it, so a moved file is still found.

- On PCs the engine scans the folders at start and doesn't write to them. Android and the web can't, so their builds contain `asset_index.bin` and leave out the `.import` files.
- Two files with the same ID are an error, and the second is left out. `zig build assets -- --new-id <file>` gives a copy its own. `zig build test` fails if an ID is missing or used twice.
- Folders with a `.yignore` and names starting with a dot are skipped.
- The `.y_mesh`, `.y_material` and picture files the importer writes aren't assets of their own. They are the cooked files of a part, still beside the sources until step 3.

**Which files were converted** (owner): only `.y_material`; the old form can still be read, and `shiness` is now `shininess`. `.shadercfg` follows with the custom shaders of [renderer](roadmap-renderer.md) step 4, and `.fontcfg` when the `.import` file of a font can hold the names of its faces. `.y_simple_scene` is never converted, because `.y_scene` replaces it in [scenes](roadmap-scenes.md) step 4. The registry skips these three until then.

**Fixed on the way:**
- Textures inside `.glb` files without a name got a new file name on every import. Now it is the model's name and the number: `Fox_texture_0.png`.
- glTF materials without a name, or with the same one, overwrote each other's file.
- glTF materials without `pbrMetallicRoughness` became black. glTF's default is white.
- Textures beside a `.gltf` file were copied, which failed for FlightHelmet. Now materials refer to them where they are. Pictures inside a `.gltf` as `data:` text work too.
- The name of the shader leaked with every loaded material: 401 leaks fewer in the Debug run.

**Checked:**
- Sponza, falcon, FlightHelmet, Fox and Duck imported from nothing, twice: both gave the same files, and the `.y_mesh` files are the same, byte for byte, as before the change.
- 378 unit tests, picture tests in all five modes, a Debug run (no new leaks), and builds for Windows, Android and the web. The index is in the Android app and the web page.
- **Not tried:** running on Windows, macOS, a phone, the Quest or in a browser.

## Step 3, part 1: `ASSET_DOC`, the cooker, and glTF through it (2026-12-26)

**In short:** models are read into one document (`ASSET_DOC`), and one cooker makes the files that the engine loads. Nothing is written beside the sources any more.

**The document** ([asset_doc.h](../engine/src/assets/asset_doc.h)): plain lists in one arena that refer to each other by index. Importers fill it and call `asset_doc_finish`, which gives the parts their keys and checks every index once. `asset_doc_normalize` makes it Y-up and in meters.

**Importers** ([asset_plugin.h](../engine/src/assets/asset_plugin.h)) are a name, a version and a function. Programs can add one or replace one with `asset_cooker_importer_add`; a new version makes the files again.

- **glTF:** all it had before, and now also nodes, cameras, lights and custom properties. The last three are only in the document so far.
- **`.obj`:** a new reader, with faces of any number of corners and places counted from the end. Lines with a mistake are left out and counted in the log, and a file without one good face is an error.

**The cooker** ([asset_cooker.h](../engine/src/assets/asset_cooker.h)) is the same code in three places: `zig build assets`, `ywmaa cook [project] [--target=]`, which needs no Zig, and the engine, when a model is loaded that isn't cooked or has changed.

- Files are in `.ywmaa/cache/assets`, seen as `cooked://` ([asset_cooked.h](../engine/src/assets/asset_cooked.h)): `<id>.<target>.y_model` for a model, `<id>.y_material` for its materials, and its own pictures as they are.
- `separate_parts = true` makes each mesh, skeleton and animation a file of its own. Files that are no longer needed are removed.
- A model is cooked again if one of its sources, its `.import` file, the importer or the cooker changed. Times and sizes are compared first, then the contents, so a fresh checkout cooks nothing.
- `scale`, `import_animations`, `separate_parts` and `mat:<name>.material` in `.import` files work now. `anim:<name>.loop` doesn't yet.
- The builds for Android and the web cook the models and contain them, together with the sources. `asset_index.bin` lists them. On Android, the first line of the manifest has a hash of them, so an updated app unpacks them again.

**Nodes place the meshes.** Before, glTF nodes were ignored for everything except skeletons. Now a mesh is where its node puts it, as often as nodes show it, also mirrored. The model stays one entity. **This changes how big and where some models are:** Duck's node makes it 100 times smaller, so its scale in `test_scene.y_scene` went from 0.025 to 2.5.

**Much faster:** removing double vertices compared each one with all others. Now it looks only at those in the same place, with the same result byte for byte: cooking all five models takes 0.4 s instead of 51 s.

**Fixed on the way:** the path of each loaded model was never freed.

**Left over in old folders:** `.y_mesh`, `.y_material` and picture files that the old importer wrote beside the sources, such as in `zig-out/bin/assets`. Nothing reads the `.y_mesh` files any more, and they can be deleted.

**Checked:**
- The vertices, indices and bounds of Sponza (393 parts), falcon, FlightHelmet, Fox and Duck (before its node) are the same, byte for byte, as those of the old importer, and the values of their materials are the same. Fox's old file had no skeleton to compare; the animation tests cover those.
- 575 unit tests. The new ones cover what is cooked again and what isn't, separate parts, placed and mirrored meshes, `.obj` files, an importer from outside that is Z-up and in centimeters, and cooked files that end early or have wrong numbers in them.
- Picture tests in all five modes, and again on a folder made as for an app, which cooked nothing while running (two modes).
- A Debug run with every leak listed: none from the cooker, the importers or the mesh loader. Older ones remain, most in the shader system.
- Builds for Windows, Android, Quest and the web. The web page showed Sponza in a browser, from cooked files.
- **Not tried:** running on Windows, macOS, a phone or the Quest.

## Step 3, part 2: cooked textures, memory footprints and builds without importers (2026-12-26)

**In short:** the cooker makes textures too, every cooked file says how much memory it takes once loaded, and `-Druntime-importers=false` makes programs that load only cooked files. The separate tool for textures is gone.

**Textures** ([asset_cook_texture.h](../engine/src/assets/asset_cook_texture.h)) are `cooked://<id>.<target>.y_texture`, also those inside models. The engine loads those by `cooked://<id>`, the same name on all targets.

| Target | Textures of materials | Pictures of the UI and the sky |
|---|---|---|
| PC | BC7 with mipmaps | RGBA8, one size |
| Android, Quest | ASTC 4x4 with mipmaps | RGBA8, one size |
| Web | The picture file as it is | The picture file as it is |
| Headless | Only the size | Only the size |

- **What a picture is used for** is `usage = "material"` or `"picture"` in `[settings]` of its `.import` file. Without it, pictures of a `.y_sky` are pictures and the rest is for materials. A picture used for both works: the loader reads the picture file if the cooked one has something else than what is asked for. That is slower, and needs the importers.
- Sizes that aren't whole blocks of 4 pixels stay RGBA8, with mipmaps.
- All kinds of materials' textures get the same format. BC5 for normals and one channel for roughness could be better, but only materials know what a texture is for.
- **Fast:** pictures are made on up to 16 threads. All 116 files of the testbed take 5.2 s for PCs, 8.9 s for Android, 1.2 s for the web. A second run makes none and takes 0.02 s.
- **The web keeps the files,** because a browser would have to download the raw pixels, 1.2 GiB here instead of 448 MB. So web programs keep `stb_image`, also without importers. Pictures of the UI stay at their own path there too, because the page shows them by it.

**Memory footprints** (`ASSET_MEMORY_FOOTPRINT` in [asset_cooked.h](../engine/src/assets/asset_cooked.h)): bytes in RAM, bytes needed while loading, bytes on the GPU by kind, and how many geometries, materials, textures, skeletons, bones and lights. They are in the head of each cooked file, for each part of a model, and in `asset_index.bin`; `asset_registry_footprint` gives them, in apps without opening the file. `zig build assets` prints the sum: 435.6 MiB on the GPU for everything in the testbed on a PC, of which 418.3 MiB are textures.

- A model's footprint has the materials and pictures inside it, but not files of their own, because others may use them too. Step 5 adds those up without counting one twice.
- What each object in a scene needs, such as the vertices that its skeleton moved, isn't in it.

**Builds without importers** (`-Druntime-importers=false`): without `cgltf`, the `.obj` reader, the cooker, the texture encoder and (not on the web) `stb_image`. `zig build test-cooked-only -Druntime-importers=false` looks for their symbols. The app contains the cooked files and not their sources.

| Testbed, ReleaseFast | With importers | Without |
|---|---:|---:|
| Android app | 444.8 MB | 230.5 MB |
| Quest app | 445.3 MB | 231.0 MB |
| Files of the web page | 476 MB | 448 MB |
| `libengine.so` for Android | 12.19 MB | 10.94 MB |

- The editor needs the importers, so these builds have no editor, and `-Deditor=true` with it is an error.
- A GPU that can't read the compressed textures shows none, and `--no-texture-compression` shows none either.

**Left over in old folders:** `.ywmaa/cache/textures` of the old tool. Nothing reads it any more, and it can be deleted.

**Checked:**
- The compressed bytes are the same as those of the old tool: 98 of 98 for ASTC, 89 of 90 for BC7. The other one is a logo that is now a picture of the UI.
- 593 unit tests. The new ones cover what is cooked for each use and target, and the memory of models and of one with a skeleton.
- Picture tests in all five modes, with and without importers, in Release, and with importers in Debug. `--stress-swap=2` and `--stress-rebuild=2` in Debug.
- Builds for Windows, web, Android and Quest, with and without importers. The web page showed Sponza in a browser both ways, the same but for 10 of 168,000 pixels.
- On the phone (Mali-G610, Vulkan), the old and the new version in turns: the pictures differ no more than those of two runs of one version, and the frame p50 is the same (22.4 and 22.2 ms before, 22.4 and 22.3 ms now). Textures load in 0.37 to 0.39 s before and 0.40 to 0.45 s now, and right after an install in 0.47 and 0.63 s. Without importers it looks and runs the same, also on WebGPU.
- On the Quest 3S, the old version and the new one without importers show the same scene in both eyes. Speed there wasn't compared, because the headset was worn and each run looked elsewhere. The new version with importers wasn't run on it.
- **Not tried:** running on Windows or macOS.

## Step 4: handles, shared models, loading in the background, and hot reload (2026-12-26)

**In short:** [asset_system.h](../engine/src/systems/asset_system.h) loads textures, materials, models, skies and sounds once for all who use them, on worker threads, and gives out handles. When a file changes on disk, the asset is cooked again and takes the place of the old one in the running scene. The main thread doesn't wait for the Render Thread or the GPU for it.

**Finding assets.** Scenes, materials and models give the loaders an `ASSET_ID` (`asset://<ID>` as a name), and the path is only a hint. So a file can be renamed or moved with its `.import` file, also while the program runs. Names (`"fox"`) and paths still work, and all of them lead to the same asset.

**Handles.** An index and a generation, one type per kind of asset. They stay the same when the asset is loaded again. One that is gone gives a placeholder or 0, and releasing it once too often only writes a warning. Without users an asset goes with the next update.

**While something loads:**

| Kind | Shown until then |
|---|---|
| Textures | White, black or a flat normal, by what they are for |
| Materials | A plain grey one |
| Models | A grey box of the real size. The size is at the start of the cooked file, so it is known before the rest. `render_scene_loading_boxes_set` turns the boxes off |
| Sounds | A voice can be started already, and begins when the sound is there |

**Hot reload:**

- Only the files of loaded assets are watched: the file, its `.import`, and what a model or sky is made of besides, such as `.bin` files and pictures.
- The new version is complete before it takes the old one's place. If it can't be loaded, the old one stays and the log says why.
- **Sounds** keep their clip. Voices that play go on with the old samples to the end, so a sound in a loop changes when it is started again.
- `zig build run` now runs with the assets of the source folder (`--assets=<folder>`), not with the installed copy, so that changes there are seen.
- Not on Android and the web, and not in builds without importers.

**Shared models** ([model_system.h](../engine/src/systems/model_system.h)): geometries, skeleton and animations are there once. Another material for one entity belongs to the entity now; before, it was written into the geometry. Entities with a skeleton only have their own moved vertices.

**The renderer** ([render_commands.h](../engine/src/renderer/render_commands.h)): what the main thread makes for the GPU goes into a list that the thread that draws works through before the next picture. What is replaced waits for six more pictures before it is freed, so nothing waits for the GPU to be idle. The list of textures grows in blocks of 256 that don't move, where 65,536 places were reserved before: the memory of the systems for the GPU went from 39 to 4.4 MiB.

**What it fixed on the way:** removing one entity waited for all jobs, and each freed geometry, texture and instance waited for the GPU.

**Limits:**

- The sky is the largest single asset, with six big pictures. Replacing it takes one frame of 113 ms on the PC with Vulkan and 71 ms with WebGPU. All others are faster. Reading and decoding isn't part of that.
- Uploading a texture with Vulkan still waits for the queue, but on the Render Thread.
- Values that code set with `material_system_value_set` are gone when the material's file changes.
- A shader file that is moved while the program runs is only found when its material is loaded again.
- Fonts aren't loaded again.

**New checks:** `--stress-reload=<N>` loads everything N times while the scene is drawn, then each asset alone, and logs the longest frames and how much more memory is used. The unit tests run in four processes (`--part=2/4`).

**Checked:**

- 596 unit tests, among them a model and a sound that load and are loaded again without a renderer, files that are moved, broken files, and that loaded assets need no allocations. All tests with both UIs, and ThreadSanitizer.
- Picture tests in all five modes, in Release and Debug: all the same.
- `--stress-reload` with Sponza on Vulkan and WebGPU, and with characters in Debug with validation: no errors, and the same memory after 3 and after 12 times. `--stress-swap=2` and `--stress-rebuild=2` with Sponza and with characters.
- Real edits while the testbed ran: another picture, another color in a `.y_material`, a broken one, and a picture that was moved and then changed.
- Builds for Windows, web, Android and Quest, and for PC and Windows without importers. The web page showed Sponza in a browser and loaded everything again there.
- On the phone (Mali-G610, Vulkan, Sponza), the old and the new version in turns, three runs of 1,200 frames each: the same picture, and a frame p50 of 25.2 to 27.1 ms before and 24.6 to 25.5 ms now. Textures load in 0.52 to 0.66 s before and 0.40 to 0.54 s now. `--stress-reload` on Vulkan and WebGPU, `--stress-swap=2` and `--stress-rebuild=2`: no errors and nothing leaked. The longest frame when assets are loaded again one by one is the sky's, 66 ms on Vulkan and 59 ms on WebGPU; all at once it is 363 and 82 ms.
- On the Quest 3S (Vulkan, Sponza), worn, runs of 1,800 frames: both versions show the same scene in both eyes, without errors. The frame p50 was 14.5, 14.7, 15.5 and 16.8 ms before and 14.9 and 16.0 ms now. Runs of one version differ by up to 2 ms, because the view follows the head, so only a larger change would have shown. Textures load in 0.41 to 0.46 s before and 0.41 to 0.42 s now. `--stress-reload` ran once without errors: 192 ms for the longest frame when everything is loaded again at once, 64 ms for the sky alone, and 27 ms at most for any other asset.

## Moving, renaming and deleting assets (2026-12-27)

For the editor's [Asset Browser](editor-history.md#asset-browser-and-import-settings-2026-12-27), but without it, in [asset_files.h](../engine/src/assets/asset_files.h):

- `asset_files_move` moves files and folders with their `.import` files, so IDs and references stay. The paths beside IDs in other files are corrected. Nothing is replaced, and if something fails, what was moved goes back.
- `asset_files_users` says what uses files from outside of them, and `asset_files_remove` puts them into the system's trash.
- **In a model's `[sub_asset_overrides]`** a material can be written as `@ext(1)`, with its ID, so it can move too. A path still works.
- `asset_files_copy` copies files and folders with their `.import` files. The copies get their own IDs right away, and either all files are copied or none.
- `asset_system_look` looks for changes on a worker thread, and `asset_system_import` cooks one asset there.

## Step 5: dependency graph, `.ypak` archives, and level memory manifests (2026-12-28)

**In short:** games can be packed into a single self-contained `.ypak` archive with an embedded `LEVEL_MEMORY_MANIFEST` per scene, mounted straight through the VFS, pre-flight checked against memory/VRAM budgets, loaded into an exact-sized non-growable `LINEAR_ALLOCATOR` with zero heap growths, and unloaded in O(1).

**Virtual archive VFS & seeking** ([vfs_archive_hook.h](../engine/src/io/vfs_archive_hook.h), [filesystem.h](../engine/src/io/filesystem.h), [vfs.h](../engine/src/io/vfs.h)):
- A decoupled archive hook table (`filesystem_archive_set()` / `filesystem_archive_get()`) routes `exists`, `info`, `visit` (deduplicated when both archive and folder exist), `open`, `close`, `size`, `seek`, `tell`, `read`, `read_some`, `read_all_bytes`, `read_all_text`, `read_line`, and `read_file` to mounted archives, while rejecting writes to pak-only mounts as read-only. Standalone targets (`test-memory`, `test-audio`, `ui-library`, `language_tool`) need zero build changes.
- `file_read_async.c` and `yaudio_decoder.c` now use `filesystem_seek` and `filesystem_read_some` instead of raw `FILE*` calls, and `asset_cooked_mount()` mirrors `cooked://` from pak-backed `res://` via `vfs_pak_mirror_submount()`.

**`.ypak` archive format** ([vfs_pak.h](../engine/src/io/vfs_pak.h)):
- Header (`YPAK_MAGIC` / `YPAK_VERSION`), path entry table, binary `ASSET_ID` lookup table, embedded `LEVEL_MEMORY_MANIFEST` records, and 16-byte-aligned payloads compressed with a pure-C bounds-checked LZ4 block codec (stored raw when LZ4 doesn't shrink by at least 5%) with IEEE 802.3 CRC32 verification.
- Thread-safe priority-stacked mounts (`vfs_pak_mount`, `vfs_pak_mount_prefix`, `vfs_pak_mount_memory`, `vfs_pak_mount_submount`, `vfs_pak_mirror_submount`, `vfs_pak_mount_game`) allow higher-priority patch/DLC archives to override base assets by path or `ASSET_ID`.
- `vfs_pak_peek_manifest_file()` reads manifests using only stdio/malloc so `engine_create()` can size the initial heap before `memory_system_init()`.

**Dependency graph & lifetime tiers** ([asset_memory_analyzer.h](../engine/src/assets/asset_memory_analyzer.h), `asset_level_runtime.c`):
- Walks `[ext_resource]`, cooked model `COOKED_HEADER.outputs` → generated `cooked://*.y_material` texture and shader references, `[sub_asset_overrides]`, and `SCENE_BOX_MESH` default material (`cobblestone.y_material`).
- Cycle-safe BFS across one or more scenes counts shared assets once, classifies assets across `PERSISTENT`, `SHARED`, and `LEVEL_EXCLUSIVE` lifetime tiers, counts entities/instances/lights recursively across nested scenes, and emits deterministic `LEVEL_MEMORY_MANIFEST` records.
- `asset_level_preflight_check()` stays pure-data so `asset_tool` links without renderer or `ymemory`; `asset_level_budgets_query()` lives in `asset_level_runtime.c` inside `libengine`.

**Packing** ([asset_pak_writer.h](../engine/src/assets/asset_pak_writer.h), `asset_pak_project.c`):
- Available through `zig build assets -- --pack [--target=<...>] [--scene <res://...>] [--all-assets] [--include-sources] [--no-compress] [--out <file.ypak>]` and in-process via `ywmaa pack` / `ywmaa export` (zero `zig` required).
- Cooks reachable models and textures, synthesizes a filtered `asset_index.bin`, strips cooked timestamps for deterministic output, and includes engine baseline files (`shaders/`, `fonts/` + `.fnt` bitmap textures, `languages/`, `default.png`, `defaultwhite.jpg`).
- **Sponza pack:** 265 entries (225 LZ4, 40 stored), `463.51 MiB → 270.71 MiB (58.4%)`, file `270.74 MiB` in `2.83 s`. Re-packing produced a bit-identical SHA-256 (`10ce4555ef14103e46a9967c364ebca972415a93d8e5caf33b8c8c8d9a8a3241`).
- **Manifest for Sponza:** `arena=0.75 MiB (ecs=0.56 MiB), vram=361.51 MiB (tex=344.42, vb=12.86, ib=4.23), assets=94 (excl=94, shared=0), geoms=401, lights=3`.
- **C-code-only assets:** testbed UI's `ywmaastudioicon.png` (requested from `testbed_lib/src/game_ui.c:452`) is not hardcoded into the engine baseline; assets referenced only from C code rather than scenes or materials are included with `--all-assets` or scene references.

**Testbed `--pak=<file.ypak>` lifecycle** (`engine.c`, `resource_system.c`, `testbed_lib/src/game_world.c`):
- Before `memory_system_init()`, `engine_create()` peeks the `.ypak` manifest and ensures `initial_size` covers the baseline plus level/shared CPU, scratch peak, and `level_vram_bytes / 2` for parallel decompression and staging.
- `resource_system` mounts only the `.ypak` via `vfs_pak_mount_game()` (no loose `res`/`engine` folders).
- `scene_load()` runs `asset_level_budgets_query()` + `asset_level_preflight_check()`, allocates a fixed non-growable `LINEAR_ALLOCATOR(manifest.level_cpu_bytes)`, passes it to `scene_tree_create()`, and on `game_world_destroy()` runs `render_retired_run_all()` before destroying the arena in O(1).
- **Zero-loose-`assets/` runs** (copied `testbed` and `lib/*.so` only into `/tmp/ypak_empty_test`, `--ui=none`, `--load-scene`, Vulkan RTX 3070 Laptop):
  - **Debug (1500 frames):** `meshes=4 geometries=401 tris=369857 max_tris=24178`, `textures(count=84 compressed=83 mib=344.4 load_s=1.49)` (matching manifest `344.42 MiB`), level arena `used=164412/786432 B, arena_growths=0, heap_growths=0`, heap peak `206.6/271.0 MiB` (`grew 0 times`), steady-state heap allocs `last 0`, 0 Vulkan validation errors, 0 leaks.
  - **ReleaseFast cooked-only (`-Druntime-importers=false`, 1500 frames):** `fps=593.0`, `frame_ms(avg=1.65 p50=1.64 p95=1.70 p99=1.73)`, `textures(count=84 compressed=83 mib=344.4 load_s=0.75)`, level arena `used=164428/786432 B, arena_growths=0, heap_growths=0`, heap peak `207.3/271.0 MiB` (`grew 0 times`), steady-state heap allocs `last 0`, unloaded in O(1).

**Checked:**
- `zig build test`: **735 passed, 0 failed, 1 skipped** across all 4 unit test parts (232 + 158 + 194 + 151), including new `vfs_pak_tests` (5/5: LZ4 round-trip + corruption, mount/read/seek/line/visit/`find_by_id`/read-only, priority stacking, 4-thread concurrent reads, corrupt archive rejection) and `asset_pak_tests` (1/1: recursive deps, multi-scene lifetime classification, `.ypak` packing, manifest peek, pre-flight pass + 3 failure cases, pak-only mount + exact non-growable `LINEAR_ALLOCATOR` load & O(1) unload), plus all standalone suites (`schedule`, `physics`, `animation`, `audio`, `jobs`, `render-extract`, `docs`, `scene` 96/96 × 6, `editor-pictures`).
- `zig build test-tsan`: exit 0, 0 data races across all 8 TSan suites.
- `zig build test-determinism`: **3/3** on all 4 targets.
- `zig build pictures -Doptimize=ReleaseFast`: `PICTURES: all the same` across all 5 modes (`vulkan`, `vulkan-legacy`, `vulkan-no-mdi`, `webgpu`, `vr`).
- `zig build test-cooked-only -Druntime-importers=false`, Debug and ReleaseFast cooked-only Sponza `.ypak` runs with zero loose `assets/`.
- Builds passed for `-Druntime-importers=false`, `-Dui=none`, `x86_64-windows`, `aarch64-linux-android` (ReleaseFast), `aarch64-linux-android -Dopenxr=true` (ReleaseFast), and `wasm32-emscripten` (ReleaseSmall).
- **Not tried:** running on Windows, macOS, a phone, the Quest, or in a browser.
