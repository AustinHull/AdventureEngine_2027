# Basis Universal: the texture encoder and transcoder, plus the zstd it bundles.
# Built from our own list because its CMake file only makes a command-line tool.
#
# Always optimized, even in debug builds: encoding is all number crunching and
# would be some 20 times slower. (In its own folder so these flags stay here.)
if(MSVC)
    set(CMAKE_C_FLAGS_DEBUG "/Zi /O2")
    set(CMAKE_CXX_FLAGS_DEBUG "/Zi /O2")
else()
    set(CMAKE_C_FLAGS_DEBUG "-O2")
    set(CMAKE_CXX_FLAGS_DEBUG "-O2")
endif()

set(B ${basisu_SOURCE_DIR})
add_library(ae_basisu STATIC
    ${B}/encoder/basisu_backend.cpp
    ${B}/encoder/basisu_basis_file.cpp
    ${B}/encoder/basisu_bc7enc.cpp
    ${B}/encoder/basisu_comp.cpp
    ${B}/encoder/basisu_enc.cpp
    ${B}/encoder/basisu_etc.cpp
    ${B}/encoder/basisu_frontend.cpp
    ${B}/encoder/basisu_gpu_texture.cpp
    ${B}/encoder/basisu_kernels_sse.cpp
    ${B}/encoder/basisu_opencl.cpp
    ${B}/encoder/basisu_pvrtc1_4.cpp
    ${B}/encoder/basisu_resample_filters.cpp
    ${B}/encoder/basisu_resampler.cpp
    ${B}/encoder/basisu_ssim.cpp
    ${B}/encoder/basisu_uastc_enc.cpp
    ${B}/encoder/jpgd.cpp
    ${B}/encoder/pvpngreader.cpp
    ${B}/transcoder/basisu_transcoder.cpp
    ${B}/zstd/zstd.c)
target_include_directories(ae_basisu SYSTEM PUBLIC ${B})
target_compile_definitions(ae_basisu PUBLIC BASISU_SUPPORT_SSE=0 BASISD_SUPPORT_KTX2_ZSTD=1)
find_package(Threads REQUIRED)
target_link_libraries(ae_basisu PUBLIC Threads::Threads)
if(MSVC)
    target_compile_options(ae_basisu PRIVATE /w)
else()
    # The library needs -fno-strict-aliasing to be correct (see its docs).
    target_compile_options(ae_basisu PRIVATE -w -fno-strict-aliasing)
endif()
