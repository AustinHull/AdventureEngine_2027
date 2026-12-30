#pragma once

#include "adventure/render/Mesh.h"
#include "adventure/render/MeshPass.h"
#include "adventure/render/SpriteBatch.h"
#include "adventure/render/Texture.h"
#include "adventure/scene/Scene.h"

#include <filesystem>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

namespace ae {

class RenderTarget;
class VulkanContext;

// Draws a Scene: meshes with lights, then sprites (which meshes can hide).
// Owns the GPU side (passes, primitive meshes and a texture cache), so scenes
// themselves stay plain data. One renderer can draw any number of scenes.
class SceneRenderer {
public:
    SceneRenderer() = default;
    ~SceneRenderer();
    SceneRenderer(const SceneRenderer&) = delete;
    SceneRenderer& operator=(const SceneRenderer&) = delete;

    // `assetsDir` is what texture paths in components are relative to.
    bool init(VulkanContext& ctx, const std::filesystem::path& assetsDir);
    void destroy();

    // Leaves `target` in COLOR_ATTACHMENT_OPTIMAL. Loads textures the first
    // time they're seen.
    void record(VkCommandBuffer cmd, uint32_t frameIndex, RenderTarget& target, const Scene& scene,
                const SceneCamera& camera);
    void reloadShadersIfChanged(DeletionQueue& deletions);

    // What the last record() drew, as meshes tagged with pickId(), for
    // PickingPass. Static entities are tagged 0: they still hide what's
    // behind them, but clicking them selects nothing.
    const std::vector<DrawItem>& pickItems() const { return m_pickItems; }
    static uint32_t pickId(Entity entity) { return entt::to_integral(entity) + 1; }
    static Entity entityFromPickId(uint32_t id) { return id == 0 ? kNoEntity : static_cast<Entity>(id - 1); }

    size_t drawCalls() const { return m_drawItems.size() + (m_worldSprites.empty() ? 0 : 1); }
    size_t textureCount() const { return m_textures.size(); }

    // Half the size of what an entity draws, before its transform; zero if it
    // draws nothing. For selection boxes and framing the camera.
    static glm::vec3 localHalfExtents(const Scene& scene, Entity entity);

private:
    enum class Use { Mesh, Sprite, PixelSprite };
    uint32_t texture(const std::string& path, Use use);

    struct CachedTexture {
        std::unique_ptr<Texture> texture;  // null if loading failed
        uint32_t index = 0;
    };

    VulkanContext* m_ctx = nullptr;
    std::filesystem::path m_assetsDir;
    MeshPass m_meshPass;
    SpriteBatch m_sprites;
    VkSampler m_smoothSampler = VK_NULL_HANDLE;
    VkSampler m_pixelSampler = VK_NULL_HANDLE;
    GpuMesh m_cube;
    GpuMesh m_plane;
    GpuMesh m_quad;  // sprites, for picking
    std::unordered_map<std::string, CachedTexture> m_textures;
    Texture m_white;
    Texture m_missing;
    uint32_t m_whiteIndex = 0;
    uint32_t m_missingIndex = 0;

    std::vector<Light> m_lights;
    std::vector<DrawItem> m_drawItems;
    std::vector<DrawItem> m_pickItems;
    std::vector<WorldSprite> m_worldSprites;
};

}  // namespace ae
