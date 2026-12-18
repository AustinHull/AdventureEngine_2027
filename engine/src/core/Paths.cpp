#include "adventure/core/Paths.h"

#include <SDL3/SDL_filesystem.h>

#include <string>

namespace ae::paths {

std::filesystem::path executableDir() {
    // SDL_GetBasePath works before SDL_Init and returns a UTF-8 path with a trailing separator.
    const char* base = SDL_GetBasePath();
    if (base == nullptr) {
        return std::filesystem::current_path();
    }
    return std::filesystem::path(reinterpret_cast<const char8_t*>(base));
}

std::filesystem::path shader(std::string_view name) {
    return executableDir() / "shaders" / (std::string(name) + ".spv");
}

}  // namespace ae::paths
