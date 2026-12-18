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

#include <cstddef>

namespace ae {
namespace {

// std140 layout: every vec3 is padded to a vec4. Must match `Scene` in mesh.vert/.frag.
struct SceneUniforms {
    glm::mat4 viewProjection;
    glm::vec4 cameraPosition;
    glm::vec4 lightDirection;
    glm::vec4 lightColor;  // rgb = color, a = ambient strength
};

// Must match `Push` in mesh.vert/.frag.
struct PushConstants {
    glm::mat4 model;
    glm::vec4 tint;
};
static_assert(sizeof(PushConstants) <= 128, "Vulkan only guarantees 128 bytes of push constants");

constexpr uint32_t kMaxMaterials = 256;

}  // namespace

MeshPass::~MeshPass() {
    destroy();
}

bool MeshPass::init(VulkanContext& ctx) {
    m_ctx = &ctx;
    VkDevice device = ctx.device;

    m_descriptors.init(device, kMaxMaterials + kFramesInFlight);
    m_sceneLayout = DescriptorLayoutBuilder()
                        .add(0, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT)
                        .build(device);
    m_materialLayout = DescriptorLayoutBuilder()
                           .add(0, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, VK_SHADER_STAGE_FRAGMENT_BIT)
                           .build(device);

    const VkDescriptorSetLayout setLayouts[] = {m_sceneLayout, m_materialLayout};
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

    m_sampler = createSampler(ctx);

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

void MeshPass::reloadShadersIfChanged() {
    if (!m_shaderWatcher.poll()) {
        return;
    }
    VkPipeline fresh = buildPipeline();
    if (fresh == VK_NULL_HANDLE) {
        log::warn("Shader reload failed; keeping the previous pipeline");
        return;
    }
    vkDeviceWaitIdle(m_ctx->device);  // the old pipeline may still be in use
    vkDestroyPipeline(m_ctx->device, m_pipeline, nullptr);
    m_pipeline = fresh;
    log::info("Reloaded mesh shaders");
}

VkDescriptorSet MeshPass::createMaterial(const Texture& texture) {
    VkDescriptorSet set = m_descriptors.allocate(m_materialLayout);
    writeCombinedImageSampler(m_ctx->device, set, 0, texture.view, m_sampler);
    return set;
}

void MeshPass::freeMaterial(VkDescriptorSet material) {
    m_descriptors.free(material);
}

void MeshPass::record(VkCommandBuffer cmd, uint32_t frameIndex, RenderTarget& target, const SceneView& view,
                      std::span<const DrawItem> items) {
    // Per-frame data. Safe to overwrite: this frame slot's fence has signaled.
    SceneUniforms uniforms{
        .viewProjection = view.projection * view.view,
        .cameraPosition = glm::vec4(view.cameraPosition, 1.0f),
        .lightDirection = glm::vec4(glm::normalize(view.lightDirection), 0.0f),
        .lightColor = glm::vec4(view.lightColor, view.ambient),
    };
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
    vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, m_layout, 0, 1, &m_sceneSets[frameIndex], 0, nullptr);

    for (const DrawItem& item : items) {
        if (item.mesh == nullptr || item.material == VK_NULL_HANDLE) {
            continue;
        }
        vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, m_layout, 1, 1, &item.material, 0, nullptr);

        PushConstants pc{.model = item.model, .tint = item.tint};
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
    vkDestroyDescriptorSetLayout(device, m_materialLayout, nullptr);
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
