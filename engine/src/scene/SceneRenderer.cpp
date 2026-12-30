#include "adventure/scene/SceneRenderer.h"

#include "adventure/core/Log.h"
#include "adventure/core/Profile.h"
#include "adventure/render/RenderTarget.h"
#include "adventure/render/VulkanContext.h"

#include <glm/geometric.hpp>
#include <glm/gtc/matrix_transform.hpp>

#include <algorithm>
#include <array>

namespace ae {

namespace {

// A 1x1 quad in the XY plane that faces both ways, like a sprite.
MeshData makeTwoSidedQuad() {
    MeshData mesh;
    for (const glm::vec2 p : {glm::vec2(-0.5f, -0.5f), glm::vec2(0.5f, -0.5f), glm::vec2(0.5f, 0.5f),
                              glm::vec2(-0.5f, 0.5f)}) {
        mesh.vertices.push_back({glm::vec3(p, 0.0f), {0, 0, 1}, {p.x + 0.5f, 0.5f - p.y}});
    }
    mesh.indices = {0, 1, 2, 0, 2, 3, 2, 1, 0, 3, 2, 0};
    return mesh;
}

}  // namespace

SceneRenderer::~SceneRenderer() {
    destroy();
}

bool SceneRenderer::init(VulkanContext& ctx, const std::filesystem::path& assetsDir) {
    m_ctx = &ctx;
    m_assetsDir = assetsDir;
    if (!m_meshPass.init(ctx) || !m_sprites.init(ctx, m_meshPass.bindless())) {
        return false;
    }
    m_smoothSampler = createSampler(ctx, /*linear=*/true, /*repeat=*/false);
    m_pixelSampler = createSampler(ctx, /*linear=*/false, /*repeat=*/false);
    m_cube = GpuMesh::upload(ctx, makeCube(1.0f));
    m_plane = GpuMesh::upload(ctx, makePlane(1.0f, 1.0f));
    m_quad = GpuMesh::upload(ctx, makeTwoSidedQuad());

    constexpr std::array<uint8_t, 4> kWhite{255, 255, 255, 255};
    if (!m_white.createFromPixels(ctx, kWhite.data(), 1, 1) || !m_missing.createFallback(ctx)) {
        return false;
    }
    m_whiteIndex = m_meshPass.addTexture(m_white);
    m_missingIndex = m_meshPass.addTexture(m_missing);
    return true;
}

void SceneRenderer::destroy() {
    if (m_ctx == nullptr) {
        return;
    }
    for (auto& [key, cached] : m_textures) {
        if (cached.texture != nullptr) {
            cached.texture->destroy();
        }
    }
    m_textures.clear();
    m_white.destroy();
    m_missing.destroy();
    m_cube = {};
    m_plane = {};
    m_quad = {};
    m_sprites.destroy();
    m_meshPass.destroy();
    vkDestroySampler(m_ctx->device, m_smoothSampler, nullptr);
    vkDestroySampler(m_ctx->device, m_pixelSampler, nullptr);
    m_smoothSampler = VK_NULL_HANDLE;
    m_pixelSampler = VK_NULL_HANDLE;
    m_ctx = nullptr;
}

void SceneRenderer::reloadShadersIfChanged(DeletionQueue& deletions) {
    m_meshPass.reloadShadersIfChanged(deletions);
    m_sprites.reloadShadersIfChanged(deletions);
}

uint32_t SceneRenderer::texture(const std::string& path, Use use) {
    if (path.empty()) {
        return m_whiteIndex;
    }
    // Meshes light in linear space, so their textures load as sRGB; sprites
    // are drawn exactly as painted (see sprite.frag). One image can need both.
    const std::string key = std::to_string(static_cast<int>(use)) + path;
    if (const auto it = m_textures.find(key); it != m_textures.end()) {
        return it->second.index;
    }
    CachedTexture cached;
    cached.texture = std::make_unique<Texture>();
    const bool mesh = use == Use::Mesh;
    if (cached.texture->loadFromFile(*m_ctx, m_assetsDir / path, /*srgb=*/mesh, /*mipmaps=*/use != Use::PixelSprite)) {
        const VkSampler sampler = mesh ? VK_NULL_HANDLE : use == Use::Sprite ? m_smoothSampler : m_pixelSampler;
        cached.index = m_meshPass.bindless().add(*cached.texture, sampler);
    } else {
        // Remember the failure, so it's reported once, not every frame.
        cached.texture.reset();
        cached.index = m_missingIndex;
    }
    return m_textures.emplace(key, std::move(cached)).first->second.index;
}

glm::vec3 SceneRenderer::localHalfExtents(const Scene& scene, Entity entity) {
    const entt::registry& r = scene.registry();
    glm::vec3 half(0.0f);
    if (const auto* mesh = r.try_get<MeshRendererComponent>(entity)) {
        half = mesh->mesh == MeshShape::Cube ? glm::vec3(0.5f) : glm::vec3(0.5f, 0.0f, 0.5f);
    }
    if (const auto* sprite = r.try_get<SpriteRendererComponent>(entity)) {
        half = glm::max(half, glm::vec3(sprite->size * 0.5f, 0.0f));
    }
    return half;
}

void SceneRenderer::record(VkCommandBuffer cmd, uint32_t frameIndex, RenderTarget& target, const Scene& scene,
                           const SceneCamera& camera) {
    AE_PROFILE_FUNCTION();
    m_lights.clear();
    m_drawItems.clear();
    m_pickItems.clear();
    m_worldSprites.clear();

    const entt::registry& registry = scene.registry();
    scene.forEach([&](Entity e) {
        const auto [mesh, sprite, light] =
            registry.try_get<MeshRendererComponent, SpriteRendererComponent, LightComponent>(e);
        if (mesh == nullptr && sprite == nullptr && light == nullptr) {
            return;
        }
        const glm::mat4 world = scene.worldMatrix(e);
        const uint32_t id = scene.info(e).isStatic ? 0u : pickId(e);
        if (light != nullptr) {
            m_lights.push_back(light->toLight(world));
        }
        if (mesh != nullptr) {
            const DrawItem item{
                .mesh = mesh->mesh == MeshShape::Cube ? &m_cube : &m_plane,
                .texture = texture(mesh->texture, Use::Mesh),
                .model = world,
                .tint = mesh->tint,
                .tiling = mesh->tiling,
                .id = id,
            };
            m_drawItems.push_back(item);
            m_pickItems.push_back(item);
        }
        if (sprite != nullptr) {
            m_worldSprites.push_back(WorldSprite{
                .center = glm::vec3(world[3]),
                .right = glm::vec3(world[0]) * sprite->size.x,
                .down = glm::vec3(world[1]) * -sprite->size.y,
                .color = sprite->color,
                .texture = texture(sprite->texture, sprite->pixelArt ? Use::PixelSprite : Use::Sprite),
                .order = static_cast<float>(sprite->order),
            });
            m_pickItems.push_back(DrawItem{
                .mesh = &m_quad,
                .model = glm::scale(world, glm::vec3(sprite->size, 1.0f)),
                .id = id,
            });
        }
    });

    m_meshPass.record(cmd, frameIndex, target,
                      SceneView{
                          .view = camera.view,
                          .projection = camera.projection,
                          .cameraPosition = camera.position,
                          .lights = m_lights,
                          .ambient = scene.environment.ambient,
                          .clearColor = scene.environment.clearColor,
                      },
                      m_drawItems);

    if (!m_worldSprites.empty()) {
        // See-through images must be drawn back to front. Farthest first here;
        // the batch's stable sort then applies `order` on top.
        const auto distance = [&](const WorldSprite& s) { return -(camera.view * glm::vec4(s.center, 1.0f)).z; };
        std::stable_sort(m_worldSprites.begin(), m_worldSprites.end(),
                         [&](const WorldSprite& a, const WorldSprite& b) { return distance(a) > distance(b); });
        m_sprites.begin(camera.projection * camera.view);
        for (const WorldSprite& s : m_worldSprites) {
            m_sprites.draw(s);
        }
        m_sprites.record(cmd, frameIndex, target, nullptr, /*depthTest=*/true);
    }
}

}  // namespace ae
