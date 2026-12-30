#include "adventure/scene/SceneRenderer.h"

#include "adventure/core/Log.h"
#include "adventure/core/Profile.h"
#include "adventure/render/Ktx2.h"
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

bool SceneRenderer::init(VulkanContext& ctx, AssetDatabase& assets) {
    m_ctx = &ctx;
    m_assets = &assets;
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
    m_models.clear();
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

void SceneRenderer::update(DeletionQueue& deletions) {
    m_meshPass.reloadShadersIfChanged(deletions);
    m_sprites.reloadShadersIfChanged(deletions);

    // Drop what came from an older import. It's loaded again when it's next
    // drawn, in this same frame.
    for (auto it = m_textures.begin(); it != m_textures.end();) {
        CachedTexture& cached = it->second;
        const Asset* asset = m_assets->find(cached.asset);
        if (asset != nullptr && asset->version == cached.version) {
            ++it;
            continue;
        }
        if (cached.texture != nullptr) {
            std::shared_ptr<Texture> old = std::move(cached.texture);
            deletions.push([this, old, index = cached.index] {
                m_meshPass.removeTexture(index);
                old->destroy();
            });
        }
        it = m_textures.erase(it);
    }
    for (auto it = m_models.begin(); it != m_models.end();) {
        const Asset* asset = m_assets->find(it->first);
        if (asset != nullptr && asset->version == it->second.version) {
            ++it;
            continue;
        }
        deletions.push([old = std::make_shared<GpuMesh>(std::move(it->second.mesh))] { *old = {}; });
        it = m_models.erase(it);
    }
}

uint32_t SceneRenderer::texture(const AssetRef& ref, Use use) {
    if (ref.empty()) {
        return m_whiteIndex;
    }
    const Asset* known = m_assets->find(ref);
    if (known == nullptr || known->type != AssetType::Texture) {
        return m_missingIndex;
    }
    const Asset* asset = m_assets->request(known->id);
    if (asset == nullptr) {
        return known->state == Asset::State::Failed ? m_missingIndex : m_whiteIndex;
    }
    return loadTexture(std::to_string(asset->id) + "/" + std::to_string(static_cast<int>(use)), asset->id,
                       asset->version, asset->artifact, use);
}

uint32_t SceneRenderer::loadTexture(const std::string& key, uint64_t asset, int version,
                                    const std::filesystem::path& file, Use use) {
    if (const auto it = m_textures.find(key); it != m_textures.end()) {
        return it->second.index;
    }
    CachedTexture cached;
    cached.asset = asset;
    cached.version = version;
    cached.file = file;
    cached.index = m_missingIndex;
    ktx2::Image image;
    std::string error;
    if (!ktx2::load(file, image, error, m_ctx->supportsBC)) {
        log::error("Could not load texture {}: {}", file.filename().string(), error);
    } else {
        // Meshes light in linear space, so they read textures as sRGB; sprites
        // are drawn exactly as painted (see sprite.frag). Same data either way.
        const bool mesh = use == Use::Mesh;
        image.format = ktx2::withSrgb(image.format, mesh);
        cached.texture = std::make_unique<Texture>();
        if (cached.texture->createFromKtx2(*m_ctx, image)) {
            const VkSampler sampler = mesh ? VK_NULL_HANDLE : use == Use::Sprite ? m_smoothSampler : m_pixelSampler;
            cached.index = m_meshPass.bindless().add(*cached.texture, sampler);
        } else {
            cached.texture.reset();
        }
    }
    // A failure is remembered too, so it's reported once, not every frame.
    return m_textures.emplace(key, std::move(cached)).first->second.index;
}

const SceneRenderer::CachedModel* SceneRenderer::model(const AssetRef& ref) {
    const Asset* known = m_assets->find(ref);
    const Asset* asset = known != nullptr && known->type == AssetType::Model ? m_assets->request(known->id) : nullptr;
    if (asset == nullptr) {
        return nullptr;
    }
    if (const auto it = m_models.find(asset->id); it != m_models.end()) {
        return it->second.mesh.indexCount > 0 ? &it->second : nullptr;
    }
    CachedModel& cached = m_models[asset->id];
    cached.version = asset->version;
    cached.artifact = asset->artifact;
    std::string error;
    if (!cached.data.load(asset->artifact, error)) {
        log::error("Could not load model {}: {}", asset->path, error);
        return nullptr;
    }
    cached.mesh = GpuMesh::upload(*m_ctx, cached.data.mesh);
    cached.data.mesh = {};  // it's on the GPU now
    return &cached;
}

uint32_t SceneRenderer::submeshTexture(const AssetRef& ref, const CachedModel& model, const Submesh& submesh) {
    if (!submesh.texture.empty()) {
        return texture(AssetRef(submesh.texture), Use::Mesh);
    }
    if (submesh.embedded < 0) {
        return m_whiteIndex;
    }
    const uint64_t id = m_assets->find(ref)->id;
    auto file = model.artifact;
    file += "." + std::to_string(submesh.embedded);
    return loadTexture(std::to_string(id) + "/in/" + std::to_string(submesh.embedded), id, model.version, file, Use::Mesh);
}

SceneRenderer::Box SceneRenderer::localBounds(const Scene& scene, Entity entity) const {
    const entt::registry& r = scene.registry();
    Box box;
    if (const auto* mesh = r.try_get<MeshRendererComponent>(entity)) {
        if (mesh->mesh == MeshShape::Model) {
            const Asset* asset = m_assets->find(mesh->model);
            const auto it = asset != nullptr ? m_models.find(asset->id) : m_models.end();
            if (it != m_models.end()) {
                box = {it->second.data.min, it->second.data.max};
            }
        } else {
            const glm::vec3 half = mesh->mesh == MeshShape::Cube ? glm::vec3(0.5f) : glm::vec3(0.5f, 0.0f, 0.5f);
            box = {-half, half};
        }
    }
    if (const auto* sprite = r.try_get<SpriteRendererComponent>(entity)) {
        const glm::vec3 half(sprite->size * 0.5f, 0.0f);
        box = {glm::min(box.min, -half), glm::max(box.max, half)};
    }
    return box;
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
            DrawItem item{
                .mesh = mesh->mesh == MeshShape::Cube ? &m_cube : &m_plane,
                .model = world,
                .tint = mesh->tint,
                .tiling = mesh->tiling,
                .id = id,
            };
            if (mesh->mesh != MeshShape::Model) {
                item.texture = texture(mesh->texture, Use::Mesh);
                m_drawItems.push_back(item);
                m_pickItems.push_back(item);
            } else if (const CachedModel* m = model(mesh->model); m != nullptr) {
                item.mesh = &m->mesh;
                m_pickItems.push_back(item);  // all of it at once
                for (const Submesh& part : m->data.submeshes) {
                    item.firstIndex = part.firstIndex;
                    item.indexCount = part.indexCount;
                    item.tint = mesh->tint * part.color;
                    item.texture = mesh->texture.empty() ? submeshTexture(mesh->model, *m, part)
                                                         : texture(mesh->texture, Use::Mesh);
                    m_drawItems.push_back(item);
                }
            }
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
