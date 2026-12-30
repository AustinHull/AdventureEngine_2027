# All third-party dependencies are fetched and built from source at pinned
# versions, so a fresh clone builds identically on Windows and Linux. The only
# system requirement is a Vulkan driver (the loader ships with it).
#
# To bump a dependency, change its GIT_TAG here and re-configure.

include(FetchContent)
set(FETCHCONTENT_QUIET OFF)

set(AE_VULKAN_SDK_TAG vulkan-sdk-1.4.370.0)

# --- Vulkan headers ---------------------------------------------------------
# Headers only: we never link vulkan-1 directly. volk loads the Vulkan loader
# at runtime, which is how most engines do it.
FetchContent_Declare(VulkanHeaders
    GIT_REPOSITORY https://github.com/KhronosGroup/Vulkan-Headers.git
    GIT_TAG        ${AE_VULKAN_SDK_TAG}
    GIT_SHALLOW    TRUE
    SYSTEM)

# --- volk: meta-loader for Vulkan entry points ------------------------------
set(VOLK_PULL_IN_VULKAN OFF CACHE BOOL "" FORCE)
FetchContent_Declare(volk
    GIT_REPOSITORY https://github.com/zeux/volk.git
    GIT_TAG        ${AE_VULKAN_SDK_TAG}
    GIT_SHALLOW    TRUE
    SYSTEM)

# --- vk-bootstrap: instance / device / swapchain setup ----------------------
set(VK_BOOTSTRAP_TEST OFF CACHE BOOL "" FORCE)
FetchContent_Declare(vk_bootstrap
    GIT_REPOSITORY https://github.com/charles-lunarg/vk-bootstrap.git
    GIT_TAG        v1.4.370
    GIT_SHALLOW    TRUE
    SYSTEM)

# --- Vulkan Memory Allocator ------------------------------------------------
FetchContent_Declare(VulkanMemoryAllocator
    GIT_REPOSITORY https://github.com/GPUOpen-LibrariesAndSDKs/VulkanMemoryAllocator.git
    GIT_TAG        v3.5.0
    GIT_SHALLOW    TRUE
    SYSTEM)

# --- SDL3: windowing, input, audio, gamepads --------------------------------
set(SDL_SHARED OFF CACHE BOOL "" FORCE)
set(SDL_STATIC ON  CACHE BOOL "" FORCE)
set(SDL_TEST_LIBRARY OFF CACHE BOOL "" FORCE)
set(SDL_EXAMPLES OFF CACHE BOOL "" FORCE)
# XTest is only used by SDL for synthetic input; skipping it avoids needing libxtst-dev.
set(SDL_X11_XTEST OFF CACHE BOOL "" FORCE)
FetchContent_Declare(SDL3
    GIT_REPOSITORY https://github.com/libsdl-org/SDL.git
    GIT_TAG        release-3.4.22
    GIT_SHALLOW    TRUE
    SYSTEM)

# --- GLM: math --------------------------------------------------------------
set(GLM_BUILD_TESTS OFF CACHE BOOL "" FORCE)
set(GLM_ENABLE_CXX_20 ON CACHE BOOL "" FORCE)
FetchContent_Declare(glm
    GIT_REPOSITORY https://github.com/g-truc/glm.git
    GIT_TAG        1.0.3
    GIT_SHALLOW    TRUE
    SYSTEM)

# --- stb: image loading / writing -------------------------------------------
FetchContent_Declare(stb
    GIT_REPOSITORY https://github.com/nothings/stb.git
    GIT_TAG        21866938dc8288aec83f31bb02e655a0d3847cd7
    SYSTEM)

# --- EnTT: entity-component-system ------------------------------------------
FetchContent_Declare(EnTT
    GIT_REPOSITORY https://github.com/skypjack/entt.git
    GIT_TAG        v3.16.0
    GIT_SHALLOW    TRUE
    SYSTEM)

# --- nlohmann/json: scene files ---------------------------------------------
set(JSON_BuildTests OFF CACHE INTERNAL "")
FetchContent_Declare(nlohmann_json
    GIT_REPOSITORY https://github.com/nlohmann/json.git
    GIT_TAG        v3.12.0
    GIT_SHALLOW    TRUE
    SYSTEM)

# --- Asset importers ---------------------------------------------------------
# Basis Universal: compressed textures (and zstd, which it bundles). Stays on
# 1.16.4: later versions add HDR and ASTC codecs we don't use, are eight times
# the download, and have files that take minutes to compile.
FetchContent_Declare(basisu
    GIT_REPOSITORY https://github.com/BinomialLLC/basis_universal.git
    GIT_TAG        1.16.4
    GIT_SHALLOW    TRUE
    SOURCE_SUBDIR  no-cmake)  # source only: see cmake/basisu

# cgltf: glTF models. dr_libs: WAV, MP3 and FLAC (stb has Ogg Vorbis).
FetchContent_Declare(cgltf
    GIT_REPOSITORY https://github.com/jkuhlmann/cgltf.git
    GIT_TAG        v1.15
    GIT_SHALLOW    TRUE
    SOURCE_SUBDIR  no-cmake)
FetchContent_Declare(dr_libs
    GIT_REPOSITORY https://github.com/mackron/dr_libs.git
    GIT_TAG        dfbebc36e7a17a0f9511798c1bd77d96f0e74413
    SOURCE_SUBDIR  no-cmake)

FetchContent_MakeAvailable(VulkanHeaders volk vk_bootstrap VulkanMemoryAllocator SDL3 glm stb EnTT nlohmann_json
    basisu cgltf dr_libs)
add_subdirectory(${CMAKE_CURRENT_LIST_DIR}/basisu ${CMAKE_BINARY_DIR}/basisu)
add_library(ae_import_libs INTERFACE)
target_include_directories(ae_import_libs SYSTEM INTERFACE ${cgltf_SOURCE_DIR} ${dr_libs_SOURCE_DIR})

# volk's static library needs the Vulkan headers we fetched above.
target_link_libraries(volk PUBLIC Vulkan::Headers)
target_link_libraries(volk_headers INTERFACE Vulkan::Headers)

add_library(ae_stb INTERFACE)
target_include_directories(ae_stb SYSTEM INTERFACE ${stb_SOURCE_DIR})

# --- Dear ImGui (docking branch): editor UI ---------------------------------
# ImGui has no CMake build of its own, so we compile the core plus the SDL3 and
# Vulkan backends into a small static library.
if(AE_BUILD_EDITOR)
    FetchContent_Declare(imgui
        GIT_REPOSITORY https://github.com/ocornut/imgui.git
        GIT_TAG        v1.93.1-docking
        GIT_SHALLOW    TRUE
        SYSTEM)
    # ImGuizmo: 3D move/rotate/scale gizmos drawn with ImGui (editor only).
    FetchContent_Declare(imguizmo
        GIT_REPOSITORY https://github.com/CedricGuillemet/ImGuizmo.git
        GIT_TAG        1.10
        GIT_SHALLOW    TRUE
        # Its own CMake build expects a different ImGui setup; we only need the
        # source. A SOURCE_SUBDIR without a CMakeLists.txt makes FetchContent
        # download it without configuring it.
        SOURCE_SUBDIR  no-cmake
        SYSTEM)
    FetchContent_MakeAvailable(imgui imguizmo)

    add_library(ae_imgui STATIC
        ${imgui_SOURCE_DIR}/imgui.cpp
        ${imgui_SOURCE_DIR}/imgui_demo.cpp
        ${imgui_SOURCE_DIR}/imgui_draw.cpp
        ${imgui_SOURCE_DIR}/imgui_tables.cpp
        ${imgui_SOURCE_DIR}/imgui_widgets.cpp
        ${imgui_SOURCE_DIR}/backends/imgui_impl_sdl3.cpp
        ${imgui_SOURCE_DIR}/backends/imgui_impl_vulkan.cpp
        ${imguizmo_SOURCE_DIR}/src/ImGuizmo.cpp)
    target_include_directories(ae_imgui SYSTEM PUBLIC
        ${imgui_SOURCE_DIR}
        ${imgui_SOURCE_DIR}/backends
        ${imguizmo_SOURCE_DIR}/src)
    # The Vulkan backend must not use static prototypes: we load everything via volk.
    target_compile_definitions(ae_imgui PUBLIC IMGUI_IMPL_VULKAN_NO_PROTOTYPES)
    target_link_libraries(ae_imgui PUBLIC SDL3::SDL3-static volk::volk_headers)
endif()

# --- Tracy: frame profiler (optional) ---------------------------------------
# Only fetched with -DAE_PROFILING=ON. Connect the Tracy profiler GUI of the
# same version to a running program to see where each frame's time goes.
if(AE_PROFILING)
    set(TRACY_ENABLE ON CACHE BOOL "" FORCE)
    # Only collect data while a profiler is connected, so a profiling build
    # can run for hours without its memory growing.
    set(TRACY_ON_DEMAND ON CACHE BOOL "" FORCE)
    FetchContent_Declare(tracy
        GIT_REPOSITORY https://github.com/wolfpld/tracy.git
        GIT_TAG        v0.15.1
        GIT_SHALLOW    TRUE
        SYSTEM)
    FetchContent_MakeAvailable(tracy)
endif()

# --- doctest: unit tests (only when tests are built) -------------------------
if(AE_BUILD_TESTS)
    set(DOCTEST_WITH_TESTS OFF CACHE BOOL "" FORCE)
    set(DOCTEST_NO_INSTALL ON CACHE BOOL "" FORCE)
    FetchContent_Declare(doctest
        GIT_REPOSITORY https://github.com/doctest/doctest.git
        GIT_TAG        v2.5.3
        GIT_SHALLOW    TRUE
        SYSTEM)
    FetchContent_MakeAvailable(doctest)
endif()

# --- Shader compiler ---------------------------------------------------------
# Prefer glslc / glslangValidator from an installed Vulkan SDK. If neither is
# found, build glslangValidator from source so the build still works out of the box.
find_program(AE_GLSLC glslc HINTS $ENV{VULKAN_SDK}/bin $ENV{VULKAN_SDK}/Bin)
if(NOT AE_GLSLC)
    find_program(AE_GLSLANG glslangValidator HINTS $ENV{VULKAN_SDK}/bin $ENV{VULKAN_SDK}/Bin)
endif()

if(NOT AE_GLSLC AND NOT AE_GLSLANG)
    message(STATUS "No Vulkan SDK shader compiler found: building glslangValidator from source")
    set(ENABLE_OPT OFF CACHE BOOL "" FORCE)
    set(GLSLANG_TESTS OFF CACHE BOOL "" FORCE)
    set(GLSLANG_ENABLE_INSTALL OFF CACHE BOOL "" FORCE)
    set(ENABLE_GLSLANG_BINARIES ON CACHE BOOL "" FORCE)
    set(ENABLE_HLSL OFF CACHE BOOL "" FORCE)
    FetchContent_Declare(glslang
        GIT_REPOSITORY https://github.com/KhronosGroup/glslang.git
        GIT_TAG        ${AE_VULKAN_SDK_TAG}
        GIT_SHALLOW    TRUE
        SYSTEM)
    FetchContent_MakeAvailable(glslang)
    set(AE_GLSLANG_TARGET glslang-standalone)
endif()
