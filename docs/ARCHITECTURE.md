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

The editor is **not** a separate tool that talks to the engine. It is an ordinary engine `Application` with extra UI. The game you preview in the editor runs on exactly the same code the runtime ships, so there are no "works in editor, broken in game" surprises.

## The frame

`ae::Application::run()` (in [engine/src/core/Application.cpp](../engine/src/core/Application.cpp)) owns the loop. Each frame:

1. **Wait** on this frame slot's fence: the GPU has finished the last frame that used these resources. Then run that slot's **deletion queue** (see below).
2. **Acquire** a swapchain image (skipped when headless).
3. **Record** commands: the engine calls `onUpdate()`, then `onRender()`, on the subclass.
4. **Submit**: wait for the acquire semaphore, signal the per-image render-finished semaphore and the frame fence.
5. **Present.**

`kFramesInFlight = 2` lets the CPU record frame N+1 while the GPU draws frame N.

The contract for `onRender()`: the swapchain image arrives in `UNDEFINED` layout and must be left in `PRESENT_SRC_KHR`.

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
| `core/Log` | Thread-safe log, plus a ring buffer the editor Console reads |
| `core/Paths` | Locates the executable and its compiled `shaders/` |
| `core/FileWatcher` | Polls files for changes (shader hot-reload) |
| `platform/Window` | SDL3 window, Vulkan surface creation, instance extensions |
| `render/VulkanContext` | Instance, validation messenger, GPU selection, device, queue, VMA, `immediateSubmit()` |
| `render/Swapchain` | Swapchain plus per-image present semaphores; recreation |
| `render/FrameManager` | Per-frame command pools, buffers, fences and semaphores |
| `render/RenderTarget` | Offscreen color image (tracks its own layout) plus a D32 depth buffer |
| `render/Buffer` | VMA-backed buffers; `createDeviceBuffer()` uploads through a staging buffer |
| `render/Texture` | PNG/JPG via stb_image (blit-generated mipmaps) and KTX2 (mips uploaded as stored); samplers |
| `render/Mesh` | `Vertex` format, cube/plane generators, `GpuMesh` upload |
| `render/Descriptors` | Set layout builder, descriptor pool, write helpers |
| `render/BindlessTextures` | One update-after-bind array holding every texture; slot allocation |
| `render/Ktx2` | Minimal KTX2 reader (pre-built mips, BCn or uncompressed formats) |
| `render/DeletionQueue` | Deferred destruction, flushed per frame slot |
| `render/PipelineBuilder` | Graphics pipeline creation with sensible defaults |
| `render/MeshPass` | Lit, textured, depth-tested meshes; per-frame UBO; shader hot-reload |
| `scene/FlyCamera` | First-person camera; Vulkan-correct projection |
| `scene/DemoScene` | Hand-built scene shared by runtime and editor (stand-in for the ECS) |
| `render/Screenshot` | GPU-to-CPU readback, written as PNG |
| `render/VkUtils` | `AE_VK_CHECK`, image barriers, blits, shader loading |

## Drawing a mesh

`MeshPass` uses three ways of getting data to shaders, each suited to how often it changes:

| Data | Mechanism | Changes |
|---|---|---|
| View-projection, camera position, ambient, up to 16 lights | Uniform buffer in **set 0** (one per frame in flight) | Once per frame |
| Every texture | Bindless array in **set 1**, bound once per pass | When textures load |
| Which texture to use | Index in push constants | Per draw |
| Model matrix, tint | **Push constants** | Per draw |

**Lights.** `render/Light.h` defines directional, point and spot lights. Each frame `MeshPass` packs the enabled ones (up to `MeshPass::kMaxLights` = 16) into a fixed-size array in the set 0 uniform buffer, and `mesh.frag` loops over them. A directional light lights everything from one direction. Point and spot lights fade with inverse-square distance, smoothly cut to zero at their range; spot lights also fade between an inner and outer cone angle. In the editor, a directional light's `position` is only where its icon is drawn. Hundreds of lights need clustered or tiled lighting, which is milestone 9.

Shaders live in `shaders/` and compile to `bin/shaders/*.spv` at build time. `MeshPass` watches those `.spv` files and rebuilds its pipeline when they change, keeping the old one if the new shaders fail. The editor also watches the GLSL sources and reruns the `ae_shaders` build target when you save, so editing a shader updates the viewport in about a second.

## Key choices

- **Vulkan 1.3 core features only**: dynamic rendering (no `VkRenderPass`), synchronization2, buffer device address, descriptor indexing. This removes most legacy boilerplate and sets up bindless rendering later.
- **volk** loads Vulkan at runtime; nothing links `vulkan-1` directly. `VK_NO_PROTOTYPES` is defined project-wide.
- **vk-bootstrap** handles instance, device and swapchain creation. Read its source once to see what it does for you.
- **VMA** handles all GPU memory. Always include it through `adventure/render/Vma.h`.
- **Bindless textures** from the start: draws never rebind descriptor sets, which sets up GPU-driven rendering later.
- **KTX2** is the shipping texture format (GPU-ready, mips included); PNG/JPG stay supported for quick iteration.
- **Everything fetched at pinned versions** ([cmake/Dependencies.cmake](../cmake/Dependencies.cmake)), so builds are reproducible on Windows and Linux.
- **Shaders** are GLSL, compiled to SPIR-V at build time into `bin/shaders/`. Slang is a natural future upgrade.

## Where it's going

See [ROADMAP.md](ROADMAP.md). The big upcoming structural pieces:

- **Render graph:** passes declare which resources they read and write; barriers and transient images are derived automatically. It replaces the conservative `transitionImage()` helper.
- **ECS (EnTT) and scene serialization:** the Hierarchy and Inspector become real, and play mode snapshots and restores the scene.
- **Asset database:** every asset gets a UUID and a `.meta` sidecar, imports convert to engine formats, and a file watcher triggers hot-reload.
- **Scripting:** Lua (sol2) first, sandboxed so a broken script can't crash the editor.
