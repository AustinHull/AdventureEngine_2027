#pragma once

#include "adventure/render/Mesh.h"

#include <glm/vec3.hpp>
#include <glm/vec4.hpp>

#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

namespace ae {

// A run of triangles that share a material.
struct Submesh {
    uint32_t firstIndex = 0;
    uint32_t indexCount = 0;
    glm::vec4 color{1.0f};
    std::string texture;  // an asset path, or empty
    int embedded = -1;    // else a texture that was inside the model file: "<artifact>.<n>"
};

// An imported model: everything in the file baked into one mesh, at the size
// and position its nodes gave it. (Separate parts, skeletons and full PBR
// materials come with milestone 9.)
struct ModelData {
    MeshData mesh;
    std::vector<Submesh> submeshes;
    glm::vec3 min{0.0f};
    glm::vec3 max{0.0f};

    bool save(const std::filesystem::path& path) const;
    // Checks everything it reads: a damaged file is refused, never crashes.
    bool load(const std::filesystem::path& path, std::string& error);
};

}  // namespace ae
