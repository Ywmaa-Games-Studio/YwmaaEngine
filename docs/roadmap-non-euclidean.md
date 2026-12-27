# Non-Euclidean Geometry Roadmap

How YwmaaEngine could have worlds that can't exist: rooms larger inside than outside, corridors that lead back to their start, and spaces that are curved themselves. For games on a screen, and especially for VR, where a player can walk through a large world in a small room.

**The name covers two different things**, with very different costs:

| | Impossible spaces | Curved spaces |
| --- | --- | --- |
| **What** | Normal rooms, connected by portals in ways that can't be built | Space itself is hyperbolic or spherical: parallel lines spread or meet |
| **Known from** | Portal, Antichamber | Hyperbolica, HyperRogue |
| **Changes** | Drawing, physics and sound at a portal | Every position, movement, shader, light and collision |
| **Steps** | 1 to 4, useful for many games | 5 to 7, an optional plugin |

**Status:** a direction for later, nothing is started. **After each finished step:** update this file (remove the finished step, record results in `docs/non-euclidean-history.md`), update [Features.MD](Features.MD), and commit.

## What's already in place

- A camera can be drawn into a texture (`camera_texture.c`).
- Custom shaders for materials (`.y_shader.wgsl`), which can also move vertices.
- **Missing:** neither renderer offers stencil state yet (planned in [roadmap-2d.md](roadmap-2d.md), step 2), there is no clip plane for a camera, and transforms, culling, shadows and Jolt all assume flat space.

## Constraints

- **Normal games pay nothing.** Portals cost only when one is seen, and curved space is a plugin with shaders of its own.
- **Fixed limits:** how many portals are drawn and how deep they are nested is set in advance, with a plain picture beyond that.
- **Right for both eyes:** a portal is drawn for each eye from its own position. A flat picture looks like a poster in VR.
- **The world stays readable:** picking, selection and debug lines have to work through portals as well, or levels can't be built.

## Steps

### Impossible Spaces

#### 1. Seeing Through a Portal
- **Scope:** a component `Portal` with a size and a partner. What is behind the partner is drawn inside the opening, with the camera moved by the difference between both. Portals inside portals up to a limit, and only the visible part of the picture.
- **Find out first:** a stencil mask in the world pass, or a texture per portal. Stencil needs no extra picture and is sharp in VR; textures work today but cost memory. Measure both on the Quest and the phone.
- **Files:** `engine/src/renderer/portal.{h,c}`, `engine/src/scene/`, both renderers, picture tests.
- **Watch out:** things between the camera and the partner must be cut off (a slanted near plane). Hi-Z culling uses the main camera's depth and would hide the wrong things. Bloom and ambient occlusion must not bleed over the edge.
- **Done when:** two portals facing each other show each other to the limit, on Vulkan, WebGPU and in both eyes, and a scene without portals costs the same as before.

#### 2. Going Through
- **Scope:** the player, bodies and rays pass a portal without a jump, with their speed and turn changed. A thing that is halfway through is seen and hit on both sides. Portals may differ in size and in which way is up.
- **Files:** `engine/src/scene/scene_physics.{h,c}`, `CharacterController`, `physics_jolt/`, tests.
- **Watch out:** Jolt knows only one flat space, so a thing halfway through needs a second body on the other side, and the wall behind the portal must let it pass. In VR the eyes pass first, one after the other: change sides by the middle of the head, and never show the back of a portal.
- **Done when:** a ball falls endlessly between two portals without losing or gaining speed beyond the solver's error, and walking through can't be noticed in a recording or in the headset.

#### 3. Sound, Light and Finding Ways
- **Scope:** sound comes through the opening, enemies find ways through ([navigation](roadmap-navigation.md)), and the sun and lamps shine through, or visibly don't, by choice for each portal.
- **Watch out:** light through portals is expensive in general. A lamp near the opening gets a copy on the other side; more is not planned.
- **Done when:** an enemy follows the player through a portal, and is heard from the right side.

#### 4. Rooms Larger Than the Room (VR)
Needs steps 1 to 3 of [roadmap-xr.md](roadmap-xr.md).
- **Scope:** a set of cells connected by invisible portals and laid over each other in the same real place, chosen so that the player always turns back before the real wall. The play area's size decides which layout fits. In the editor: a map of the cells, and a warning where two can be seen at once.
- **Files:** `engine/src/scene/`, `editor_lib/src/`, a sample.
- **Watch out:** the player's safety: the headset's own boundary stays on, and a layout never leads towards its edge.
- **Done when:** on the Quest 3S, a walk of 50 metres through corridors fits into 3 by 3 metres without teleporting.

### Curved Spaces (Optional Plugin)

#### 5. The Mathematics and a First Picture
- **Scope:** positions and movements in hyperbolic, flat and spherical space, with one number for the curvature, and a vertex stage that draws meshes in it. A testbed scene to fly through.
- **Find out first:** how to store a place. A vector and a quaternion (gyrovectors, as in Hyperbolica) are small and turn into normal space at curvature 0; 4x4 matrices (the hyperboloid model) fit the engine's `Transform` better.
- **Files:** `plugins/curved_space/`, tests against known formulas.
- **Watch out:** hyperbolic space grows exponentially, so 32-bit numbers fail not far from the origin. The player stays at the origin and the world moves; places are stored relative to the cell of a tiling. Straight lines don't stay straight in every model, so large triangles have to be divided.
- **Done when:** tests hold for angles of triangles and for moving around a loop, curvature 0 gives the same picture as the normal renderer, and ten minutes of walking causes no visible drift.

#### 6. A World in It
- **Scope:** a tiling of cells that each hold a normal scene, culling, light and fog by the true distance, and simple collisions of its own (spheres, capsules, planes), because Jolt can't be used.
- **Watch out:** the same place can be reached in many ways, so cells need lasting names. In spherical space things are also seen from behind, all around the world. Shadow maps don't fit: start with simple shadows below things.
- **Done when:** a small level can be played in hyperbolic and in spherical space at 60 FPS on the PC and the phone.

#### 7. In VR and in the Editor
- **Scope:** both eyes with the right distance in curved space, a choice of curvature that can be looked at for longer, and placing things in the cells in the editor.
- **Watch out:** depth looks different to the eyes than in reality, which can make people feel sick. Let several people try it, for short times first.
- **Done when:** the level runs on the Quest 3S at its display's rate and can be changed in the editor.

## Later / Backlog

- Mixed spaces, such as a hyperbolic plane with normal height, which is easier to build levels in and is what Hyperbolica uses
- Curved space drawn by following rays (black holes, lenses), as a full-screen effect that needs no other parts of this plugin
- Four-dimensional worlds of which a slice is seen
- 2D games on a hyperbolic plane, with [the 2D renderer](roadmap-2d.md)

**Not to be confused with:** a world that only looks bent, as in many running games. That is a small vertex shader and works today with a custom material.

## What others do

- **Portal (Valve)** and many samples since: stencil masks, and copies of things halfway through.
- **[HyperEngine](https://github.com/HackerPoet/HyperEngine)** (MIT), the base of [Hyperbolica](https://www.gamedeveloper.com/design/q-a-the-mind-bending-geometry-of-non-euclidean-experiment-hyperbolica-), for Unity: gyrovectors. The best source to read before step 5.
- **Research on VR in curved space:** [Holonomy](https://repository.tudelft.nl/file/File_5b453a96-1287-44da-862b-e2a1c7ef393e), a labyrinth from TU Delft, and a [comparison of stencil and texture portals](https://repository.tudelft.nl/file/File_6caa1e43-0353-419f-b07b-2b598b224731?preview=1) for it.
- **Godot and Unity** have neither built in; both come from add-ons.

Looked up on 2026-12-27.

## Decisions

**Agreed** (owner, 2026-12-27): non-Euclidean geometry is planned.

**Open:**
- Whether the goal is only impossible spaces, or curved spaces too. The recommendation is steps 1 to 4 first, and 5 to 7 only for a game that wants them.
- Stencil or textures: step 1 decides by measuring.
