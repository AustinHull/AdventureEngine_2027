#pragma once

#include "adventure/render/Mesh.h"
#include "adventure/render/Light.h"
#include "adventure/render/MeshPass.h"
#include "adventure/render/Texture.h"
#include "adventure/scene/FlyCamera.h"

#include <glm/mat3x3.hpp>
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
    // Static scenery (like the ground): drawn, but the editor won't select,
    // move, rotate, scale or otherwise edit it, and clicks pass through it.
    bool isStatic = false;

    glm::mat4 transform() const;
    // Half the size of the unscaled mesh on each axis (for selection boxes
    // and framing the camera).
    glm::vec3 localHalfExtents() const;
    bool operator==(const SceneObject&) const = default;

    // The inverse of transform()'s rotation: Euler angles in degrees (X, Y, Z)
    // for a rotation matrix, in the same order (Y, then X, then Z). Used to
    // turn a gizmo's rotation back into the numbers the Inspector shows.
    static glm::vec3 eulerFromRotation(const glm::mat3& rotation);
};

// A small hand-built scene: a textured ground plane and a few spinning crates.
// Both the runtime and the editor render it. It stands in for the ECS and
// scene files (milestone 6): objects are plain structs, so the editor can copy
// them to snapshot play mode.
class DemoScene {
public:
    static constexpr float kGroundSize = 60.0f;  // the ground plane is kGroundSize x kGroundSize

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
    // Directional, point and spot lights (see render/Light.h). The renderer
    // uses the first MeshPass::kMaxLights enabled ones.
    std::vector<Light> lights;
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
