# AdventureEngine_2027

An open-source 2D/3D game engine and developer kit, built on **Vulkan 1.3** and **C++20**, for **Windows and Linux**.

It ships as two programs on one engine:

| Program | What it is |
|---|---|
| **AdventureEditor** | The developer kit: a docked GUI where you import assets, edit scenes, tweak properties, and preview and play your game in a live viewport. |
| **AdventureRuntime** | The player: runs a game without the editor. It also has a headless mode for CI and automated tests. |

> **Status: milestones 1–6 of 11 complete.** See [docs/ROADMAP.md](docs/ROADMAP.md) for what's next.

![AdventureEditor: the components sample scene, with a child entity selected, the entity tree on the left and its components on the right](docs/images/editor.png)

## What works today

**Renderer**
- Lit, textured, depth-tested meshes drawn into an offscreen target, using Vulkan 1.3 dynamic rendering
- Bindless textures: every texture lives in one descriptor array, picked per draw by index
- PNG/JPG textures with generated mipmaps, and block-compressed KTX2 textures (BC1–7)
- Directional, point and spot lights, up to 16 per scene
- Shader hot-reload, and a per-frame deletion queue so resizing and reloading never stall the GPU

**Editor**
- A Viewport with editor camera controls: fly, orbit, pan, zoom and focus on the selection
- New, open and save scenes, with a prompt before anything that would lose unsaved changes
- An entity tree with drag-and-drop parenting, duplicate and delete, and an Inspector to add, edit and remove components
- Click any object to select it (an ID-buffer pass finds exactly what's under the mouse), with a selection box
- Move, rotate and scale gizmos (ImGuizmo) for objects and lights, with snapping and local/world axes
- Undo and redo for every scene edit, with a History panel to jump to any step
- Preferences (camera, snapping, theme, UI scale) saved per user; project settings in each project's `project.ini`
- Clickable icons that show each light's position, direction, range and cone
- Scene Hierarchy, plus an Inspector for object transforms, tint and textures, and for every light setting (type, color, intensity, range, cone angles)
- Content Browser with drag-and-drop import (double-click an image to apply it to the selected object), plus a Console and Stats
- Play / Pause / Stop: Stop restores the scene as it was before Play

**Scenes**
- Entities and components (EnTT): Transform, Mesh Renderer, Sprite Renderer, Camera, Light and Spin, in a parent/child tree
- Scenes are readable JSON files in the project's `assets/scenes/`, edited in the editor and played by the runtime
- One table describes every component's fields; the Inspector, scene files, undo and play mode all work from it, so adding a component is one struct and one table entry

**2D**
- A sprite batcher: tens of thousands of sprites in one draw call, sorted by draw order, any mix of textures (20,000 sprites take 1.4 ms a frame in a release build on a GTX 1650)
- Texture atlases, an orthographic 2D camera, and tilemaps with wall collision
- Crisp text at any size from MSDF fonts, baked with msdf-atlas-gen
- **Gem Arena**, a small game: collect gems, dodge slimes ([screenshot](docs/images/gem_arena.png))

**Runtime**
- Plays a project (`--project <dir>`): its `project.ini` picks the startup scene or a built-in game (Gem Arena or a sprite stress test), window size and update rate. Runs in a window or headless for CI, with screenshots for automated checks

**Engine structure**
- Programs are built from layers pushed onto one `Application`; gameplay runs on a fixed 60 Hz timestep
- Keyboard, mouse and gamepad input with held / pressed / released queries
- Unit tests and golden-image render tests (the 3D scene and Gem Arena), run by `ctest` and in CI on Linux and Windows
- Optional Tracy profiling (`-DAE_PROFILING=ON`)

## Controls

| Where | Input | Does |
|---|---|---|
| Editor Viewport and runtime | Hold right mouse button | Look around |
| Runtime; editor Viewport while looking | W A S D, Q / E, Shift | Move, down / up, faster |
| Gamepad (runtime; editor when the Viewport has focus) | Left stick, right stick, triggers, left stick click | Move, look, down / up, faster |
| Editor Viewport | Click an object or a light's icon | Select it (click empty space to deselect) |
| Editor Viewport | W / E / R, Ctrl while dragging | Move / rotate / scale gizmo; flip snapping |
| Editor Viewport | Shift + middle drag (or Alt + left drag) | Orbit around the selection |
| Editor Viewport | Middle drag, mouse wheel, F | Pan, zoom (fly speed while flying), focus on the selection |
| Editor | Ctrl+Z, Ctrl+Y (or Ctrl+Shift+Z), Delete | Undo, redo, delete the selection |
| Editor Hierarchy | Add Entity, right-click, drag | Create; add a child, duplicate or delete; reparent or reorder |
| Editor | Ctrl+N / Ctrl+O / Ctrl+S / Ctrl+Shift+S | New, open, save, save as |
| Editor | Ctrl+D | Duplicate the selection |
| Runtime | F12 / Esc | Save `screenshot.png` / quit |
| Gem Arena | W A S D, arrow keys, left stick or D-pad | Move |
| Gem Arena | Enter, Space, (A) or Start | Start / play again |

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

Play Gem Arena, or run the sprite stress test:

```bash
./build/debug/bin/AdventureRuntime --game gem-arena
./build/release/bin/AdventureRuntime --game sprite-stress --sprites 50000 --no-vsync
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
  include/adventure/render     Vulkan context, swapchain, textures, lights, 3D and sprite passes, atlases, fonts
  include/adventure/scene      Scenes (entities, components, reflection, JSON files, rendering), cameras, tilemaps
editor/      AdventureEditor: the developer kit (Dear ImGui)
runtime/     AdventureRuntime: the game player
shaders/     GLSL sources, compiled to SPIR-V at build time
samples/     Sample projects: Sandbox (3D scenes) and GemArena (2D game, its source and assets)
cmake/       Build helpers (dependencies, shaders, warnings)
tests/       Unit tests (doctest), image diff tool, golden images
tools/       Asset tools: png_to_ktx2.py (PNG to KTX2), bake_font.py (MSDF fonts),
             make_gem_arena_art.py (Gem Arena's sprites), font-baker/ (builds msdf-atlas-gen)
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
[ImGuizmo](https://github.com/CedricGuillemet/ImGuizmo) ·
[EnTT](https://github.com/skypjack/entt) ·
[nlohmann/json](https://github.com/nlohmann/json) ·
[Tracy](https://github.com/wolfpld/tracy) ·
[msdf-atlas-gen](https://github.com/Chlumsky/msdf-atlas-gen) and [FreeType](https://freetype.org) (font baking only)

Gem Arena's text uses [Noto Sans](https://notofonts.github.io) Bold, under the [SIL Open Font License](samples/GemArena/assets/fonts/OFL.txt). All of its art is drawn by `tools/make_gem_arena_art.py`.

## License

[MIT](LICENSE)
