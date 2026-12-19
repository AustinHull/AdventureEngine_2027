cmake_minimum_required(VERSION 3.25)

project(AdventureEngine_2027
    VERSION 0.1.0
    DESCRIPTION "Open-source 2D/3D game engine and developer kit built on Vulkan"
    LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
    set(CMAKE_BUILD_TYPE Debug CACHE STRING "Build type" FORCE)
endif()

# Every executable (and its compiled shaders) lands in build/<preset>/bin so the
# engine can find assets relative to the executable on both Windows and Linux.
set(AE_BIN_DIR ${CMAKE_BINARY_DIR}/bin)
set(CMAKE_RUNTIME_OUTPUT_DIRECTORY ${AE_BIN_DIR})
set(CMAKE_LIBRARY_OUTPUT_DIRECTORY ${AE_BIN_DIR})
foreach(cfg Debug Release RelWithDebInfo MinSizeRel)
    string(TOUPPER ${cfg} CFG)
    set(CMAKE_RUNTIME_OUTPUT_DIRECTORY_${CFG} ${AE_BIN_DIR})
    set(CMAKE_LIBRARY_OUTPUT_DIRECTORY_${CFG} ${AE_BIN_DIR})
endforeach()

option(AE_BUILD_EDITOR  "Build the AdventureEditor developer kit" ON)
option(AE_BUILD_RUNTIME "Build the AdventureRuntime game player" ON)
option(AE_WARNINGS_AS_ERRORS "Treat compiler warnings as errors" OFF)
option(AE_PROFILING "Build with the Tracy profiler client (see engine/include/adventure/core/Profile.h)" OFF)
# Tests are on by default for this repo, but off when the engine is pulled into another project.
if(PROJECT_IS_TOP_LEVEL)
    option(AE_BUILD_TESTS "Build unit tests and image-comparison tests (run with ctest)" ON)
else()
    option(AE_BUILD_TESTS "Build unit tests and image-comparison tests (run with ctest)" OFF)
endif()

list(APPEND CMAKE_MODULE_PATH ${CMAKE_CURRENT_SOURCE_DIR}/cmake)
include(CompilerWarnings)
include(Dependencies)
include(Shaders)

add_subdirectory(shaders)
add_subdirectory(engine)

if(AE_BUILD_RUNTIME)
    add_subdirectory(runtime)
endif()
if(AE_BUILD_EDITOR)
    add_subdirectory(editor)
endif()
if(AE_BUILD_TESTS)
    enable_testing()
    add_subdirectory(tests)
endif()
