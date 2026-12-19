#pragma once

#include "adventure/render/Mesh.h"
#include "adventure/render/MeshPass.h"
#include "adventure/render/Texture.h"
#include "adventure/scene/FlyCamera.h"

#include <glm/vec3.hpp>
#include <glm/vec4.hpp>

#include <filesystem>
#include <memory>
#include <string>
#include <vector>

namespace ae {

class VulkanContext;

enum class PrimitiveMesh { Cube, Plane };

struct SceneObject {
    std::string name;
    PrimitiveMesh mesh = PrimitiveMesh::Cube;
    int texture = 0;  // index into DemoScene::textures(); 0 is the fallback
    glm::vec3 position{0.0f};
    glm::vec3 rotation{0.0f};  // Euler angles in degrees (X, Y, Z)
    float scale = 1.0f;        // uniform for now (see mesh.vert)
    glm::vec4 tint{1.0f};
    float spinSpeed = 0.0f;  // degrees/second around Y, applied by update()

    glm::mat4 transform() const;
};

// A small hand-built scene: a textured ground plane and a few spinning crates.
// Both the runtime and the editor render it. It stands in for the ECS and
// scene files (milestone 6): objects are plain structs, so the editor can copy
// them to snapshot play mode.
class DemoScene {
public:
    struct SceneTexture {
        std::filesystem::path path;  // empty for the fallback
        std::unique_ptr<Texture> texture;
        uint32_t bindlessIndex = 0;  // slot in MeshPass's texture array
    };

    bool init(VulkanContext& ctx, MeshPass& pass, const std::filesystem::path& projectDir);
    void destroy();

    // Advances gameplay (spinning) by dt seconds.
    void update(float dt);

    // Loads (or reuses) a texture. Returns its index, or -1 on failure.
    int loadTexture(const std::filesystem::path& path);

    SceneView view(float aspect) const;
    void buildDrawList(std::vector<DrawItem>& out) const;

    std::vector<SceneObject> objects;
    FlyCamera camera;
    glm::vec3 lightDirection{-0.45f, -1.0f, -0.35f};  // direction the light travels
    // A directional light (a "sun") has no position: it lights everything
    // from lightDirection. This is only where the editor draws its icon, so
    // the light can be found and its direction seen. Rendering ignores it.
    glm::vec3 lightIconPosition{2.5f, 3.0f, 1.0f};
    glm::vec3 lightColor{1.0f, 0.96f, 0.9f};
    float ambient = 0.18f;
    glm::vec4 clearColor{0.08f, 0.09f, 0.12f, 1.0f};

    const std::vector<SceneTexture>& textures() const { return m_textures; }

private:
    VulkanContext* m_ctx = nullptr;
    MeshPass* m_pass = nullptr;
    GpuMesh m_cube;
    GpuMesh m_plane;
    std::vector<SceneTexture> m_textures;
};

}  // namespace ae
