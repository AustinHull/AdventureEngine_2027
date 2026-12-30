#pragma once

#include "adventure/assets/AssetDatabase.h"
#include "adventure/assets/Model.h"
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

    // `assets` provides the textures and models components refer to.
    bool init(VulkanContext& ctx, AssetDatabase& assets);
    void destroy();

    // Leaves `target` in COLOR_ATTACHMENT_OPTIMAL. Loads textures and models
    // the first time they're seen; until they're imported, textures are white
    // and models aren't drawn.
    void record(VkCommandBuffer cmd, uint32_t frameIndex, RenderTarget& target, const Scene& scene,
                const SceneCamera& camera);
    // Call once per frame, before record(): reloads shaders and assets that
    // have changed. What they replace is destroyed through `deletions`.
    void update(DeletionQueue& deletions);

    // What the last record() drew, as meshes tagged with pickId(), for
    // PickingPass. Static entities are tagged 0: they still hide what's
    // behind them, but clicking them selects nothing.
    const std::vector<DrawItem>& pickItems() const { return m_pickItems; }
    static uint32_t pickId(Entity entity) { return entt::to_integral(entity) + 1; }
    static Entity entityFromPickId(uint32_t id) { return id == 0 ? kNoEntity : static_cast<Entity>(id - 1); }

    size_t drawCalls() const { return m_drawItems.size() + (m_worldSprites.empty() ? 0 : 1); }
    size_t textureCount() const { return m_textures.size(); }
    size_t modelCount() const { return m_models.size(); }

    // The box around what an entity draws, before its transform. Both corners
    // are zero if it draws nothing. For selection boxes and framing.
    struct Box {
        glm::vec3 min{0.0f};
        glm::vec3 max{0.0f};
        bool empty() const { return min == max; }
    };
    Box localBounds(const Scene& scene, Entity entity) const;

private:
    enum class Use { Mesh, Sprite, PixelSprite };
    struct CachedTexture {
        std::unique_ptr<Texture> texture;  // null if loading failed
        uint32_t index = 0;
        uint64_t asset = 0;
        int version = 0;  // the Asset::version it was loaded from
        std::filesystem::path file;
    };
    struct CachedModel {
        ModelData data;  // without its vertices and indices, once uploaded
        GpuMesh mesh;
        int version = 0;
        std::filesystem::path artifact;
    };
    uint32_t texture(const AssetRef& ref, Use use);
    uint32_t loadTexture(const std::string& key, uint64_t asset, int version, const std::filesystem::path& file, Use use);
    const CachedModel* model(const AssetRef& ref);
    uint32_t submeshTexture(const AssetRef& ref, const CachedModel& model, const Submesh& submesh);

    VulkanContext* m_ctx = nullptr;
    AssetDatabase* m_assets = nullptr;
    MeshPass m_meshPass;
    SpriteBatch m_sprites;
    VkSampler m_smoothSampler = VK_NULL_HANDLE;
    VkSampler m_pixelSampler = VK_NULL_HANDLE;
    GpuMesh m_cube;
    GpuMesh m_plane;
    GpuMesh m_quad;  // sprites, for picking
    std::unordered_map<std::string, CachedTexture> m_textures;
    std::unordered_map<uint64_t, CachedModel> m_models;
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
