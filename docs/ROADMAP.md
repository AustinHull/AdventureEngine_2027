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

## 2. Meshes, textures, camera

- [ ] GPU buffers through VMA: vertex/index buffers uploaded with a staging buffer
- [ ] Depth buffer
- [ ] Descriptor sets (then bindless with descriptor indexing)
- [ ] Texture loading (`stb_image`, then KTX2), samplers, mipmaps
- [ ] A fly camera with GLM; uniform buffer per frame
- [ ] Shader hot-reload (watch `shaders/`, rebuild pipelines)

## 3. Engine structure

- [ ] Input abstraction (keyboard, mouse, gamepad via SDL3)
- [ ] Layer/system update order, fixed timestep for gameplay
- [ ] Tracy profiler integration
- [ ] Unit tests (doctest or Catch2) plus image-comparison tests from headless screenshots in CI

## 4. 2D renderer

- [ ] Sprite batcher (one draw for thousands of sprites)
- [ ] Texture atlases, orthographic camera, tilemaps
- [ ] Text rendering (MSDF fonts)
- [ ] **Ship a tiny 2D game** in the runtime

## 5. Editor foundations

- [ ] Gizmos (ImGuizmo): translate, rotate, scale
- [ ] Undo/redo (command pattern)
- [ ] Viewport camera controls; picking by entity ID buffer
- [ ] Editor preferences and project settings

## 6. ECS and scenes

- [ ] EnTT registry: Transform, SpriteRenderer, MeshRenderer, Camera components
- [ ] Hierarchy and Inspector driven by component reflection
- [ ] Scene save/load (JSON first, binary later)
- [ ] Play mode snapshots the scene and Stop restores it

## 7. Asset pipeline

- [ ] Asset database: UUIDs and `.meta` files
- [ ] Importers: textures to KTX2, glTF to engine mesh, audio
- [ ] File watcher, hot-reload of assets in the editor
- [ ] Thumbnails in the Content Browser

## 8. Scripting

- [ ] Lua (sol2) bindings for entities, components and input
- [ ] Script components, hot-reload on save
- [ ] Sandboxing and error reporting into the Console

## 9. 3D rendering

- [ ] glTF scenes, PBR materials, image-based lighting
- [ ] Shadow maps (cascaded for the sun)
- [ ] HDR target plus tonemapping, bloom
- [ ] **Render graph** with automatic barriers
- [ ] Physics: Jolt (3D), Box2D (2D)

## 10. Packaging

- [ ] "Build Game" in the editor: cook assets, copy the runtime, write the project manifest
- [ ] Runtime loads a packaged project
- [ ] Windows and Linux release artifacts from CI

## 11. Open-source polish

- [ ] Documentation site, API docs
- [ ] Sample projects (2D platformer, 3D scene)
- [ ] Issue/PR templates, release process, changelog
