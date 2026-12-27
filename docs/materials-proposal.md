# Materials and Custom Shaders

**Status: agreed (owner, 2026-12-25). [Steps 1 to 5](#steps) are built.** The design for step 4 of the [renderer roadmap](roadmap-renderer.md#4-materials-and-custom-shaders). What was decided is [at the end](#decided).

**In short:** a material is a list of named values and textures, plus a small WGSL function that says how the surface looks. A second, optional function says how light falls on it, for stylized looks. They matter as much as realism and speed, so they are there from the start. The engine puts these functions into the world shader, so shadows, many lights, VR and multi-draw work with it without the author doing anything. The built-in material becomes the first of these functions. The later node editor writes such a function too.

## How it is today

- **The built-in material has the values and textures of glTF:** color, metallic, roughness, normal, occlusion and emissive. It is a file like an author's, `assets/shaders/builtin.y_shader.wgsl`.
- **Authors write `fragment()`** with values and textures of their own. Every material can be opaque, cutout or blend, on one or both sides.
- **Light is up to the material too:** realistic, toon, Blinn-Phong, unlit, or an author's own `light()` and `ambient()`.
- **Multi-draw has one pipeline per shader and variant:** with or without cutout, one or both sides.
- **Vertices can move** with an author's `vertex()`, for wind and waves.
- **Shaders are compiled once:** the next start takes the SPIR-V and Vulkan's pipelines from `.ywmaa/cache/shaders`.

## What an author writes

A shader file, `water.y_shader.wgsl`:

```wgsl
// The material's own values and textures. The editor and .y_material files get their fields from here.
struct material_values {
    tint: vec4f,        // @color @default(0.1, 0.3, 0.4, 1)
    wave_speed: f32,    // @range(0, 4) @default(1)
};
// @texture ripples: normal

fn fragment(in: surface_input, m: material_values, s: ptr<function, surface>) {
    let uv = in.uv + vec2f(in.time * m.wave_speed, 0.0);
    (*s).albedo = m.tint.rgb;
    (*s).normal = normal_from_map(in, sample_ripples(uv).rgb);
    (*s).roughness = 0.05;
}
```

A material that uses it, in the text format of the [asset roadmap](roadmap-assets.md):

```ini
shader = "res://shaders/water.y_shader.wgsl"
tint = [0.0, 0.4, 0.5, 1.0]
ripples = "res://textures/ripples.png"
alpha = "opaque"          # opaque, cutout or blend
double_sided = false
```

- **`surface_input`** has the UV, world position, normal, tangent, vertex color, direction to the eye and time. **`surface`** has albedo, alpha, normal, metallic, roughness, emissive and occlusion, filled with sensible values before the function runs.
- **An optional `vertex()`** can move a vertex, for wind and waves ([below](#moving-vertices)). Shadows and picking run it too, so they fit.
- **The engine goes through the lights afterwards** and works out their shadows. An author can't break shadows, VR or fog by forgetting them.
- **Same names as Godot** (`fragment`, `light`, `vertex`), but plain WGSL, so there is no language of our own to maintain.

### Moving vertices

```wgsl
struct material_values {
    strength: f32,  // @range(0, 1) @default(0.3)
};

// @move_max strength
fn vertex(in: vertex_input, m: material_values, v: ptr<function, vertex_result>) {
    (*v).position.y += sin(in.position.x + in.time) * m.strength;
}
```

- **Everything is in the world, in meters,** as in `fragment()`. `in.object_position` and `in.object_origin` are there for what should move the same wherever an object stands.
- **`// @move_max` says how far it moves things at most:** a number, one of the values, or both (`strength * 2`). Culling and shadows need to know. The engine never lets a vertex go further. Without the line, the shader is an error that says what to write.
- **`vertex_result`** starts as the vertex is without `vertex()`: position, normal, tangent, UV and color. `fragment()` gets what is in it.
- **It can't read textures.**
- **An example** is `assets/shaders/flag.y_shader.wgsl`, which the scene `examples/flags` and `--flag-demo` show.

### Stylized light

Without more, a surface gets the engine's realistic light (PBR). There are two ways to another ready-made one: a line `// @light toon` in the shader, or `light = "toon"` in the `.y_material`, which comes first. The second needs no shader at all. For a look of its own, a shader brings its own functions:

```wgsl
// Runs once for every light that reaches the pixel. All results are added up.
fn light(l: light_input, s: surface) -> vec3f {
    let bands = floor(max(dot(s.normal, l.direction), 0.0) * l.shadow * 3.0) / 3.0;
    return s.albedo * l.color * bands * l.fade;
}

// Light from all around: the baked sky, or the ambient color.
fn ambient(a: ambient_input, s: surface) -> vec3f {
    return s.albedo * a.color;
}
```

- **Both can have a third parameter,** `m: material_values`, for a number of bands or a color of the shade. If a shader has only one of the two functions, the other is that of the look.
- **They can call the ready-made ones,** such as `light_pbr(l, s)`, and add something to it.
- **All colors in them are linear,** also `s.albedo`, and so is what they return.
- **`light_input`** has the direction to the light, its color, the direction to the eye, whether it is the sun, and separately the `shadow` (0 to 1) and the `fade` with the distance. So a soft shadow can become hard bands, or a colored one.
- **`ambient_input`** has the sky's diffuse and reflected light for this pixel, the plain ambient color, all with the surface's occlusion, and the direction to the eye. Without an own `ambient()`, toon surfaces would still look realistic in the shade.
- **Four ready-made ones:** `pbr` (default), `toon`, `blinn_phong` and `unlit`. They are files like an author's (`assets/shaders/light_*.wgsl`), and serve as examples. The global switch `pbr_enabled` is gone: Blinn-Phong is a look that a material chooses, not a second path for all of them.
- **Only objects with such a shader pay for it.**
- **Not possible with `light()`:** outlines and looks for the whole picture. They have their own functions, below.

### Outlines

`outline = 0.02` in a `.y_material` draws a line around the object, 2 cm wide, and `outline_color` gives it another color than black. It needs no shader. A shader can say it too, and give each place a color of its own:

```wgsl
struct material_values {
    thickness: f32,  // @range(0, 0.1) @default(0.02)
};

// @outline thickness * 0.5
fn outline(in: surface_input, m: material_values) -> vec3f {
    return vec3f(0.1, 0.0, 0.2);
}
```

- **The object is drawn a second time,** larger and from behind. Only objects with an outline pay for that.
- **It follows `vertex()` and the holes of a cutout,** and culling knows how wide it is.
- **The width is in meters,** so it gets thinner with the distance, and is the same for both eyes in VR.
- **The material's keys come first,** then the shader's line. A width of 0 is no outline, also while the game runs.
- **See-through materials (`blend`) have none.** Neither has a single sheet without a back: it needs `double_sided = true`.

### Effects over the whole picture

A `.y_picture.wgsl` file has a `picture()` in place of `fragment()`, and the same kind of values and textures. Its material goes into a `PictureEffect` component of the scene:

```wgsl
// @stage light
struct material_values {
    color: vec3f,    // @color
    distance: f32,   // @range(1, 1000) @default(120)
};

fn picture(in: picture_input, m: material_values) -> vec3f {
    let hidden = 1.0 - exp(-picture_depth(in.uv) / m.distance);
    return mix(in.color, m.color, hidden);
}
```

- **`// @stage` says when it is drawn:** `light` comes before bloom and tonemapping, with linear colors that can be brighter than white. `display` comes after them, with colors as on the screen, and is meant if the line is missing. The UI is never changed.
- **`picture_input`** has the place (`uv`, `pixel`, `size`), the `color` there, the `time` and the `eye`.
- **`picture_at(uv)`** reads the picture in another place, and **`picture_depth(uv)`** says how far away something is, in meters. For the sky that is the camera's `far_clip`.
- **Several effects** come in the order of the component's number.
- **An effect that only changes colors costs very little:** if it is the first one of `display`, the engine draws it together with tonemapping. All others are a pass of their own.
- **Examples** are `fog`, `grade`, `lens` and `ink` in `assets/shaders`. `--picture-demo` shows the first three.

## How it works inside

**1. The shader is put together from text.** The engine takes `shader.wgsl`, inserts the author's file at a marked place, and writes three small parts itself: the function that reads `material_values`, one `sample_<name>()` per texture, and the calls of `fragment()`, `light()` and `ambient()`. `material_shader.h` has the rules. The variants (`MDI`, `MULTIVIEW`, `WEBGPU`) stay in the engine's part, so an author's file never needs `#ifdef`. Errors show the author's own line numbers.

**2. All materials' values are in one storage buffer** (built, `material_buffer.h`). Each material has a place in it, and a draw only stores the number of its material. Changing a value (`material_system_value_set()`) writes a few bytes, also while the game runs. The numbers of a material's textures in the bindless array follow directly behind its values.

Only multi-draw reads the buffer. Single draws and WebGPU get the same bytes as a uniform buffer per material, and textures as bindings of a group per material, because the storage buffer made the Quest about 10% slower ([numbers](renderer-history.md#one-buffer-for-the-values-of-materials)). So the engine writes the function that reads `material_values` in two forms, and an author's struct has to fit the stricter rules of uniforms: in arrays, every element takes a multiple of 16 bytes.

**3. Multi-draw makes one group per shader.** Draws are sorted by shader, then each group is one `vkCmdDrawIndexedIndirectCount` with its own pipeline. Sponza with only the built-in material stays exactly one call, as today. Ten custom shaders are ten calls. GPU culling writes one list with its own counter per shader and variant, up to 16 for the camera and 8 for each shadow cascade (built in steps 3 and 5). Scenes with more fall back to single draws.

**4. Alpha.** *Opaque* works as today. *Cutout* throws pixels away, which slows down phones, so those objects are groups of their own, also in the shadow pass; everything else keeps the shadow pass without a pixel shader (built in step 2). Objects with a `vertex()` are groups of their own there too (step 5). *Blend* keeps today's sorted path.

**5. Caching** (built, `shader_cache.h`)**.** The SPIR-V of each variant goes into `.ywmaa/cache/shaders`, named after a hash of the complete text, the `naga` that made it and the rest it depends on, and Vulkan gets a pipeline cache file per GPU and driver. An exported game could ship the SPIR-V later. On the web the browser does its own caching.

**6. While a shader is missing or broken,** its objects are drawn with a plain fallback material and the error is in the log. An old version that worked stays in use until the new one compiles. That also makes editing with a running game possible: on Linux and Windows, a changed file is read again by itself (built in step 3).

**On the web** everything works except multi-draw, which isn't there today either. New pipelines are created asynchronously, so a new shader shows the fallback for a few frames instead of stopping the page.

**The node editor** ([editor roadmap](roadmap-editor.md)) saves its graph and writes a file like the one above. The renderer doesn't know the difference, and nothing has to be built twice.

## Compared with other ways

| Way | For | Against |
| --- | --- | --- |
| **Function inserted into the world shader** (this proposal, Godot's way) | Short files; engine changes reach all materials; stylized light without writing the rest; fits the node editor | One pipeline per shader and variant |
| Authors write complete shaders | Everything is possible | Every file must handle shadows, VR and multi-draw, and breaks when the engine changes |
| One big shader with switches | One pipeline, fewest draws | No custom shaders; all materials pay for every feature, which phones feel most |

Complete shaders stay possible for special passes, through `.shadercfg` as today.

## Risks

- **A storage buffer instead of uniforms** for WebGPU and single draws was slower on the Quest, so those paths keep a uniform buffer per material. Authors don't notice.
- **Number of pipelines:** shader × opaque or cutout × one or both sides. Only those that are used are created.
- **`light()` runs for every light,** so an expensive one is slow with many lights. The four ready-made ones are measured with 256 lights on PC, phone and Quest.

## Steps

Each fits in about one session and leaves the engine working.

1. **Done: one buffer for material values,** the built-in material only. Results are in the [history](renderer-history.md#one-buffer-for-the-values-of-materials).
2. **Done: fuller materials,** with the new form of `.y_material`, cutout also in shadows, and both sides. Results are in the [history](renderer-history.md#fuller-materials).
3. **Done: custom `fragment()`,** with groups in multi-draw, the fallback, and errors with the right line. The built-in material is such a file. Results are in the [history](renderer-history.md#custom-fragment).
4. **Done: `light()` and `ambient()`,** with the four ready-made looks as files, and without `pbr_enabled`. `--look-demo` shows them side by side. Results are in the [history](renderer-history.md#light-and-ambient).
5. **Done: `vertex()` and caching.** Reloading while the game runs came with step 3. Results are in the [history](renderer-history.md#vertex-and-kept-shaders).
6. **Done: outlines and effects over the whole picture,** with the `PictureEffect` component. Results are in the [history](renderer-history.md#outlines-and-effects-over-the-whole-picture).
7. **Node editor,** with the editor.

## Decided

Owner, 2026-12-25:

1. **`fragment()` in plain WGSL, with the values in the same file,** declared as a struct with comments. A separate file for them, as `.shadercfg` is now, could get out of step.
2. **Stylized shading from the start:** `light()` and `ambient()` belong to the design and come before `vertex()`. The engine isn't only for performance and realism.
3. **Blinn-Phong stays as one of four ready-made looks,** and the global switch `pbr_enabled` goes away.
4. **Old `.y_material` files are abandoned.** Only the new form is read and written.

Owner, 2026-12-27:

5. **A material can choose its look with a key,** `light = "toon"`, also without a shader of its own. It takes the place of the `// @light` line.
6. **`light()` and `ambient()` can have the material's values** as an optional third parameter.
7. **`vertex()` works in the world,** like `fragment()`.
8. **`// @move_max` says how far `vertex()` moves things,** with a value of the material, a number or both. The shader holds vertices to it, and leaving the line out is an error, so that nothing disappears without a reason.
9. **Outlines are the object drawn once more, larger and from behind,** with a width in meters. Lines found in the finished picture's depth would cost all objects and all scenes, and can't differ per material. As an effect (`ink`) they are there for those who want them.
10. **Effects over the whole picture can be in two places,** and the shader says which: before bloom (`light`) or after tonemapping (`display`).
11. **A component, `PictureEffect`, puts them into a scene,** with a number for their order, so that the Inspector shows them and games can switch them.
