#include "adventure/scene/DemoScene.h"

#include "adventure/core/Log.h"
#include "adventure/core/Profile.h"

#include <glm/gtc/matrix_transform.hpp>

#include <algorithm>
#include <cmath>
#include <system_error>

namespace ae {

glm::mat4 SceneObject::transform() const {
    glm::mat4 m = glm::translate(glm::mat4(1.0f), position);
    m = glm::rotate(m, glm::radians(rotation.y), glm::vec3(0, 1, 0));
    m = glm::rotate(m, glm::radians(rotation.x), glm::vec3(1, 0, 0));
    m = glm::rotate(m, glm::radians(rotation.z), glm::vec3(0, 0, 1));
    return glm::scale(m, glm::vec3(scale));
}

glm::vec3 SceneObject::localHalfExtents() const {
    return mesh == PrimitiveMesh::Cube ? glm::vec3(0.5f) : glm::vec3(DemoScene::kGroundSize * 0.5f, 0.0f,
                                                                     DemoScene::kGroundSize * 0.5f);
}

glm::vec3 SceneObject::eulerFromRotation(const glm::mat3& m) {
    // transform() builds R = Ry(y) * Rx(x) * Rz(z). Multiplying that out, the
    // entries we need are (row, column; GLM stores m[column][row]):
    //   r12 = -sin x
    //   r02 =  sin y cos x,   r22 = cos y cos x   -> y = atan2(r02, r22)
    //   r10 =  cos x sin z,   r11 = cos x cos z   -> z = atan2(r10, r11)
    // When cos x is 0 (x = +-90 degrees, "gimbal lock") y and z turn about the
    // same axis, so z is set to 0 and y takes the whole turn.
    const float sx = std::clamp(-m[2][1], -1.0f, 1.0f);
    const float x = std::asin(sx);
    float y = 0.0f;
    float z = 0.0f;
    if (std::abs(sx) < 0.9999f) {
        y = std::atan2(m[2][0], m[2][2]);
        z = std::atan2(m[0][1], m[1][1]);
    } else {
        y = std::atan2(-m[0][2], m[0][0]);
    }
    return glm::degrees(glm::vec3(x, y, z));
}

bool DemoScene::init(VulkanContext& ctx, MeshPass& pass, const std::filesystem::path& projectDir) {
    AE_PROFILE_FUNCTION();
    m_ctx = &ctx;
    m_pass = &pass;

    m_cube = GpuMesh::upload(ctx, makeCube(1.0f));
    m_plane = GpuMesh::upload(ctx, makePlane(kGroundSize, kGroundSize * 0.5f));

    // Texture 0 is always the fallback, so a bad index still draws something visible.
    auto fallback = std::make_unique<Texture>();
    fallback->createFallback(ctx);
    const uint32_t fallbackIndex = pass.addTexture(*fallback);
    m_textures.push_back({{}, std::move(fallback), fallbackIndex});

    const std::filesystem::path textures = projectDir / "assets" / "textures";
    int grid = loadTexture(textures / "grid.png");
    int crate = loadTexture(textures / "crate.png");
    // The small crate uses a block-compressed KTX2 copy (tools/png_to_ktx2.py),
    // falling back to the PNG on GPUs without BC support.
    int crateKtx = loadTexture(textures / "crate_bc1.ktx2");
    if (grid < 0) grid = 0;
    if (crate < 0) crate = 0;
    if (crateKtx < 0) crateKtx = crate;

    objects = {
        {"Ground", PrimitiveMesh::Plane, grid, {0, 0, 0}, {0, 0, 0}, 1.0f, {1, 1, 1, 1}, 0.0f, /*isStatic=*/true},
        {"Crate", PrimitiveMesh::Cube, crate, {0, 0.75f, 0}, {0, 20, 0}, 1.5f, {1, 1, 1, 1}, 25.0f},
        {"Crate (small)", PrimitiveMesh::Cube, crateKtx, {-2.5f, 0.5f, 1.0f}, {0, -15, 0}, 1.0f, {1, 1, 1, 1}, -40.0f},
        {"Crate (tinted)", PrimitiveMesh::Cube, crate, {2.6f, 0.6f, -0.8f}, {0, 35, 0}, 1.2f, {0.7f, 0.85f, 1.0f, 1}, 60.0f},
    };

    // One light of each type, so all three are visible in the demo.
    Light sun = Light::make(LightType::Directional, {-0.5f, 3.6f, -1.5f});
    sun.intensity = 0.8f;
    Light bulb = Light::make(LightType::Point, {-2.4f, 1.8f, 2.2f});
    Light spot = Light::make(LightType::Spot, {2.6f, 4.0f, -0.8f});
    lights = {sun, bulb, spot};
    return true;
}

int DemoScene::loadTexture(const std::filesystem::path& path) {
    std::error_code ec;
    const auto canonical = std::filesystem::weakly_canonical(path, ec);
    for (size_t i = 0; i < m_textures.size(); ++i) {
        if (!m_textures[i].path.empty() && m_textures[i].path == canonical) {
            return static_cast<int>(i);
        }
    }

    auto texture = std::make_unique<Texture>();
    if (!texture->loadFromFile(*m_ctx, canonical)) {
        return -1;
    }
    const uint32_t index = m_pass->addTexture(*texture);
    m_textures.push_back({canonical, std::move(texture), index});
    return static_cast<int>(m_textures.size() - 1);
}

void DemoScene::update(float dt) {
    for (SceneObject& obj : objects) {
        obj.rotation.y = std::fmod(obj.rotation.y + obj.spinSpeed * dt, 360.0f);
    }
}

SceneView DemoScene::view(float aspect) const {
    return SceneView{
        .view = camera.view(),
        .projection = camera.projection(aspect),
        .cameraPosition = camera.position,
        .lights = lights,
        .ambient = ambient,
        .clearColor = clearColor,
    };
}

void DemoScene::buildDrawList(std::vector<DrawItem>& out) const {
    out.clear();
    for (size_t i = 0; i < objects.size(); ++i) {
        const SceneObject& obj = objects[i];
        const int index = (obj.texture >= 0 && obj.texture < static_cast<int>(m_textures.size())) ? obj.texture : 0;
        out.push_back({
            .mesh = obj.mesh == PrimitiveMesh::Cube ? &m_cube : &m_plane,
            .texture = m_textures[static_cast<size_t>(index)].bindlessIndex,
            .model = obj.transform(),
            .tint = obj.tint,
            // Object index + 1. 0 means "nothing here": static objects get it
            // too, so clicking them picks nothing, like empty space.
            .id = obj.isStatic ? 0u : static_cast<uint32_t>(i) + 1,
        });
    }
}

void DemoScene::destroy() {
    if (m_pass != nullptr) {
        for (SceneTexture& t : m_textures) {
            m_pass->removeTexture(t.bindlessIndex);
        }
    }
    m_textures.clear();
    m_cube = {};
    m_plane = {};
    objects.clear();
    m_pass = nullptr;
    m_ctx = nullptr;
}

}  // namespace ae
