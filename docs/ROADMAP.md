# Roadmap

Each milestone ends with something that runs and can be shown. Don't start the next one until the current one is solid and validation-clean.

**Guiding rule:** build the features your first small game needs, and nothing more. Plan to ship a tiny 2D game by milestone 6 and a small 3D scene by milestone 9.

## 1. Hello triangle ✅

- [x] Instance, device, swapchain, frames in flight (Vulkan 1.3, dynamic rendering, sync2)
- [x] Offscreen render target, blitted to the swapchain
- [x] Windowed runtime plus headless mode with PNG capture
- [x] Validation layers on in Debug when installed
- [x] Editor shell: docking, Viewport panel showing the offscreen target, Inspector, Console, Stats, Content Browser with import, Play/Pause/Stop
- [ ] **Your exercise:** run under RenderDoc and step through one frame

## 2. Meshes, textures, camera ✅

- [x] GPU buffers through VMA: vertex/index buffers uploaded with a staging buffer
- [x] Depth buffer
- [x] Descriptor sets: per-frame scene UBO (set 0)
- [x] Bindless textures: every texture in one descriptor array (set 1), indexed per draw
- [x] Texture loading with `stb_image`, sRGB, samplers with anisotropy, blit-generated mipmaps
- [x] KTX2 textures: pre-built mips and BC block compression (uncompressed or BCn, no supercompression); `tools/png_to_ktx2.py` converter
- [x] A fly camera with GLM; uniform buffer per frame
- [x] Shader hot-reload: save a file in `shaders/` while the editor runs
- [x] Editor: select objects, edit transform/tint/texture in the Inspector, apply textures from the Content Browser, fly the viewport camera
- [x] Play mode snapshots the scene; Stop restores it
- [x] Directional, point and spot lights (up to 16), shown as clickable icons in the editor Viewport with their range and cone, and added, retyped and edited in the Hierarchy and Inspector
- [x] Per-frame deletion queue: viewport resize and shader reload no longer stall the GPU

## 3. Engine structure ✅

- [x] Input abstraction (keyboard, mouse, gamepad via SDL3): held / pressed / released per frame, dead zones, the fly camera works with a gamepad
- [x] Layers: programs push layers onto the `Application` (events top-down with consumption; updates and rendering bottom-up); the editor and runtime are each a layer
- [x] Fixed timestep for gameplay (`onFixedUpdate` at 60 Hz, capped catch-up); headless runs are frame-exact
- [x] Tracy profiler integration (CPU zones, opt-in with `-DAE_PROFILING=ON`)
- [x] Unit tests with doctest, run by ctest on Linux and Windows CI
- [x] Golden-image test: headless render compared with `tests/golden/scene.png` on lavapipe in CI

## 4. 2D renderer ✅

- [x] Sprite batcher: one instanced draw per camera group, bindless textures per sprite, stable sort by draw order (20,000 sprites in 1.4 ms on a GTX 1650, release build)
- [x] Texture atlases (`.atlas` files), orthographic `Camera2D`, tilemaps with slide-along-walls collision
- [x] Text rendering with MSDF fonts (`tools/bake_font.py` drives msdf-atlas-gen; Noto Sans Bold sample font)
- [x] **Ship a tiny 2D game** in the runtime: Gem Arena (`--game gem-arena`), with an attract mode and its own golden-image test

## 5. Editor foundations ✅

- [x] Gizmos (ImGuizmo): translate, rotate, scale for objects; move and aim lights; snapping, local/world axes
- [x] Undo/redo (command pattern): every scene edit, one step per drag, History panel
- [x] Viewport camera controls (fly, orbit, pan, zoom, focus); picking by an ID buffer (a 1x1 R32_UINT pass, read back without stalling)
- [x] Editor preferences (per user) and project settings (`project.ini`, also read by the runtime)

## 6. ECS and scenes ✅

- [x] EnTT registry with stable entity IDs, a parent/child tree, and Transform (per-axis scale), MeshRenderer, SpriteRenderer, Camera, Light and Spin components
- [x] Hierarchy (drag to reparent and reorder) and Inspector driven by component reflection: one table entry per component
- [x] Scenes saved as JSON; startup scene per project; unsaved-changes prompts. (A binary format comes with packaging, milestone 10.)
- [x] Play mode snapshots the whole scene and Stop restores it exactly

## 7. Asset pipeline ✅

- [x] Asset database: a stable 64-bit ID per asset in a `.meta` file next to it, so scenes survive renames and moves
- [x] Importers, on a background thread: images to KTX2, glTF/GLB to the engine's mesh format (static geometry, base color and textures), WAV/MP3/FLAC/OGG to 16-bit WAV
- [x] Basis Universal and zstd-supercompressed KTX2 (with `basis_universal`, which does both, instead of KTX-Software)
- [x] Hot-reload: change, add, move or delete a file while the editor runs and it follows; a file that breaks keeps showing its last good version
- [x] Content Browser with previews, filter, rename, delete and drag-and-drop into the Viewport and Inspector; import settings in the Inspector
- [x] Models in scenes: `Mesh Renderer` can show an imported model

Sounds can be imported and previewed in the editor. Playing them in a game isn't covered by any milestone yet; it fits best with scripting (8).

## 8. C# scripting

- [ ] Host .NET inside the engine (CoreCLR through `hostfxr`), so the editor and runtime can run C#
- [ ] C# API for entities, components, input and logging, generated from or checked against the component table
- [ ] Script components: a C# class attached to an entity, with its public fields in the Inspector and saved in scenes
- [ ] Compile a project's scripts from the editor, and hot-reload them on save (a collectible `AssemblyLoadContext`)
- [ ] **Script editor panel**: open, edit and save `.cs` files inside the editor, with syntax highlighting, undo, find, unsaved-changes prompts, and compile errors marked on their lines
- [ ] Script exceptions are caught and shown in the Console with file and line, without taking down the editor
- [ ] Move Gem Arena out of the runtime into a C# project of its own

C# scripts run with the same access as any program: .NET has no in-process sandbox. Only open projects you trust.

## 9. 3D rendering

- [ ] PBR materials (metallic, roughness, normal maps from glTF), image-based lighting, glTF animation
- [ ] Shadow maps (cascaded for the sun, plus point and spot light shadows)
- [ ] Clustered lighting for hundreds of lights (today: 16 in a uniform array)
- [ ] HDR target plus tonemapping, bloom
- [ ] **Render graph** with automatic barriers
- [ ] GPU timings in Tracy (Vulkan timestamp queries)
- [ ] Physics: Jolt (3D), Box2D (2D)

## 10. Packaging

- [ ] Binary scene format, cooked from the JSON
- [ ] "Build Game" in the editor: cook assets, copy the runtime, write the project manifest
- [ ] Runtime loads a packaged project
- [ ] Ship compiled scripts and the .NET runtime with the game, so players don't need to install it
- [ ] Windows and Linux release artifacts from CI

## 11. Open-source polish

- [ ] Documentation site, API docs
- [ ] Sample projects (2D platformer, 3D scene)
- [ ] Issue/PR templates, release process, changelog
