#include "adventure/render/PickingPass.h"

#include "adventure/core/Paths.h"
#include "adventure/render/Mesh.h"
#include "adventure/render/MeshPass.h"
#include "adventure/render/PipelineBuilder.h"
#include "adventure/render/RenderTarget.h"
#include "adventure/render/VkUtils.h"
#include "adventure/render/VulkanContext.h"

#include <cstddef>

namespace ae {

namespace {

constexpr VkFormat kIdFormat = VK_FORMAT_R32_UINT;

// Must match `Push` in shaders/pick.vert and pick.frag.
struct PickPush {
    glm::mat4 modelViewProjection;
    uint32_t id;
};

}  // namespace

PickingPass::~PickingPass() {
    destroy();
}

bool PickingPass::init(VulkanContext& ctx) {
    m_ctx = &ctx;
    VmaAllocationCreateInfo allocInfo{};
    allocInfo.usage = VMA_MEMORY_USAGE_AUTO_PREFER_DEVICE;

    VkImageCreateInfo imageInfo{
        .sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO,
        .imageType = VK_IMAGE_TYPE_2D,
        .format = kIdFormat,
        .extent = {1, 1, 1},
        .mipLevels = 1,
        .arrayLayers = 1,
        .samples = VK_SAMPLE_COUNT_1_BIT,
        .tiling = VK_IMAGE_TILING_OPTIMAL,
        .usage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT,
        .initialLayout = VK_IMAGE_LAYOUT_UNDEFINED,
    };
    AE_VK_CHECK(vmaCreateImage(ctx.allocator, &imageInfo, &allocInfo, &m_idImage, &m_idAllocation, nullptr));
    VkImageViewCreateInfo viewInfo{
        .sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO,
        .image = m_idImage,
        .viewType = VK_IMAGE_VIEW_TYPE_2D,
        .format = kIdFormat,
        .subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1},
    };
    AE_VK_CHECK(vkCreateImageView(ctx.device, &viewInfo, nullptr, &m_idView));

    imageInfo.format = RenderTarget::kDepthFormat;
    imageInfo.usage = VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT;
    AE_VK_CHECK(vmaCreateImage(ctx.allocator, &imageInfo, &allocInfo, &m_depthImage, &m_depthAllocation, nullptr));
    viewInfo.image = m_depthImage;
    viewInfo.format = RenderTarget::kDepthFormat;
    viewInfo.subresourceRange.aspectMask = VK_IMAGE_ASPECT_DEPTH_BIT;
    AE_VK_CHECK(vkCreateImageView(ctx.device, &viewInfo, nullptr, &m_depthView));

    for (GpuBuffer& buffer : m_readback) {
        if (!buffer.create(ctx, sizeof(uint32_t), VK_BUFFER_USAGE_TRANSFER_DST_BIT, MemoryUsage::GpuToCpu)) {
            return false;
        }
    }

    VkPushConstantRange push{
        .stageFlags = VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT,
        .offset = 0,
        .size = sizeof(PickPush),
    };
    VkPipelineLayoutCreateInfo layoutInfo{
        .sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO,
        .pushConstantRangeCount = 1,
        .pPushConstantRanges = &push,
    };
    AE_VK_CHECK(vkCreatePipelineLayout(ctx.device, &layoutInfo, nullptr, &m_layout));

    VkShaderModule vert = vk::loadShaderModule(ctx.device, paths::shader("pick.vert"));
    VkShaderModule frag = vk::loadShaderModule(ctx.device, paths::shader("pick.frag"));
    if (vert != VK_NULL_HANDLE && frag != VK_NULL_HANDLE) {
        // Same vertex layout, culling and depth test as MeshPass, so exactly
        // what's visible on screen is what gets picked.
        m_pipeline = PipelineBuilder()
                         .shaders(vert, frag)
                         .vertexInput({{0, sizeof(Vertex), VK_VERTEX_INPUT_RATE_VERTEX}},
                                      {{0, 0, VK_FORMAT_R32G32B32_SFLOAT, offsetof(Vertex, position)}})
                         .cullBackFaces()
                         .depthTest(true)
                         .colorFormat(kIdFormat)
                         .depthFormat(RenderTarget::kDepthFormat)
                         .layout(m_layout)
                         .build(ctx.device);
    }
    vkDestroyShaderModule(ctx.device, vert, nullptr);
    vkDestroyShaderModule(ctx.device, frag, nullptr);
    return m_pipeline != VK_NULL_HANDLE;
}

void PickingPass::record(VkCommandBuffer cmd, uint32_t frameIndex, VkExtent2D extent, const glm::mat4& viewProjection,
                         std::span<const DrawItem> items, glm::ivec2 pixel) {
    vk::transitionImage(cmd, m_idImage, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
    vk::transitionImage(cmd, m_depthImage, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_DEPTH_ATTACHMENT_OPTIMAL);

    VkRenderingAttachmentInfo color{
        .sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO,
        .imageView = m_idView,
        .imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
        .loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR,
        .storeOp = VK_ATTACHMENT_STORE_OP_STORE,
    };
    color.clearValue.color.uint32[0] = 0;  // 0 = nothing here
    VkRenderingAttachmentInfo depth{
        .sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO,
        .imageView = m_depthView,
        .imageLayout = VK_IMAGE_LAYOUT_DEPTH_ATTACHMENT_OPTIMAL,
        .loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR,
        .storeOp = VK_ATTACHMENT_STORE_OP_DONT_CARE,
    };
    depth.clearValue.depthStencil = {1.0f, 0};
    VkRenderingInfo renderInfo{
        .sType = VK_STRUCTURE_TYPE_RENDERING_INFO,
        .renderArea = {{0, 0}, {1, 1}},
        .layerCount = 1,
        .colorAttachmentCount = 1,
        .pColorAttachments = &color,
        .pDepthAttachment = &depth,
    };
    vkCmdBeginRendering(cmd, &renderInfo);

    // The trick: a full-size viewport, moved so the clicked pixel sits at
    // (0, 0), the only pixel the 1x1 image has. Everything else is clipped.
    VkViewport vp{
        .x = -static_cast<float>(pixel.x),
        .y = -static_cast<float>(pixel.y),
        .width = static_cast<float>(extent.width),
        .height = static_cast<float>(extent.height),
        .minDepth = 0.0f,
        .maxDepth = 1.0f,
    };
    VkRect2D scissor{{0, 0}, {1, 1}};
    vkCmdSetViewport(cmd, 0, 1, &vp);
    vkCmdSetScissor(cmd, 0, 1, &scissor);
    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, m_pipeline);

    for (const DrawItem& item : items) {
        // Items with ID 0 (static scenery) are drawn too: they pick nothing,
        // but still hide what's behind them, like on screen.
        if (item.mesh == nullptr) {
            continue;
        }
        PickPush pc{viewProjection * item.model, item.id};
        vkCmdPushConstants(cmd, m_layout, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(pc), &pc);
        const VkDeviceSize offset = 0;
        vkCmdBindVertexBuffers(cmd, 0, 1, &item.mesh->vertexBuffer.buffer, &offset);
        vkCmdBindIndexBuffer(cmd, item.mesh->indexBuffer.buffer, 0, VK_INDEX_TYPE_UINT32);
        vkCmdDrawIndexed(cmd, item.indexCount != 0 ? item.indexCount : item.mesh->indexCount, 1, item.firstIndex, 0, 0);
    }
    vkCmdEndRendering(cmd);

    // Copy the one texel to a CPU-readable buffer, and make the write
    // visible to the host once the frame's fence signals.
    vk::transitionImage(cmd, m_idImage, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);
    VkBufferImageCopy region{
        .imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1},
        .imageExtent = {1, 1, 1},
    };
    vkCmdCopyImageToBuffer(cmd, m_idImage, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, m_readback[frameIndex].buffer, 1,
                           &region);
    VkBufferMemoryBarrier2 toHost{
        .sType = VK_STRUCTURE_TYPE_BUFFER_MEMORY_BARRIER_2,
        .srcStageMask = VK_PIPELINE_STAGE_2_COPY_BIT,
        .srcAccessMask = VK_ACCESS_2_TRANSFER_WRITE_BIT,
        .dstStageMask = VK_PIPELINE_STAGE_2_HOST_BIT,
        .dstAccessMask = VK_ACCESS_2_HOST_READ_BIT,
        .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
        .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
        .buffer = m_readback[frameIndex].buffer,
        .offset = 0,
        .size = VK_WHOLE_SIZE,
    };
    VkDependencyInfo dep{
        .sType = VK_STRUCTURE_TYPE_DEPENDENCY_INFO,
        .bufferMemoryBarrierCount = 1,
        .pBufferMemoryBarriers = &toHost,
    };
    vkCmdPipelineBarrier2(cmd, &dep);
}

uint32_t PickingPass::result(uint32_t frameIndex) {
    uint32_t id = 0;
    m_readback[frameIndex].read(&id, sizeof(id));
    return id;
}

void PickingPass::destroy() {
    if (m_ctx == nullptr) {
        return;
    }
    VkDevice device = m_ctx->device;
    vkDestroyPipeline(device, m_pipeline, nullptr);
    vkDestroyPipelineLayout(device, m_layout, nullptr);
    vkDestroyImageView(device, m_idView, nullptr);
    vmaDestroyImage(m_ctx->allocator, m_idImage, m_idAllocation);
    vkDestroyImageView(device, m_depthView, nullptr);
    vmaDestroyImage(m_ctx->allocator, m_depthImage, m_depthAllocation);
    for (GpuBuffer& buffer : m_readback) {
        buffer.destroy();
    }
    m_ctx = nullptr;
}

}  // namespace ae
