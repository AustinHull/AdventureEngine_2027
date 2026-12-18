#include "adventure/render/Mesh.h"

#include <array>

namespace ae {

MeshData makeCube(float size) {
    const float h = size * 0.5f;

    // One face per entry: normal, plus the two axes that span it. Each face gets
    // its own 4 vertices so normals and UVs stay sharp at the edges.
    struct Face {
        glm::vec3 normal;
        glm::vec3 right;
        glm::vec3 up;
    };
    constexpr std::array<Face, 6> faces{{
        {{0, 0, 1}, {1, 0, 0}, {0, 1, 0}},    // +Z
        {{0, 0, -1}, {-1, 0, 0}, {0, 1, 0}},  // -Z
        {{1, 0, 0}, {0, 0, -1}, {0, 1, 0}},   // +X
        {{-1, 0, 0}, {0, 0, 1}, {0, 1, 0}},   // -X
        {{0, 1, 0}, {1, 0, 0}, {0, 0, -1}},   // +Y
        {{0, -1, 0}, {1, 0, 0}, {0, 0, 1}},   // -Y
    }};

    MeshData mesh;
    for (const Face& f : faces) {
        const auto base = static_cast<uint32_t>(mesh.vertices.size());
        const glm::vec3 c = f.normal * h;
        mesh.vertices.push_back({c - f.right * h - f.up * h, f.normal, {0, 1}});
        mesh.vertices.push_back({c + f.right * h - f.up * h, f.normal, {1, 1}});
        mesh.vertices.push_back({c + f.right * h + f.up * h, f.normal, {1, 0}});
        mesh.vertices.push_back({c - f.right * h + f.up * h, f.normal, {0, 0}});
        mesh.indices.insert(mesh.indices.end(), {base, base + 1, base + 2, base, base + 2, base + 3});
    }
    return mesh;
}

MeshData makePlane(float size, float uvRepeat) {
    const float h = size * 0.5f;
    MeshData mesh;
    mesh.vertices = {
        {{-h, 0, h}, {0, 1, 0}, {0, uvRepeat}},
        {{h, 0, h}, {0, 1, 0}, {uvRepeat, uvRepeat}},
        {{h, 0, -h}, {0, 1, 0}, {uvRepeat, 0}},
        {{-h, 0, -h}, {0, 1, 0}, {0, 0}},
    };
    mesh.indices = {0, 1, 2, 0, 2, 3};
    return mesh;
}

GpuMesh GpuMesh::upload(VulkanContext& ctx, const MeshData& data) {
    GpuMesh mesh;
    mesh.vertexBuffer = createDeviceBuffer(ctx, data.vertices.data(), data.vertices.size() * sizeof(Vertex),
                                           VK_BUFFER_USAGE_VERTEX_BUFFER_BIT);
    mesh.indexBuffer = createDeviceBuffer(ctx, data.indices.data(), data.indices.size() * sizeof(uint32_t),
                                          VK_BUFFER_USAGE_INDEX_BUFFER_BIT);
    mesh.indexCount = static_cast<uint32_t>(data.indices.size());
    return mesh;
}

}  // namespace ae
