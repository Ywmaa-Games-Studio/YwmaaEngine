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
