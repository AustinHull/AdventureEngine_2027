# AdventureEngine_2027

An open-source 2D/3D game engine and developer kit, built on **Vulkan 1.3** and **C++20**, for **Windows and Linux**.

It ships as two programs on one engine:

| Program | What it is |
|---|---|
| **AdventureEditor** | The developer kit: a docked GUI where you import assets, edit scenes, tweak properties, and preview and play your game in a live viewport. |
| **AdventureRuntime** | The player: runs a game without the editor. It also has a headless mode for CI and automated tests. |

> **Status: milestones 1–3 of 11 complete.** See [docs/ROADMAP.md](docs/ROADMAP.md) for what's next.

![AdventureEditor: a spot light selected in the Viewport, with the Hierarchy, Inspector, Content Browser and Stats](docs/images/editor.png)

## What works today

**Renderer**
- Lit, textured, depth-tested meshes drawn into an offscreen target, using Vulkan 1.3 dynamic rendering
- Bindless textures: every texture lives in one descriptor array, picked per draw by index
- PNG/JPG textures with generated mipmaps, and block-compressed KTX2 textures (BC1–7)
- Directional, point and spot lights, up to 16 per scene
- Shader hot-reload, and a per-frame deletion queue so resizing and reloading never stall the GPU

**Editor**
- A Viewport you fly through, with clickable icons that show each light's position, direction, range and cone
- Scene Hierarchy, plus an Inspector for object transforms, tint and textures, and for every light setting (type, color, intensity, range, cone angles)
- Content Browser with drag-and-drop import (double-click an image to apply it to the selected object), plus a Console and Stats
- Play / Pause / Stop: Stop restores the scene as it was before Play

**Runtime**
- Plays the same scene in its own window, or headless for CI, with screenshots for automated checks

**Engine structure**
- Programs are built from layers pushed onto one `Application`; gameplay runs on a fixed 60 Hz timestep
- Keyboard, mouse and gamepad input with held / pressed / released queries
- Unit tests and a golden-image render test, run by `ctest` and in CI on Linux and Windows
- Optional Tracy profiling (`-DAE_PROFILING=ON`)

## Controls

| Where | Input | Does |
|---|---|---|
| Editor Viewport and runtime | Hold right mouse button | Look around |
| Runtime; editor Viewport while looking | W A S D, Q / E, Shift | Move, down / up, faster |
| Gamepad (runtime; editor when the Viewport has focus) | Left stick, right stick, triggers, left stick click | Move, look, down / up, faster |
| Editor Viewport | Click a light's icon | Select that light |
| Editor Hierarchy | Add Light | Add a directional, point or spot light in front of the camera |
| Runtime | F12 / Esc | Save `screenshot.png` / quit |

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

Run the tests (unit tests plus a rendered golden-image comparison):

```bash
ctest --test-dir build/debug --output-on-failure
```

Headless smoke test (no window needed):

```bash
./build/debug/bin/AdventureRuntime --headless --frames 60 --screenshot out.png
```

## Repository layout

```
engine/      Engine core library (Adventure::Engine)
  include/adventure/core       Application, layers, input, fixed timestep, logging, profiling
  include/adventure/platform   Window (SDL3)
  include/adventure/render     Vulkan context, swapchain, frames, textures, lights, passes
  include/adventure/scene      Fly camera and the demo scene
editor/      AdventureEditor: the developer kit (Dear ImGui)
runtime/     AdventureRuntime: the game player
shaders/     GLSL sources, compiled to SPIR-V at build time
samples/     Sample projects opened by the editor
cmake/       Build helpers (dependencies, shaders, warnings)
tests/       Unit tests (doctest), image diff tool, golden images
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
[glslang](https://github.com/KhronosGroup/glslang) ·
[doctest](https://github.com/doctest/doctest) ·
[Tracy](https://github.com/wolfpld/tracy)

## License

[MIT](LICENSE)
