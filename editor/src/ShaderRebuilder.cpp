#include "ShaderRebuilder.h"

#include <adventure/core/Log.h>

#include <array>
#include <cstdio>
#include <sstream>
#include <string>
#include <system_error>

#ifdef _WIN32
#define AE_POPEN _popen
#define AE_PCLOSE _pclose
#else
#define AE_POPEN popen
#define AE_PCLOSE pclose
#endif

namespace ae::editor {
namespace {

std::string quote(const std::string& s) {
    return "\"" + s + "\"";
}

// Runs a command, logging its combined output line by line. Returns its exit status.
int runAndLog(const std::string& command) {
#ifdef _WIN32
    // cmd.exe strips one pair of outer quotes, so wrap the whole line once more.
    const std::string line = "\"" + command + " 2>&1\"";
#else
    const std::string line = command + " 2>&1";
#endif
    FILE* pipe = AE_POPEN(line.c_str(), "r");
    if (pipe == nullptr) {
        log::error("Could not run: {}", command);
        return -1;
    }
    std::array<char, 512> buffer{};
    std::string output;
    while (std::fgets(buffer.data(), static_cast<int>(buffer.size()), pipe) != nullptr) {
        output += buffer.data();
    }
    const int status = AE_PCLOSE(pipe);

    // Only surface the interesting lines: compiler messages, not build-system chatter.
    std::istringstream lines(output);
    for (std::string l; std::getline(lines, l);) {
        const bool interesting = l.find("error") != std::string::npos || l.find("ERROR") != std::string::npos ||
                                 l.find("warning") != std::string::npos || l.find("WARNING") != std::string::npos;
        if (interesting) {
            log::warn("[shaders] {}", l);
        }
    }
    return status;
}

}  // namespace

void ShaderRebuilder::init() {
#if defined(AE_SHADER_SOURCE_DIR) && defined(AE_CMAKE_COMMAND) && defined(AE_BINARY_DIR)
    std::error_code ec;
    for (const auto& entry : std::filesystem::directory_iterator(AE_SHADER_SOURCE_DIR, ec)) {
        const auto ext = entry.path().extension();
        if (ext == ".vert" || ext == ".frag" || ext == ".comp" || ext == ".glsl") {
            m_watcher.watch(entry.path());
        }
    }
    m_enabled = !ec;
    if (m_enabled) {
        log::info("Shader hot-reload on: edit any file in shaders/ and save");
    }
#endif
}

void ShaderRebuilder::poll() {
    if (!m_enabled) {
        return;
    }
    if (m_watcher.poll()) {
        rebuildNow();
    }
}

void ShaderRebuilder::rebuildNow() {
#if defined(AE_CMAKE_COMMAND) && defined(AE_BINARY_DIR)
    if (m_job.valid() && m_job.wait_for(std::chrono::seconds(0)) != std::future_status::ready) {
        return;  // a rebuild is already running; the watcher will catch later saves
    }
    const std::string command = quote(AE_CMAKE_COMMAND) + " --build " + quote(AE_BINARY_DIR) +
                                " --target ae_shaders --config " + AE_BUILD_CONFIG;
    log::info("Recompiling shaders...");
    m_job = std::async(std::launch::async, [command] {
        if (runAndLog(command) == 0) {
            log::info("Shaders compiled");
        } else {
            log::error("Shader compilation failed (see messages above); keeping the previous shaders");
        }
    });
#endif
}

}  // namespace ae::editor
