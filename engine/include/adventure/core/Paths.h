#pragma once

#include <filesystem>
#include <string_view>

namespace ae::paths {

// Directory containing the running executable (build/<preset>/bin during development).
std::filesystem::path executableDir();

// Compiled SPIR-V shader, e.g. shader("mesh.vert") -> bin/shaders/mesh.vert.spv
std::filesystem::path shader(std::string_view name);

}  // namespace ae::paths
