#pragma once

#include "adventure/render/Buffer.h"

#include <glm/vec2.hpp>
#include <glm/vec3.hpp>

#include <cstdint>
#include <vector>

namespace ae {

class VulkanContext;

// The engine's standard vertex. Must match the inputs in shaders/mesh.vert and
// the attribute descriptions in Vertex::attributes().
struct Vertex {
    glm::vec3 position;
    glm::vec3 normal;
    glm::vec2 uv;
};

// CPU-side geometry. Primitive generators produce these; the glTF importer
// (milestone 7) will too.
struct MeshData {
    std::vector<Vertex> vertices;
    std::vector<uint32_t> indices;  // triangle list, counter-clockwise front faces
};

MeshData makeCube(float size = 1.0f);
// A flat XZ plane facing +Y. `uvRepeat` tiles the texture across it.
MeshData makePlane(float size = 10.0f, float uvRepeat = 10.0f);

// Geometry uploaded to GPU-only vertex and index buffers.
struct GpuMesh {
    GpuBuffer vertexBuffer;
    GpuBuffer indexBuffer;
    uint32_t indexCount = 0;

    static GpuMesh upload(VulkanContext& ctx, const MeshData& data);
};

}  // namespace ae
