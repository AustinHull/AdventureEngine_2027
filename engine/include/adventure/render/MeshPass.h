#pragma once

#include "adventure/core/FileWatcher.h"
#include "adventure/render/BindlessTextures.h"
#include "adventure/render/Buffer.h"
#include "adventure/render/DeletionQueue.h"
#include "adventure/render/Descriptors.h"
#include "adventure/render/FrameManager.h"
#include "adventure/render/Light.h"

#include <glm/mat4x4.hpp>
#include <glm/vec2.hpp>
#include <glm/vec3.hpp>
#include <glm/vec4.hpp>

#include <array>
#include <span>

namespace ae {

class VulkanContext;
class RenderTarget;
class Texture;
struct GpuMesh;

// Everything about the camera and lighting for one frame.
struct SceneView {
    glm::mat4 view{1.0f};
    glm::mat4 projection{1.0f};
    glm::vec3 cameraPosition{0.0f};
    std::span<const Light> lights;  // only the first MeshPass::kMaxLights enabled ones are used
    float ambient = 0.18f;
    glm::vec4 clearColor{0.08f, 0.09f, 0.12f, 1.0f};
};

// One object to draw.
struct DrawItem {
    const GpuMesh* mesh = nullptr;
    uint32_t texture = 0;  // bindless index from MeshPass::addTexture()
    glm::mat4 model{1.0f};
    glm::vec4 tint{1.0f};
    glm::vec2 tiling{1.0f};  // texture repeats
    uint32_t firstIndex = 0;  // to draw only part of the mesh
    uint32_t indexCount = 0;  // 0 = all of it
    uint32_t id = 0;  // for picking (PickingPass): which object this is; 0 = none
};

// Draws textured, lit meshes with depth testing into a RenderTarget.
//
// Resources the shaders see:
//   set 0, binding 0: SceneUniforms (uniform buffer, one per frame in flight)
//   set 1, binding 0: every texture, as one bindless array (BindlessTextures)
//   push constants:   model matrix, tint and texture index, per draw
class MeshPass {
public:
    // Lights per frame. They live in a fixed-size array in the uniform buffer,
    // so the shader loops over at most this many. (Clustered lighting for
    // hundreds of lights is a later milestone.) Must match MAX_LIGHTS in mesh.frag.
    static constexpr uint32_t kMaxLights = 16;

    MeshPass() = default;
    ~MeshPass();
    MeshPass(const MeshPass&) = delete;
    MeshPass& operator=(const MeshPass&) = delete;

    bool init(VulkanContext& ctx);
    void destroy();

    // Puts a texture in the bindless array; DrawItem::texture takes the index.
    uint32_t addTexture(const Texture& texture);
    // Frees the slot. Only once no in-flight frame uses it (see DeletionQueue).
    void removeTexture(uint32_t index);
    // The array itself, to share it with a SpriteBatch.
    BindlessTextures& bindless() { return m_textures; }

    // Leaves `target` color in COLOR_ATTACHMENT_OPTIMAL.
    void record(VkCommandBuffer cmd, uint32_t frameIndex, RenderTarget& target, const SceneView& view,
                std::span<const DrawItem> items);

    // Rebuilds the pipeline if mesh.vert/.frag SPIR-V changed on disk, keeping
    // the old one if the new shaders fail. The replaced pipeline is destroyed
    // through `deletions` once in-flight frames are done with it.
    void reloadShadersIfChanged(DeletionQueue& deletions);

private:
    VkPipeline buildPipeline();

    VulkanContext* m_ctx = nullptr;
    DescriptorAllocator m_descriptors;
    VkDescriptorSetLayout m_sceneLayout = VK_NULL_HANDLE;
    BindlessTextures m_textures;
    VkPipelineLayout m_layout = VK_NULL_HANDLE;
    VkPipeline m_pipeline = VK_NULL_HANDLE;
    VkSampler m_sampler = VK_NULL_HANDLE;

    std::array<GpuBuffer, kFramesInFlight> m_sceneBuffers;
    std::array<VkDescriptorSet, kFramesInFlight> m_sceneSets{};

    FileWatcher m_shaderWatcher;
    bool m_warnedTooManyLights = false;
};

}  // namespace ae
