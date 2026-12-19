#include "adventure/render/MeshPass.h"

#include "adventure/core/Log.h"
#include "adventure/core/Paths.h"
#include "adventure/render/Mesh.h"
#include "adventure/render/PipelineBuilder.h"
#include "adventure/render/RenderTarget.h"
#include "adventure/render/Texture.h"
#include "adventure/render/VkUtils.h"
#include "adventure/render/VulkanContext.h"

#include <glm/glm.hpp>

#include <algorithm>
#include <cmath>
#include <cstddef>

namespace ae {
namespace {

// One light as the shader sees it. std140 pads every vec3 to 16 bytes, so
// each field is a vec4 with something useful packed into .w.
// Must match `Light` in mesh.frag.
struct GpuLight {
    glm::vec4 position;   // xyz = world position, w = range
    glm::vec4 direction;  // xyz = normalized travel direction, w = type (LightType as a float)
    glm::vec4 color;      // rgb = color * intensity
    glm::vec4 cone;       // x = cos(inner angle), y = cos(outer angle); spot lights only
};

// Must match `Scene` in mesh.vert/.frag.
struct SceneUniforms {
    glm::mat4 viewProjection;
    glm::vec4 cameraPosition;
    glm::vec4 ambient;        // x = ambient strength
    glm::uvec4 lightCount;    // x = number of valid entries in `lights`
    GpuLight lights[MeshPass::kMaxLights];
};
static_assert(sizeof(GpuLight) == 64 && offsetof(SceneUniforms, lights) == 112, "must match std140 in mesh.frag");

GpuLight toGpu(const Light& light) {
    const float len = glm::length(light.direction);
    const glm::vec3 dir = len > 1e-6f ? light.direction / len : glm::vec3(0, -1, 0);
    // Keep outer >= inner so the shader's smoothstep never divides by zero.
    const float outer = glm::radians(std::clamp(light.outerConeDegrees, 1.0f, 89.0f));
    const float inner = std::min(glm::radians(std::clamp(light.innerConeDegrees, 0.0f, 89.0f)), outer - 0.001f);
    return GpuLight{
        .position = glm::vec4(light.position, std::max(light.range, 0.01f)),
        .direction = glm::vec4(dir, static_cast<float>(light.type)),
        .color = glm::vec4(light.color * std::max(light.intensity, 0.0f), 1.0f),
        .cone = glm::vec4(std::cos(inner), std::cos(outer), 0.0f, 0.0f),
    };
}

// Must match `Push` in mesh.vert/.frag.
struct PushConstants {
    glm::mat4 model;
    glm::vec4 tint;
    uint32_t textureIndex;
    uint32_t pad[3];
};
static_assert(sizeof(PushConstants) <= 128, "Vulkan only guarantees 128 bytes of push constants");

}  // namespace

MeshPass::~MeshPass() {
    destroy();
}

bool MeshPass::init(VulkanContext& ctx) {
    m_ctx = &ctx;
    VkDevice device = ctx.device;

    m_descriptors.init(device, kFramesInFlight);
    m_sceneLayout = DescriptorLayoutBuilder()
                        .add(0, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT)
                        .build(device);
    m_sampler = createSampler(ctx);
    m_textures.init(ctx, m_sampler);

    const VkDescriptorSetLayout setLayouts[] = {m_sceneLayout, m_textures.layout()};
    VkPushConstantRange push{
        .stageFlags = VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT,
        .offset = 0,
        .size = sizeof(PushConstants),
    };
    VkPipelineLayoutCreateInfo layoutInfo{
        .sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO,
        .setLayoutCount = 2,
        .pSetLayouts = setLayouts,
        .pushConstantRangeCount = 1,
        .pPushConstantRanges = &push,
    };
    AE_VK_CHECK(vkCreatePipelineLayout(device, &layoutInfo, nullptr, &m_layout));

    // One uniform buffer per frame in flight: the CPU writes frame N+1's while
    // the GPU may still be reading frame N's.
    for (uint32_t i = 0; i < kFramesInFlight; ++i) {
        m_sceneBuffers[i].create(ctx, sizeof(SceneUniforms), VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT, MemoryUsage::CpuToGpu);
        m_sceneSets[i] = m_descriptors.allocate(m_sceneLayout);
        writeUniformBuffer(device, m_sceneSets[i], 0, m_sceneBuffers[i].buffer, sizeof(SceneUniforms));
    }

    m_pipeline = buildPipeline();
    m_shaderWatcher.watch(paths::shader("mesh.vert"));
    m_shaderWatcher.watch(paths::shader("mesh.frag"));
    return m_pipeline != VK_NULL_HANDLE;
}

VkPipeline MeshPass::buildPipeline() {
    VkDevice device = m_ctx->device;
    VkShaderModule vert = vk::loadShaderModule(device, paths::shader("mesh.vert"));
    VkShaderModule frag = vk::loadShaderModule(device, paths::shader("mesh.frag"));

    VkPipeline pipeline = VK_NULL_HANDLE;
    if (vert != VK_NULL_HANDLE && frag != VK_NULL_HANDLE) {
        pipeline = PipelineBuilder()
                       .shaders(vert, frag)
                       .vertexInput({{0, sizeof(Vertex), VK_VERTEX_INPUT_RATE_VERTEX}},
                                    {
                                        {0, 0, VK_FORMAT_R32G32B32_SFLOAT, offsetof(Vertex, position)},
                                        {1, 0, VK_FORMAT_R32G32B32_SFLOAT, offsetof(Vertex, normal)},
                                        {2, 0, VK_FORMAT_R32G32_SFLOAT, offsetof(Vertex, uv)},
                                    })
                       .cullBackFaces()
                       .depthTest(true)
                       .colorFormat(RenderTarget::kFormat)
                       .depthFormat(RenderTarget::kDepthFormat)
                       .layout(m_layout)
                       .build(device);
    }
    vkDestroyShaderModule(device, vert, nullptr);
    vkDestroyShaderModule(device, frag, nullptr);
    return pipeline;
}

void MeshPass::reloadShadersIfChanged(DeletionQueue& deletions) {
    if (!m_shaderWatcher.poll()) {
        return;
    }
    VkPipeline fresh = buildPipeline();
    if (fresh == VK_NULL_HANDLE) {
        log::warn("Shader reload failed; keeping the previous pipeline");
        return;
    }
    // Frames in flight may still use the old pipeline: destroy it once they're done.
    deletions.push([device = m_ctx->device, old = m_pipeline] { vkDestroyPipeline(device, old, nullptr); });
    m_pipeline = fresh;
    log::info("Reloaded mesh shaders");
}

uint32_t MeshPass::addTexture(const Texture& texture) {
    return m_textures.add(texture);
}

void MeshPass::removeTexture(uint32_t index) {
    m_textures.remove(index);
}

void MeshPass::record(VkCommandBuffer cmd, uint32_t frameIndex, RenderTarget& target, const SceneView& view,
                      std::span<const DrawItem> items) {
    // Per-frame data. Safe to overwrite: this frame slot's fence has signaled.
    SceneUniforms uniforms{
        .viewProjection = view.projection * view.view,
        .cameraPosition = glm::vec4(view.cameraPosition, 1.0f),
        .ambient = glm::vec4(view.ambient, 0.0f, 0.0f, 0.0f),
        .lightCount = glm::uvec4(0),
        .lights = {},
    };
    uint32_t count = 0;
    for (const Light& light : view.lights) {
        if (!light.enabled) {
            continue;
        }
        if (count == kMaxLights) {
            if (!m_warnedTooManyLights) {
                log::warn("More than {} lights enabled; the rest are ignored", kMaxLights);
                m_warnedTooManyLights = true;
            }
            break;
        }
        uniforms.lights[count++] = toGpu(light);
    }
    uniforms.lightCount.x = count;
    m_sceneBuffers[frameIndex].write(&uniforms, sizeof(uniforms));

    target.transition(cmd, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
    target.prepareDepth(cmd);

    VkRenderingAttachmentInfo color{
        .sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO,
        .imageView = target.view,
        .imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
        .loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR,
        .storeOp = VK_ATTACHMENT_STORE_OP_STORE,
    };
    color.clearValue.color = {{view.clearColor.r, view.clearColor.g, view.clearColor.b, view.clearColor.a}};

    VkRenderingAttachmentInfo depth{
        .sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO,
        .imageView = target.depthView,
        .imageLayout = VK_IMAGE_LAYOUT_DEPTH_ATTACHMENT_OPTIMAL,
        .loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR,
        .storeOp = VK_ATTACHMENT_STORE_OP_DONT_CARE,  // depth isn't needed after this pass
    };
    depth.clearValue.depthStencil = {1.0f, 0};  // far plane

    VkRenderingInfo renderInfo{
        .sType = VK_STRUCTURE_TYPE_RENDERING_INFO,
        .renderArea = {{0, 0}, target.extent},
        .layerCount = 1,
        .colorAttachmentCount = 1,
        .pColorAttachments = &color,
        .pDepthAttachment = &depth,
    };
    vkCmdBeginRendering(cmd, &renderInfo);

    VkViewport vp{
        .x = 0.0f,
        .y = 0.0f,
        .width = static_cast<float>(target.extent.width),
        .height = static_cast<float>(target.extent.height),
        .minDepth = 0.0f,
        .maxDepth = 1.0f,
    };
    VkRect2D scissor{{0, 0}, target.extent};
    vkCmdSetViewport(cmd, 0, 1, &vp);
    vkCmdSetScissor(cmd, 0, 1, &scissor);

    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, m_pipeline);
    // Both sets are bound once for the whole pass: per-frame data and all textures.
    const VkDescriptorSet sets[] = {m_sceneSets[frameIndex], m_textures.set()};
    vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, m_layout, 0, 2, sets, 0, nullptr);

    for (const DrawItem& item : items) {
        if (item.mesh == nullptr || item.texture == BindlessTextures::kInvalid) {
            continue;
        }
        PushConstants pc{.model = item.model, .tint = item.tint, .textureIndex = item.texture, .pad = {}};
        vkCmdPushConstants(cmd, m_layout, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(pc),
                           &pc);

        const VkDeviceSize offset = 0;
        vkCmdBindVertexBuffers(cmd, 0, 1, &item.mesh->vertexBuffer.buffer, &offset);
        vkCmdBindIndexBuffer(cmd, item.mesh->indexBuffer.buffer, 0, VK_INDEX_TYPE_UINT32);
        vkCmdDrawIndexed(cmd, item.mesh->indexCount, 1, 0, 0, 0);
    }

    vkCmdEndRendering(cmd);
}

void MeshPass::destroy() {
    if (m_ctx == nullptr) {
        return;
    }
    VkDevice device = m_ctx->device;
    vkDestroyPipeline(device, m_pipeline, nullptr);
    vkDestroyPipelineLayout(device, m_layout, nullptr);
    vkDestroyDescriptorSetLayout(device, m_sceneLayout, nullptr);
    m_textures.destroy();
    vkDestroySampler(device, m_sampler, nullptr);
    m_descriptors.destroy();
    for (auto& buffer : m_sceneBuffers) {
        buffer.destroy();
    }
    m_pipeline = VK_NULL_HANDLE;
    m_layout = VK_NULL_HANDLE;
    m_ctx = nullptr;
}

}  // namespace ae
