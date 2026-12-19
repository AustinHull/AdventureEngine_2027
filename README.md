# AdventureEngine_2027

An open-source 2D/3D game engine and developer kit, built on **Vulkan 1.3** and **C++20**, for **Windows and Linux**.

It ships as two programs on one engine:

| Program | What it is |
|---|---|
| **AdventureEditor** | The developer kit: a docked GUI where you import assets, edit scenes, tweak properties, and preview and play your game in a live viewport. |
| **AdventureRuntime** | The player: runs a game without the editor. It also has a headless mode for CI and automated tests. |

> **Status: milestones 1–2 of 11 complete.** The renderer draws lit, textured, depth-tested meshes (vertex/index buffers, bindless textures, mipmapped PNG and block-compressed KTX2 textures, a per-frame deletion queue) into an offscreen target. The runtime presents it; the editor shows it in a Viewport you can fly through, with a Scene Hierarchy, an Inspector for transforms, tint, textures and lights (directional, point and spot, each shown as an icon in the Viewport), a Content Browser, a Console, Stats, Play/Pause/Stop, and shader hot-reload. See [docs/ROADMAP.md](docs/ROADMAP.md).

**Controls (editor Viewport and runtime):** hold the right mouse button to look; WASD to move, Q/E down/up, Shift to go faster.

![AdventureEditor: Viewport, Hierarchy, Inspector, Content Browser and Stats](docs/images/editor.png)

## Quick start

You need a C++20 compiler, CMake 3.25+, Ninja (on Linux) and a Vulkan 1.3 GPU driver. All libraries are fetched and built automatically. See [docs/BUILDING.md](docs/BUILDING.md) for per-platform setup.

```bash
cmake --preset debug
cmake --build --preset debug
./build/debug/bin/AdventureEditor
```

Windows (Visual Studio 2022):

```bat
cmake --preset vs2022
cmake --build --preset vs2022-debug
build\vs2022\bin\AdventureEditor.exe
```

Headless smoke test (no window needed):

```bash
./build/debug/bin/AdventureRuntime --headless --frames 60 --screenshot out.png
```

## Repository layout

```
engine/      Engine core library (Adventure::Engine)
  include/adventure/core       Application, logging, paths
  include/adventure/platform   Window (SDL3)
  include/adventure/render     Vulkan context, swapchain, frames, render targets, passes
editor/      AdventureEditor: the developer kit (Dear ImGui)
runtime/     AdventureRuntime: the game player
shaders/     GLSL sources, compiled to SPIR-V at build time
samples/     Sample projects opened by the editor
cmake/       Build helpers (dependencies, shaders, warnings)
tools/       Asset tools (png_to_ktx2.py: PNG to KTX2 with mips, optional BC1)
docs/        Architecture, roadmap, build guide, Vulkan notes
```

## Documentation

- [docs/BUILDING.md](docs/BUILDING.md): toolchain setup on Windows and Linux, validation layers, debugging tools
- [docs/ARCHITECTURE.md](docs/ARCHITECTURE.md): how the engine, editor and runtime fit together
- [docs/ROADMAP.md](docs/ROADMAP.md): milestones and what "done" means for each
- [docs/VULKAN_FOR_GL_DEVELOPERS.md](docs/VULKAN_FOR_GL_DEVELOPERS.md): how OpenGL/WebGL concepts map to this codebase
- [CONTRIBUTING.md](CONTRIBUTING.md): code style and how to contribute

## Built with

[Vulkan-Headers](https://github.com/KhronosGroup/Vulkan-Headers) ·
[volk](https://github.com/zeux/volk) ·
[vk-bootstrap](https://github.com/charles-lunarg/vk-bootstrap) ·
[Vulkan Memory Allocator](https://github.com/GPUOpen-LibrariesAndSDKs/VulkanMemoryAllocator) ·
[SDL3](https://github.com/libsdl-org/SDL) ·
[Dear ImGui](https://github.com/ocornut/imgui) ·
[GLM](https://github.com/g-truc/glm) ·
[stb](https://github.com/nothings/stb) ·
[glslang](https://github.com/KhronosGroup/glslang)

## License

[MIT](LICENSE)
