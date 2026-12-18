#pragma once

#include <adventure/core/FileWatcher.h>

#include <filesystem>
#include <future>

namespace ae::editor {

// Watches the GLSL sources in shaders/ and, when one is saved, runs the
// build's `ae_shaders` target in the background (the same CMake rule a normal
// build uses). The new .spv files are then picked up by MeshPass's own
// watcher, so edit -> save -> see it takes about a second.
//
// Compiler output goes to the log, so GLSL errors appear in the Console panel.
class ShaderRebuilder {
public:
    void init();
    void poll();      // call once per frame
    void rebuildNow();

private:
    FileWatcher m_watcher;
    std::future<void> m_job;
    bool m_enabled = false;
};

}  // namespace ae::editor
