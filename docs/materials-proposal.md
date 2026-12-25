# Proposal: Materials and Custom Shaders

**Status: waiting for a decision.** Nothing here is built. It is step 4 of the [renderer roadmap](roadmap-renderer.md#4-materials-and-custom-shaders-the-design), and step 5 (fuller materials) starts once it is agreed. The questions to decide are [at the end](#to-decide).

**In short:** a material is a list of named values and textures, plus a small WGSL function that says how the surface looks. The engine puts that function into the world shader, so lighting, shadows, VR and multi-draw work with it without the author doing anything. The built-in material becomes the first of these functions. The later node editor writes such a function too.

## How it is today

- **A material is fixed:** color, shininess, and a color, specular and normal map (`MATERIAL` in `resource_types.h`). A new value means changing the struct, the loader, the material system, both backends and the shader.
- **Roughness and metallic are guessed.** The mesh loader stores `1 - roughness` as shininess, and `shader.wgsl` decides by the colors of the specular map whether it is a glTF metallic-roughness texture. A gray one is read wrongly.
- **Every shader is known by name in C.** `material_system.c` has a branch for the world shader and one for the UI, and refuses any other.
- **Multi-draw has one pipeline** for the whole world, and its data per draw contains the material's values (`draw_data`). Two boxes with the same material store it twice.
- **Shaders are compiled at every start,** and there is no Vulkan pipeline cache.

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
tint = { 0.0, 0.4, 0.5, 1.0 }
ripples = "res://textures/ripples.png"
alpha = "opaque"          # opaque, cutout or blend
double_sided = false
```

- **`surface_input`** has the UV, world position, normal, tangent, vertex color, direction to the eye and time. **`surface`** has albedo, alpha, normal, metallic, roughness, emissive and occlusion, filled with sensible values before the function runs.
- **An optional `vertex()`** can move a vertex, for wind and waves. The shadow pass then runs it too, so shadows fit.
- **Light is added by the engine afterwards.** An author can't break shadows, VR or fog by forgetting them. Own lighting (`light()` in Godot) is left out at first.
- **Same names as Godot** (`fragment`, `vertex`), but plain WGSL, so there is no language of our own to maintain.

## How it works inside

**1. The shader is put together from text.** The engine takes `shader.wgsl`, inserts the author's file at a marked place, and writes three small parts itself: the function that reads `material_values`, one `sample_<name>()` per texture, and the call of `fragment()`. The variants (`MDI`, `MULTIVIEW`, `WEBGPU`) stay in the engine's part, so an author's file never needs `#ifdef`. Errors show the author's own line numbers.

**2. All materials' values are in one storage buffer.** Each material has a place in it, and a draw only stores the number of its material. Changing a value writes a few bytes, also while the game runs. Textures stay numbers into the bindless array with multi-draw, and bindings of a group per material elsewhere.

**3. Multi-draw makes one group per shader.** Draws are sorted by shader, then each group is one `vkCmdDrawIndexedIndirectCount` with its own pipeline. Sponza with only the built-in material stays exactly one call, as today. Ten custom shaders are ten calls. GPU culling then needs a counter per group.

**4. Alpha.** *Opaque* works as today. *Cutout* throws pixels away, which slows down phones, so those objects are groups of their own, also in the shadow pass; everything else keeps the shadow pass without a pixel shader. *Blend* keeps today's sorted path.

**5. Caching.** The SPIR-V of each variant goes into `.ywmaa/cache/`, named after a hash of the complete text, and Vulkan gets a pipeline cache file. An exported game can ship the SPIR-V. On the web the browser does its own caching.

**6. While a shader is missing or broken,** its objects are drawn with a plain fallback material and the error is in the log. An old version that worked stays in use until the new one compiles. That also makes editing with a running game possible.

**On the web** everything works except multi-draw, which isn't there today either. New pipelines are created asynchronously, so a new shader shows the fallback for a few frames instead of stopping the page.

**The node editor** ([editor roadmap](roadmap-editor.md)) saves its graph and writes a file like the one above. The renderer doesn't know the difference, and nothing has to be built twice.

## Compared with other ways

| Way | For | Against |
| --- | --- | --- |
| **Function inserted into the world shader** (this proposal, Godot's way) | Short files; engine changes reach all materials; fits the node editor | One pipeline per shader and variant |
| Authors write complete shaders | Everything is possible | Every file must handle shadows, VR and multi-draw, and breaks when the engine changes |
| One big shader with switches | One pipeline, fewest draws | No custom shaders; all materials pay for every feature, which phones feel most |

Complete shaders stay possible for special passes, through `.shadercfg` as today.

## Risks

- **A storage buffer instead of uniforms** for WebGPU and single draws could be slower on the Mali phone and on the Quest. Measure this first, before anything else is built on it. If it is, those paths keep a uniform buffer per material, and authors don't notice.
- **Number of pipelines:** shader × opaque or cutout × one or both sides. Only those that are used are created.
- **Pictures change** where roughness was guessed wrongly. Old and new pictures side by side will show where.

## Steps

Each fits in about one session and leaves the engine working.

1. **One buffer for material values,** the built-in material only. No picture changes, and Sponza is measured on PC, phone and Quest.
2. **Fuller materials** (roadmap step 5): metallic, roughness, emissive and occlusion as values and textures, read from glTF instead of guessed; cutout, also in shadows; both sides.
3. **Custom `fragment()`:** putting the shader together, groups in multi-draw, the fallback, errors with the right line. The built-in material becomes such a file.
4. **`vertex()`, caching and reloading** while the game runs.
5. **Node editor,** with the editor.

## To decide

1. **Is `fragment()` in plain WGSL right,** with values declared as a struct with comments? The alternative is to list the values in a separate file, as `.shadercfg` does now. *Recommended: in the same file, because they can't get out of step.*
2. **Should the old look stay?** Blinn-Phong (`pbr_enabled = false`) would need a second lighting path for all materials. *Recommended: keep it for the built-in material only.*
3. **Are old `.y_material` files converted?** `shiness` and specular maps have no exact match. *Recommended: read them as today, and write only the new form.*
4. **Is leaving out own lighting functions (`light()`) fine for now?** Toon shading would need it. *Recommended: yes, add it when something needs it.*
