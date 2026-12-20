# Builds msdf-atlas-gen, the tool that turns a font file into an MSDF atlas
# (a texture of glyphs plus their metrics). Only needed to re-bake fonts; the
# engine itself just loads the baked files. tools/bake_font.py drives this.
#
#   cmake -S tools/font-baker -B build/font-baker -G Ninja -DCMAKE_BUILD_TYPE=Release
#   cmake --build build/font-baker
cmake_minimum_required(VERSION 3.25)
project(ae_font_baker LANGUAGES C CXX)

include(FetchContent)

# FreeType reads the font file. OVERRIDE_FIND_PACKAGE makes msdfgen's
# find_package(Freetype) use this copy instead of looking for a system one.
set(FT_DISABLE_ZLIB ON CACHE BOOL "" FORCE)
set(FT_DISABLE_BZIP2 ON CACHE BOOL "" FORCE)
set(FT_DISABLE_PNG ON CACHE BOOL "" FORCE)
set(FT_DISABLE_HARFBUZZ ON CACHE BOOL "" FORCE)
set(FT_DISABLE_BROTLI ON CACHE BOOL "" FORCE)
FetchContent_Declare(Freetype
    GIT_REPOSITORY https://github.com/freetype/freetype.git
    GIT_TAG        VER-2-15-0
    GIT_SHALLOW    TRUE
    OVERRIDE_FIND_PACKAGE)

# msdf-atlas-gen (with msdfgen as a submodule). No vcpkg, Skia, SVG or Artery
# Font support: plain TTF/OTF in, BMP/TIFF plus JSON/CSV metrics out.
set(MSDF_ATLAS_USE_VCPKG OFF CACHE BOOL "" FORCE)
set(MSDF_ATLAS_USE_SKIA OFF CACHE BOOL "" FORCE)
set(MSDF_ATLAS_NO_ARTERY_FONT ON CACHE BOOL "" FORCE)
set(MSDF_ATLAS_BUILD_STANDALONE ON CACHE BOOL "" FORCE)
set(MSDFGEN_USE_VCPKG OFF CACHE BOOL "" FORCE)
set(MSDFGEN_USE_SKIA OFF CACHE BOOL "" FORCE)
set(MSDFGEN_DISABLE_SVG ON CACHE BOOL "" FORCE)
# No libpng either: the atlas is written as BMP and bake_font.py converts it.
set(MSDFGEN_DISABLE_PNG ON CACHE BOOL "" FORCE)
FetchContent_Declare(msdf_atlas_gen
    GIT_REPOSITORY https://github.com/Chlumsky/msdf-atlas-gen.git
    GIT_TAG        v1.4
    GIT_SHALLOW    TRUE)

FetchContent_MakeAvailable(Freetype)
# FreeType's own build names its target `freetype`; msdfgen links the name
# CMake's FindFreetype module uses.
if(NOT TARGET Freetype::Freetype)
    add_library(Freetype::Freetype ALIAS freetype)
endif()
FetchContent_MakeAvailable(msdf_atlas_gen)
