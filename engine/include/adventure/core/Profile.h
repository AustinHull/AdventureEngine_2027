#pragma once

// CPU profiling with Tracy (https://github.com/wolfpld/tracy).
//
// Configure with -DAE_PROFILING=ON, run the program, and connect the Tracy
// profiler GUI (same version as cmake/Dependencies.cmake pins) to see a
// timeline of every marked scope, frame by frame. Without AE_PROFILING these
// macros compile to nothing, so they cost nothing in normal builds.
//
//   void MeshPass::record(...) {
//       AE_PROFILE_FUNCTION();            // a zone named after the function
//       { AE_PROFILE_SCOPE("Upload"); ... }  // a named zone for a block
//   }
//
// The Application marks each frame with AE_PROFILE_FRAME().

#ifdef TRACY_ENABLE
#include <tracy/Tracy.hpp>
#define AE_PROFILE_FUNCTION() ZoneScoped
#define AE_PROFILE_SCOPE(name) ZoneScopedN(name)
#define AE_PROFILE_FRAME() FrameMark
#define AE_PROFILE_THREAD_NAME(name) tracy::SetThreadName(name)
#else
#define AE_PROFILE_FUNCTION()
#define AE_PROFILE_SCOPE(name)
#define AE_PROFILE_FRAME()
#define AE_PROFILE_THREAD_NAME(name)
#endif
