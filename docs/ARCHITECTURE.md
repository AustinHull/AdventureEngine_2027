# Architecture

## One engine, two programs

```
┌──────────────────────────┐   ┌──────────────────────────┐
│ AdventureEditor          │   │ AdventureRuntime         │
│ ImGui docking UI, asset  │   │ Thin player: loads a     │
│ import, inspector,       │   │ packaged project and     │
│ play mode                │   │ runs it                  │
└────────────┬─────────────┘   └────────────┬─────────────┘
             └──────────────┬───────────────┘
                 ┌──────────▼──────────┐
                 │  Adventure::Engine  │  static library
                 │  core/  platform/   │
                 │  render/            │
                 └─────────────────────┘
```

The editor is **not** a separate tool that talks to the engine. It is an ordinary engine `Application` running an `EditorLayer`, where the runtime runs a `GameLayer`. The game you preview in the editor runs on exactly the same code the runtime ships, so there are no "works in editor, broken in game" surprises.

## Layers

Programs don't subclass `Application`; they push **layers** onto it ([core/Layer.h](../engine/include/adventure/core/Layer.h)):

```cpp
ae::Application app(desc);
app.pushLayer(std::make_unique<GameLayer>(options));
return app.run();
```

A layer is one slice of a program: the game, the editor, later a debug overlay or an in-game menu. Normal layers sit at the bottom of the stack and **overlays** on top. Events go **top down**, and a layer that returns `true` from `onEvent` stops the event there, so a menu overlay can eat clicks meant for its buttons. Updates and rendering go **bottom up**, so overlays draw last, over the game.

## The frame

`ae::Application::run()` (in [engine/src/core/Application.cpp](../engine/src/core/Application.cpp)) owns the loop. Each frame:

1. **Input and events.** `Input::beginFrame()` clears last frame's "pressed this frame" flags, then each SDL event goes to `Input` and then to the layers, top first.
2. **Fixed updates.** `FixedTimestep` turns the real frame time into a whole number of 1/60 s steps, and `onFixedUpdate(dt)` runs once per step on every layer. Gameplay goes here, so it behaves the same at 30 or 240 FPS. A very long frame (a breakpoint, a load) runs at most 8 steps instead of trying to catch up.
3. **Wait** on this frame slot's fence: the GPU has finished the last frame that used these resources. Then run that slot's **deletion queue** (see below).
4. **Acquire** a swapchain image (skipped when headless).
5. **Record** commands: `onUpdate()` on every layer (camera, UI, per-frame work), then `onRender()` on every layer.
6. **Submit**: wait for the acquire semaphore, signal the per-image render-finished semaphore and the frame fence.
7. **Present.**

`kFramesInFlight = 2` lets the CPU record frame N+1 while the GPU draws frame N.

The contract for rendering: the swapchain image arrives in `UNDEFINED` layout, and the layers together must leave it in `PRESENT_SRC_KHR`.

**Headless runs** pretend every frame took exactly one fixed step, so N frames always simulate the same thing. That's what makes the golden-image test reproducible.

## Input

`ae::Input` ([core/Input.h](../engine/include/adventure/core/Input.h)) turns SDL events into state that game code can ask about: `keyDown(Key::W)` (held), `keyPressed(Key::Space)` (went down this frame) and `keyReleased`, the same three for mouse buttons, mouse position, movement and wheel, and the first connected gamepad's buttons, sticks and triggers. Keys are physical positions (scancodes), so WASD stays WASD on other keyboard layouts. Gamepad buttons are named by position (`South` is A on Xbox, cross on PlayStation). Sticks have a round dead zone. Losing window focus releases every key, so nothing stays stuck down.

Layers get it from `app().input()`. The fly camera reads it through `readFlyCameraInput()`, which takes flags for which devices may steer: the editor only lets the keyboard and mouse fly while the right mouse button is held.

**Destroying GPU objects.** Anything a frame in flight might still use (a resized viewport image, a replaced pipeline) goes on `Application::deferredDeletes()` instead of being destroyed on the spot. Each frame slot has its own `DeletionQueue`, flushed after that slot's fence signals, by which point every frame that could have used the object is done. This replaces `vkDeviceWaitIdle` stalls. The remaining waits are deliberate: swapchain recreation, screenshots and shutdown.

## Offscreen-first rendering

The scene **never** renders straight to the swapchain. It renders into an `ae::RenderTarget` (an RGBA8 image with `COLOR_ATTACHMENT | SAMPLED | TRANSFER_SRC` usage). Then:

| Program | What happens to the scene image |
|---|---|
| Runtime | Blitted to the swapchain image (`vkCmdBlitImage2`) |
| Editor | Transitioned to `SHADER_READ_ONLY`, then drawn with `ImGui::Image()` inside the Viewport panel. ImGui itself renders to the swapchain. |
| Headless / tests | Copied to a buffer and written as a PNG (`ae::saveRenderTargetPng`) |

This one decision is what makes the editor's live preview, screenshots, CI image tests and resolution-independent rendering all simple.

## Modules

| Path | Responsibility |
|---|---|
| `core/Application` | Lifetime, frame loop, swapchain recreation, headless mode |
| `core/Layer` | `Layer` base class and the `LayerStack` (order, event propagation) |
| `core/Input` | Keyboard, mouse and gamepad state per frame |
| `core/FixedTimestep` | Accumulator that turns frame time into fixed gameplay steps |
| `render/SpriteBatch` | Instanced sprite drawing; `SpriteList` groups and sorts on the CPU |
| `render/Renderer2D` | Bindless array, samplers and sprite batch for a 2D layer |
| `render/TextureAtlas` | `.atlas` parsing and named UV rectangles |
| `render/Font` | MSDF font parsing, text measuring and layout, drawing through `SpriteBatch` |
| `scene/Camera2D` | Orthographic 2D camera, y down |
| `scene/Tilemap` | Character tile grids, collision, visible-tile iteration |
| `core/IniFile` | INI reading and writing for settings files |
| `core/Project` | `ProjectSettings` (`project.ini`) |
| `core/UndoStack` | Command pattern: `Command`, `ValueCommand`, `FunctionCommand`, `UndoStack` |
| `render/PickingPass` | Object ID under a pixel, via a 1x1 ID render and delayed readback |
| `core/Profile` | `AE_PROFILE_*` macros for Tracy; empty unless built with `AE_PROFILING` |
| `core/Log` | Thread-safe log, plus a ring buffer the editor Console reads |
| `core/Paths` | Locates the executable and its compiled `shaders/` |
| `core/FileWatcher` | Polls files for changes (shader hot-reload) |
| `platform/Window` | SDL3 window, Vulkan surface creation, instance extensions |
| `render/VulkanContext` | Instance, validation messenger, GPU selection, device, queue, VMA, `immediateSubmit()` |
| `render/Swapchain` | Swapchain plus per-image present semaphores; recreation |
| `render/FrameManager` | Per-frame command pools, buffers, fences and semaphores |
| `render/RenderTarget` | Offscreen color image (tracks its own layout) plus a D32 depth buffer |
| `render/Buffer` | VMA-backed buffers; `createDeviceBuffer()` uploads through a staging buffer |
| `assets/AssetDatabase` | Finds a project's assets, gives them IDs, imports them, notices changes |
| `assets/Importers` | Source files to engine files: textures, models, audio, and their previews |
| `assets/Model`, `assets/AudioClip` | The imported mesh format (`.aemodel`) and decoded sound |
| `render/Texture` | PNG/JPG via stb_image (blit-generated mipmaps) and KTX2 (mips uploaded as stored); samplers |
| `render/Mesh` | `Vertex` format, cube/plane generators, `GpuMesh` upload |
| `render/Descriptors` | Set layout builder, descriptor pool, write helpers |
| `render/BindlessTextures` | One update-after-bind array holding every texture; slot allocation |
| `render/Ktx2` | KTX2 reader: BCn, uncompressed, zstd, and Basis Universal (transcoded to BC7, or RGBA8 on GPUs without BC) |
| `render/DeletionQueue` | Deferred destruction, flushed per frame slot |
| `render/PipelineBuilder` | Graphics pipeline creation with sensible defaults |
| `render/MeshPass` | Lit, textured, depth-tested meshes; per-frame UBO; shader hot-reload |
| `scene/FlyCamera` | First-person camera; Vulkan-correct projection |
| `scene/Scene` | Entities in an EnTT registry, the parent/child tree, world matrices, systems, `SceneCamera` |
| `scene/Components` | The component structs |
| `scene/ComponentRegistry` | Reflection: which components exist and what fields they have |
| `scene/SceneSerializer` | Scenes and single entities to and from JSON |
| `scene/SceneRenderer` | Draws a `Scene`: meshes and lights, then sprites; texture cache |
| `render/Screenshot` | GPU-to-CPU readback, written as PNG |
| `render/VkUtils` | `AE_VK_CHECK`, image barriers, blits, shader loading |

## Drawing a mesh

`MeshPass` uses three ways of getting data to shaders, each suited to how often it changes:

| Data | Mechanism | Changes |
|---|---|---|
| View-projection, camera position, ambient, up to 16 lights | Uniform buffer in **set 0** (one per frame in flight) | Once per frame |
| Every texture | Bindless array in **set 1**, bound once per pass | When textures load |
| Which texture to use | Index in push constants | Per draw |
| Model matrix, tint, tiling | **Push constants** | Per draw |

**Lights.** `render/Light.h` defines directional, point and spot lights. Each frame `MeshPass` packs the enabled ones (up to `MeshPass::kMaxLights` = 16) into a fixed-size array in the set 0 uniform buffer, and `mesh.frag` loops over them. A directional light lights everything from one direction. Point and spot lights fade with inverse-square distance, smoothly cut to zero at their range; spot lights also fade between an inner and outer cone angle. In the editor, a directional light's `position` is only where its icon is drawn. Hundreds of lights need clustered or tiled lighting, which is milestone 9.

Shaders live in `shaders/` and compile to `bin/shaders/*.spv` at build time. `MeshPass` watches those `.spv` files and rebuilds its pipeline when they change, keeping the old one if the new shaders fail. The editor also watches the GLSL sources and reruns the `ae_shaders` build target when you save, so editing a shader updates the viewport in about a second.

## Key choices

- **Vulkan 1.3 core features only**: dynamic rendering (no `VkRenderPass`), synchronization2, buffer device address, descriptor indexing. This removes most legacy boilerplate and sets up bindless rendering later.
- **volk** loads Vulkan at runtime; nothing links `vulkan-1` directly. `VK_NO_PROTOTYPES` is defined project-wide.
- **vk-bootstrap** handles instance, device and swapchain creation. Read its source once to see what it does for you.
- **VMA** handles all GPU memory. Always include it through `adventure/render/Vma.h`.
- **Bindless textures** from the start: draws never rebind descriptor sets, which sets up GPU-driven rendering later.
- **KTX2** is what every imported texture becomes: mips included, and compressed with Basis Universal unless its settings say otherwise.
- **Everything fetched at pinned versions** ([cmake/Dependencies.cmake](../cmake/Dependencies.cmake)), so builds are reproducible on Windows and Linux.
- **Shaders** are GLSL, compiled to SPIR-V at build time into `bin/shaders/`. Slang is a natural future upgrade.

## Where it's going

See [ROADMAP.md](ROADMAP.md). The big upcoming structural pieces:

- **Render graph:** passes declare which resources they read and write; barriers and transient images are derived automatically. It replaces the conservative `transitionImage()` helper.
- **Scripting:** C#, on .NET hosted inside the engine, written in a script editor panel or any other editor. Exceptions in scripts are caught and reported instead of crashing the editor, but scripts aren't sandboxed: .NET has no in-process sandbox.

## Scenes

A `Scene` ([scene/Scene.h](../engine/include/adventure/scene/Scene.h)) is a set of entities in an EnTT registry. An entity is just a handle; what it is depends on its **components**, which are plain structs. Every entity has an `EntityInfo` (a stable 64-bit ID, a name, its parent and children) and a `TransformComponent` relative to its parent. Handles are only good until the scene is reloaded, so anything that lasts longer (undo, selection, files) uses the ID. A scene holds no GPU objects: it can be built, saved and tested without a window. `SceneRenderer` draws one, given a `SceneCamera` from a camera entity (the runtime) or a `FlyCamera` (the editor).

**Reflection.** C++20 can't list a struct's members, so [ComponentRegistry.cpp](../engine/src/scene/ComponentRegistry.cpp) describes each component once: its fields, their types, limits, labels and tooltips, and when they apply. The Inspector draws widgets from that table, the serializer reads and writes files from it, and undo and play mode use the serializer. **To add a component:** write the struct in `Components.h`, describe it in the table, and give it behaviour in `Scene::update` or `SceneRenderer`. Nothing in the editor changes.

**Scene files** are JSON, ending in `.scene.json`. Floats are written as the shortest decimal that reads back to exactly the same value, and number lists stay on one line, so files are readable and diffs are small. Missing fields keep their defaults, so adding a field doesn't break old scenes; unknown components, wrong types, duplicate IDs and newer versions are refused with a reason, and a failed load leaves the open scene alone. Saving writes a temporary file and then renames it.

**Conventions.** World space is y up. Cameras and lights point along local -Z, as in glTF. Rotations are Euler angles applied Y, then X, then Z. Reparenting keeps an entity where it is on screen, except that skew (from a rotated child of a stretched parent) can't be stored and is dropped.

**Sprites in a scene** are quads in the entity's XY plane. They're drawn after the meshes with the depth test on and depth writes off, sorted by `order` and then back to front, in one draw call. They keep their exact colors: lights don't affect them.

**Play mode** saves the scene to a string on Play and loads it back on Stop. IDs survive, so the selection does too.

## Assets

An **asset** is a texture, model or sound in a project's `assets/` folder. The file you put there is the source and is never changed. The engine loads an **imported** version made from it:

```
assets/models/rocket.glb          the source (commit it)
assets/models/rocket.glb.meta     its ID and import settings (commit it)
.cache/assets/<id>-<hash>.aemodel imported result, its textures and preview (ignored by git)
```

**IDs.** The `.meta` file holds a random 64-bit ID, made the first time the editor sees the file. Scenes store an `AssetRef`: the ID plus the path. The ID decides, so an asset can be renamed or moved, in the editor or outside it along with its `.meta`, and scenes still find it. The path is there for readable diffs, and for when there's no ID (scenes from before milestone 7, hand-written ones). A copied file with a copied `.meta` gets a new ID; the original keeps its own. A `.meta` that can't be read (a merge conflict, say) is left alone, because replacing it would break every scene using that ID.

**Importing.** The cache file's name includes a hash of the source, its settings and `kImporterVersion`, so "is it up to date?" is just "does that file exist?". Deleting `.cache/` is always safe. In the editor, one background thread imports and also re-reads the folder every 0.7 seconds, and `AssetDatabase::update()` picks up the results on the main thread. The runtime imports on the spot instead and never writes `.meta` files, so a headless render is the same whether or not the cache was warm.

**Hot-reload.** Each finished import raises `Asset::version`. `SceneRenderer` and the editor's previews compare it with the version they loaded and swap the GPU object through the deletion queue. Until a new version is ready, or if it can't be imported, the old one stays on screen.

**Textures** become KTX2 with mipmaps, averaged as light rather than as sRGB bytes. By default they're Basis Universal UASTC with zstd on top, which transcodes to BC7 (a quarter of RGBA8's memory). Turn off *Compress* for pixel art; images under 64 pixels start that way.

**Models** are glTF 2.0. Every node is baked into one mesh, split into `Submesh`es by material (color plus texture), so a model is one entity. Images inside the file are imported with it; images next to it are assets of their own. Animation, skinning, morph targets and the rest of the PBR material are not imported yet, and files that need Draco or meshopt compression are refused with a reason.

## Editor

The editor's code is split between `EditorLayer.cpp` (lifecycle, menus, panels, undo, scene files), `EditorViewport.cpp` (camera controls, gizmos, picking, icons) and `EditorAssets.cpp` (asset Inspector, asset fields, adding assets to the scene).

**Undo/redo** ([core/UndoStack.h](../engine/include/adventure/core/UndoStack.h)) uses the command pattern: each edit is a `Command` that can undo and redo itself. The editor applies edits live, so a command is recorded *after* the change. An entity's before and after are stored as text from `entityToJson()` and entities are found by their stable ID, so one kind of command covers every field of every component, and a deleted entity comes back with its children and the same ID. An Inspector edit opens at the first real change and is recorded when the widget is let go (`EditSession`), so a two-second drag is one undo step. Selection changes apply at the start of the next frame, so a value being typed still reaches the entity it was typed for. Shortcuts are ignored mid-drag. Nothing is recorded in play mode, since Stop restores the scene. The stack also remembers where the file was last saved, which is how the editor knows about unsaved changes, including after undoing back to the saved state.

**Picking** ([render/PickingPass.h](../engine/include/adventure/render/PickingPass.h)): a click draws the scene again with each object's ID (`DrawItem::id`) into an R32_UINT image, with the same depth test and culling as the real pass, so exactly what's visible is what gets picked. The image is **1x1**: the viewport is shifted so the clicked pixel lands on it. That means no full-size ID buffer and nothing to resize, and the pass only runs on frames with a click. The pixel is copied into a host-readable buffer and read `kFramesInFlight` frames later, when that frame slot's fence has been waited on anyway, so there's no stall. Static entities draw ID 0: they select nothing but still hide what's behind them. Light and camera icons are picked in 2D instead (they're an overlay, not geometry).

**Gizmos** come from ImGuizmo. It needs OpenGL-style clip space, so it gets the projection without the Vulkan Y flip. It returns a world matrix, which is taken back into the parent's space, and only the part the current mode changes is written: moving never adds rounding noise to the rotation.

**Settings.** `ProjectSettings` is `<project>/project.ini`, shared and committed; the runtime reads it too. `Preferences` holds personal settings in the user's preference folder. Both use the small `IniFile` reader/writer, where a missing or broken value just means the default.

## 2D rendering

2D lives next to the 3D path and shares the frame, the bindless texture array design and the offscreen target. A 2D layer owns an `ae::Renderer2D`: its own `BindlessTextures`, a nearest sampler (pixel art), a linear one (text), and a `SpriteBatch`.

**SpriteBatch.** Each `Sprite` (position, size, rotation, UV rectangle, color, bindless texture index, draw order) becomes one 80-byte instance. There is no vertex buffer: the vertex shader builds the quad's 6 corners from `gl_VertexIndex` and reads the sprite from a per-instance vertex binding, and the fragment shader picks its texture with `nonuniformEXT(index)`. Sprites are grouped by `begin(viewProjection)`, usually one group for the world camera and one for the HUD, and each group is **one draw call** whatever its size or textures. Within a group, sprites are stable-sorted by `order`, so a game can sort characters by their feet's y without worrying about the order it drew them in. The CPU half (`SpriteList`) has no Vulkan in it and is unit-tested.

**Color.** 2D art is loaded as UNORM, not sRGB, and written to the UNORM target unchanged, so on-screen pixels are exactly the image's pixels. The 3D path lights in linear space and encodes to sRGB itself.

**Camera2D.** Orthographic, x right, **y down**: like screen pixels and tilemap rows, and like Vulkan's clip space, so no flip is needed. `zoom` is screen pixels per world unit; games keep it a whole number for crisp pixel art. `Camera2D::screen(size)` gives a pixel camera for UI.

**Atlases.** A `.atlas` text file names rectangles in one image. Sprites are padded with a copy of their own edge pixels, so sampling at a sprite's edge never picks up its neighbour.

**Tilemaps.** One character per tile, from a text file. `move()` slides a box through the map one axis at a time, stopping flush at solid tiles; `forEachTileIn()` visits only the tiles the camera can see.

**Text (MSDF).** `tools/bake_font.py` bakes a font into a multi-channel signed distance field atlas: each texel stores distances to glyph edges in R, G and B. The fragment shader takes the median as the distance to the outline and turns it into about one pixel of anti-aliased edge, using `fwidth` to know how big the glyph is on screen. Text stays sharp from tiny to huge with one 356×356 texture. Glyphs are ordinary sprites with `msdfRange` set, so text shares the batch and its draw calls. `FontData` (parsing, measuring, layout with alignment and line breaks) is CPU-only and unit-tested.

**Gem Arena** ([samples/GemArena/src](../samples/GemArena/src)) is the sample 2D game: a `Layer` with its logic in `onFixedUpdate` and a seeded random generator, so a headless run is identical every time. That's what the `gem_arena` golden image relies on. Its title screen runs an attract mode, in which the player is steered by a breadth-first search over the tile grid to the nearest gem.

## Testing

`tests/` builds two programs, both run by `ctest`:

- **`ae_tests`**: unit tests with [doctest](https://github.com/doctest/doctest) for code that needs no GPU: the fixed timestep, input, the layer stack, the KTX2 reader (with handmade valid and broken files), the importers and asset database (on temporary projects), camera math, meshes, lights, light outlines, the deletion queue, settings files, undo/redo, editor camera controls and gizmo rotation maths, scenes (the tree, reflection, files, refusing bad input), and the 2D pieces (2D camera, sprite list, atlas, font layout with the real sample font, tilemap collision). Each `TEST_CASE` is its own ctest entry (label `unit`).
- **`render.golden_scene`**, **`render.golden_components`**, **`render.golden_models`** and **`render.golden_gem_arena`** (label `gpu`): render the Sandbox's three scenes (30, 60 and 20 frames) and Gem Arena (240 frames) headless and compare them with [`tests/golden/`](../tests/golden/) using `ae_imgdiff`. Small differences between GPUs and drivers are expected, so each allows up to 0.5% of pixels to differ by more than 16/255. A real rendering bug changes far more. On failure it writes the render and a diff image (differences in red) to `build/<preset>/tests/`.

CI runs everything on Linux, with lavapipe as the GPU, and the unit tests on Windows.

## Profiling

Configure with `-DAE_PROFILING=ON` to build in the [Tracy](https://github.com/wolfpld/tracy) client. The `AE_PROFILE_FUNCTION()` and `AE_PROFILE_SCOPE("name")` macros ([core/Profile.h](../engine/include/adventure/core/Profile.h)) mark timed zones, and the frame loop marks each frame plus its phases: events, fixed update, waiting for the GPU, update, render, submit and present. Without the option the macros compile to nothing. Only CPU time is measured so far; GPU timings need Vulkan timestamp queries, which come with the render graph (milestone 9).

