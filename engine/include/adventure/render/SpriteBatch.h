#pragma once

#include "adventure/core/FileWatcher.h"
#include "adventure/render/Buffer.h"
#include "adventure/render/FrameManager.h"

#include <glm/mat4x4.hpp>
#include <glm/vec2.hpp>
#include <glm/vec3.hpp>
#include <glm/vec4.hpp>

#include <array>
#include <cstdint>
#include <vector>

namespace ae {

class BindlessTextures;
class DeletionQueue;
class RenderTarget;
class VulkanContext;

// One textured quad.
struct Sprite {
    glm::vec2 position{0.0f};        // center, in world units
    glm::vec2 size{1.0f};            // world units; negative flips the image
    float rotation = 0.0f;           // radians, clockwise on screen (y is down)
    glm::vec4 uv{0.0f, 0.0f, 1.0f, 1.0f};  // u0, v0 (top-left), u1, v1 (bottom-right)
    glm::vec4 color{1.0f};           // multiplies the texture; alpha fades it
    uint32_t texture = 0;            // bindless index (BindlessTextures::add)
    float order = 0.0f;              // draw order within a group: lower draws first, underneath
    // Text: the texture is an MSDF font atlas (see Font). msdfRange is the
    // atlas's distance range in pixels; 0 means an ordinary image.
    float msdfRange = 0.0f;
};

// A textured quad anywhere in 3D: `right` and `down` are its full width and
// height as vectors, so any rotation, scale or skew works.
struct WorldSprite {
    glm::vec3 center{0.0f};
    glm::vec3 right{1.0f, 0.0f, 0.0f};
    glm::vec3 down{0.0f, -1.0f, 0.0f};
    glm::vec4 uv{0.0f, 0.0f, 1.0f, 1.0f};
    glm::vec4 color{1.0f};
    uint32_t texture = 0;
    float order = 0.0f;
};

// The GPU's copy of one sprite: what the vertex shader reads per instance.
// Must match the inputs of shaders/sprite.vert.
struct SpriteInstance {
    glm::vec3 center;
    float msdfRange;
    glm::vec3 right;
    uint32_t texture;
    glm::vec3 down;
    uint32_t pad;
    glm::vec4 uv;
    glm::vec4 color;
};
static_assert(sizeof(SpriteInstance) == 80);

// The CPU half of the batcher: collects sprites into groups, each drawn with
// its own camera, and sorts each group by `order`. No Vulkan here, so it can
// be unit-tested on its own.
class SpriteList {
public:
    struct Group {
        glm::mat4 viewProjection{1.0f};
        uint32_t first = 0;  // index of its first instance
        uint32_t count = 0;
    };

    // Starts a group: sprites drawn after this use `viewProjection`.
    // A typical frame has two: the world camera, then a screen camera for UI.
    void begin(const glm::mat4& viewProjection);
    void draw(const Sprite& sprite);
    void draw(const WorldSprite& sprite);
    // Sorts each group by order (stable, so equal orders keep draw order) and
    // returns the instances ready to upload.
    void finish();
    void clear();

    const std::vector<SpriteInstance>& instances() const { return m_instances; }
    const std::vector<Group>& groups() const { return m_groups; }
    size_t size() const { return m_instances.size(); }

private:
    std::vector<Group> m_groups;
    std::vector<SpriteInstance> m_instances;
    std::vector<float> m_orders;  // parallel to m_instances, for sorting
};

// Draws thousands of sprites with one draw call per group.
//
// Every sprite becomes one instance of a 6-vertex quad. The vertex shader
// builds the corners from gl_VertexIndex, so there is no vertex buffer, just
// a per-frame instance buffer of SpriteInstance. Textures come from the
// bindless array, picked per instance, so sprites with different textures
// still share a draw. Blending is on, nothing writes depth.
//
// Usage each frame:
//   batch.begin(camera.viewProjection());
//   batch.draw(sprite); ...
//   batch.begin(Camera2D::screen(size).viewProjection());  // HUD on top
//   batch.draw(...);
//   batch.record(cmd, frameIndex, target, &clearColor);
class SpriteBatch {
public:
    static constexpr uint32_t kMaxSprites = 65536;  // per frame; more are dropped with a warning

    SpriteBatch() = default;
    ~SpriteBatch();
    SpriteBatch(const SpriteBatch&) = delete;
    SpriteBatch& operator=(const SpriteBatch&) = delete;

    bool init(VulkanContext& ctx, BindlessTextures& textures);
    void destroy();

    void begin(const glm::mat4& viewProjection) { m_list.begin(viewProjection); }
    void draw(const Sprite& sprite) { m_list.draw(sprite); }
    void draw(const WorldSprite& sprite) { m_list.draw(sprite); }

    // Uploads and draws everything since the last record() into `target`,
    // then empties the batch. Clears the target first if `clearColor` is set,
    // otherwise draws over what's there. Leaves it in COLOR_ATTACHMENT_OPTIMAL.
    // With `depthTest`, sprites are hidden behind what a MeshPass has already
    // drawn into the target this frame.
    void record(VkCommandBuffer cmd, uint32_t frameIndex, RenderTarget& target, const glm::vec4* clearColor,
                bool depthTest = false);

    // Rebuilds the pipeline if sprite.vert/.frag changed on disk.
    void reloadShadersIfChanged(DeletionQueue& deletions);

    // What the last record() drew.
    uint32_t lastSpriteCount() const { return m_lastSprites; }
    uint32_t lastDrawCalls() const { return m_lastDraws; }

private:
    VkPipeline buildPipeline(bool depthTest);

    VulkanContext* m_ctx = nullptr;
    BindlessTextures* m_textures = nullptr;
    VkPipelineLayout m_layout = VK_NULL_HANDLE;
    VkPipeline m_pipeline = VK_NULL_HANDLE;
    VkPipeline m_depthPipeline = VK_NULL_HANDLE;  // the same, testing against the target's depth
    std::array<GpuBuffer, kFramesInFlight> m_instanceBuffers;
    SpriteList m_list;
    FileWatcher m_shaderWatcher;
    uint32_t m_lastSprites = 0;
    uint32_t m_lastDraws = 0;
    bool m_warnedFull = false;
};

}  // namespace ae
