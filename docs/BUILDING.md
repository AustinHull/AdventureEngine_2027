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
    vulkan-tools vulkan-validationlayers glslc
```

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

## Presets

| Preset | Use it for |
|---|---|
| `debug` | Day-to-day development. Validation layers are on when installed. |
| `release` | Performance testing. |
| `headless` | Linux CI or servers without window-system headers. |
| `vs2022` | Visual Studio solution (Debug and Release configurations). |

## Validation layers

Debug builds turn on `VK_LAYER_KHRONOS_validation` when it is installed. It is the single most useful Vulkan debugging tool: it checks every API call and prints errors to the console (and the editor's Console panel). If it is missing, the engine logs a warning and keeps running without it.

Command-line overrides for both programs: `--validation` and `--no-validation`.

## Recommended tools

- **RenderDoc** (<https://renderdoc.org>): frame capture and inspection. Launch AdventureEditor or AdventureRuntime from it.
- **Tracy** (<https://github.com/wolfpld/tracy>): CPU/GPU profiler. It will be integrated in a later milestone.
- **Vulkan Configurator (vkconfig)**: ships with the SDK. Toggles layers and synchronization validation without code changes.
- **clangd** or **Visual Studio IntelliSense**: CMake exports `compile_commands.json` for clangd.

## Bumping dependencies

Every version is pinned in [`cmake/Dependencies.cmake`](../cmake/Dependencies.cmake). Change a `GIT_TAG`, delete `build/`, and re-configure.
