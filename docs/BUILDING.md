# Building AdventureEngine_2027

The build fetches and compiles every library itself (SDL3, ImGui, VMA, volk, vk-bootstrap, GLM, stb, and glslang if needed), so a fresh clone builds the same way everywhere. The first configure takes a few minutes; later builds are incremental.

You need:

- A **C++20 compiler**: MSVC 2022 (17.6+), GCC 13+, or Clang 17+
- **CMake 3.25+**, plus **Ninja** on Linux
- A **GPU driver with Vulkan 1.3** (most GPUs from 2016 onward)
- Recommended: the **Vulkan SDK** (validation layers, `glslc`, `vulkaninfo`)

## Windows

1. Install **Visual Studio 2022** with the *Desktop development with C++* workload (it includes CMake).
2. Install the **Vulkan SDK** from <https://vulkan.lunarg.com/sdk/home#windows>. Its installer sets `VULKAN_SDK`, so the build finds `glslc` and the validation layers.
3. Configure and build:

   ```bat
   cmake --preset vs2022
   cmake --build --preset vs2022-debug
   build\vs2022\bin\AdventureEditor.exe
   ```

   You can also open the folder in Visual Studio or CLion; both read `CMakePresets.json`.

   On a newer Visual Studio, or to use Ninja, run `cmake --preset debug` from a *Developer PowerShell*.

## Linux (Ubuntu / Debian)

```bash
sudo apt install build-essential cmake ninja-build git pkg-config \
    libx11-dev libxext-dev libxrandr-dev libxcursor-dev libxi-dev libxss-dev \
    libxkbcommon-dev libwayland-dev wayland-protocols libegl-dev libdecor-0-dev \
    libasound2-dev libpulse-dev \
    vulkan-tools vulkan-validationlayers glslc
```

**Sound:** SDL only includes the sound systems whose headers are installed when it's built. Without `libasound2-dev` or `libpulse-dev` everything else works, but the editor can't play audio previews. If you install them later, delete `build/<preset>` and build again.

On other distributions, install the same X11/Wayland development headers SDL3 needs, plus your distro's Vulkan validation layers. You can also use the LunarG SDK tarball from <https://vulkan.lunarg.com/sdk/home#linux> (run `source setup-env.sh` before configuring).

```bash
cmake --preset debug
cmake --build --preset debug
./build/debug/bin/AdventureEditor
```

Check that your GPU supports Vulkan 1.3:

```bash
vulkaninfo --summary
```

> **Hybrid-GPU laptops (NVIDIA + AMD/Intel):** the engine prefers the discrete GPU. To force one, set `VK_LOADER_DRIVERS_SELECT`, e.g. `VK_LOADER_DRIVERS_SELECT='*nvidia*'`.

### Headless build (servers / CI)

Machines without X11 or Wayland headers can still build and test the renderer:

```bash
cmake --preset headless
cmake --build --preset headless
./build/headless/bin/AdventureRuntime --headless --frames 60 --screenshot out.png
```

The editor still compiles in this build, but it can't open a window.

If the machine slows to a crawl while building, it's probably out of memory: each compiler process can take several hundred MB, and Ninja starts one per CPU thread. Limit it with `cmake --build --preset debug -j 3`.

## Presets

| Preset | Use it for |
|---|---|
| `debug` | Day-to-day development. Validation layers are on when installed. |
| `release` | Performance testing. |
| `headless` | Linux CI or servers without window-system headers. |
| `vs2022` | Visual Studio solution (Debug and Release configurations). |

## Tests

```bash
ctest --test-dir build/debug --output-on-failure          # everything
ctest --test-dir build/debug --output-on-failure -LE gpu  # skip the ones that need a GPU
ctest --test-dir build/debug -R Input                     # only tests whose name matches
```

`ae_tests` can also run directly (`build/debug/bin/ae_tests`), which takes doctest's options such as `--test-case="*KTX2*"`.

The golden-image tests render a sample and compare it with an image in `tests/golden/`. If you change how one looks on purpose, render a new golden image with lavapipe (what CI uses) and check it before committing:

```bash
VK_LOADER_DRIVERS_SELECT='*lvp*' ./build/debug/bin/AdventureRuntime --headless --frames 30 --screenshot tests/golden/scene.png
VK_LOADER_DRIVERS_SELECT='*lvp*' ./build/debug/bin/AdventureRuntime --headless --scene scenes/components.scene.json --frames 60 --screenshot tests/golden/components.png
VK_LOADER_DRIVERS_SELECT='*lvp*' ./build/debug/bin/AdventureRuntime --headless --scene scenes/models.scene.json --frames 20 --screenshot tests/golden/models.png
VK_LOADER_DRIVERS_SELECT='*lvp*' ./build/debug/bin/AdventureRuntime --headless --game gem-arena --frames 240 --screenshot tests/golden/gem_arena.png
```

Tests are built by default. Turn them off with `-DAE_BUILD_TESTS=OFF`.

## 2D assets: fonts and Gem Arena's art

Both are generated and committed, so a normal build needs neither tool. Rerun them after changing a font or the art.

**Fonts** become an MSDF atlas plus a `.font` metrics file:

```bash
pip install pillow
python3 tools/bake_font.py samples/GemArena/assets/fonts/NotoSans-Bold.ttf samples/GemArena/assets/fonts/NotoSans-Bold
```

The first run builds msdf-atlas-gen from `tools/font-baker/` into `build/font-baker/` (CMake fetches FreeType 2.15.0 and msdf-atlas-gen v1.4). It writes ASCII 32–126; kerning comes through only from fonts with a classic `kern` table (Noto Sans has GPOS kerning, which msdf-atlas-gen doesn't read). Use fonts whose license allows redistribution, and keep the license next to the font.

**Gem Arena's sprites** are drawn in code:

```bash
python3 tools/make_gem_arena_art.py
```

It writes `samples/GemArena/assets/textures/gem_arena.png` and `gem_arena.atlas`. If the picture changes, update the `gem_arena` golden image too.

**The Sandbox's rocket and chime** are generated too: `python3 tools/make_sandbox_assets.py`.

## Profiling with Tracy

```bash
cmake --preset release -DAE_PROFILING=ON
cmake --build --preset release
```

Then run the editor or runtime and connect the **Tracy profiler** to it. Use the same version that `cmake/Dependencies.cmake` pins (v0.15.1): download a release from <https://github.com/wolfpld/tracy/releases> on Windows, or build `profiler/` from the Tracy source on Linux. The client only collects data while a profiler is connected, so a profiling build is safe to leave running. Profile release builds: debug builds are much slower and give a misleading picture.

## Settings files

| File | What | Shared? |
|---|---|---|
| `<project>/project.ini` | Project name, startup scene, which game the runtime plays, window size, v-sync, fixed update rate | Yes: commit it with the project |
| `<asset>.meta` | An asset's ID and import settings | Yes: always commit, move and delete it together with its file |
| `<project>/.cache/` | Imported assets and previews | No: safe to delete, it's rebuilt when needed |
| Editor preferences | Camera speed and sensitivity, invert Y, snapping steps, theme, UI scale, undo limit | No: per user, in SDL's preference folder (`~/.local/share/AdventureEngine/AdventureEditor/preferences.ini` on Linux, `%APPDATA%\AdventureEngine\AdventureEditor\` on Windows) |
| `build/<preset>/bin/editor_layout.ini` | Dear ImGui's panel layout | No: delete it (or View > Reset Layout) to get the default layout back |

The `.ini` and `.meta` files are plain text and fine to edit by hand; unknown or broken values fall back to the defaults.

On Linux, many desktops (Cinnamon, GNOME, KDE by default) use Alt + drag to move windows, so the editor's Alt + left drag orbit never arrives. Use Shift + middle drag instead, or change the window manager's modifier key.

## Validation layers

Debug builds turn on `VK_LAYER_KHRONOS_validation` when it is installed. It is the single most useful Vulkan debugging tool: it checks every API call and prints errors to the console (and the editor's Console panel). If it is missing, the engine logs a warning and keeps running without it.

Command-line overrides for both programs: `--validation` and `--no-validation`.

## Recommended tools

- **RenderDoc** (<https://renderdoc.org>): frame capture and inspection. Launch AdventureEditor or AdventureRuntime from it.
- **Tracy** (<https://github.com/wolfpld/tracy>): frame profiler; see [Profiling with Tracy](#profiling-with-tracy).
- **Vulkan Configurator (vkconfig)**: ships with the SDK. Toggles layers and synchronization validation without code changes.
- **clangd** or **Visual Studio IntelliSense**: CMake exports `compile_commands.json` for clangd.

## Bumping dependencies

Every version is pinned in [`cmake/Dependencies.cmake`](../cmake/Dependencies.cmake). Change a `GIT_TAG`, delete `build/`, and re-configure.
