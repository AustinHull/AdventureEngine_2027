#include "adventure/render/SpriteBatch.h"

#include "adventure/core/Log.h"
#include "adventure/core/Paths.h"
#include "adventure/core/Profile.h"
#include "adventure/render/BindlessTextures.h"
#include "adventure/render/DeletionQueue.h"
#include "adventure/render/PipelineBuilder.h"
#include "adventure/render/RenderTarget.h"
#include "adventure/render/VkUtils.h"
#include "adventure/render/VulkanContext.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <numeric>

namespace ae {

// ---------------------------------------------------------------------------
// SpriteList
// ---------------------------------------------------------------------------

void SpriteList::begin(const glm::mat4& viewProjection) {
    m_groups.push_back({viewProjection, static_cast<uint32_t>(m_instances.size()), 0});
}

void SpriteList::draw(const Sprite& sprite) {
    const float c = std::cos(sprite.rotation);
    const float s = std::sin(sprite.rotation);
    if (m_groups.empty()) {
        begin(glm::mat4(1.0f));  // no camera given: draw in clip space
    }
    m_instances.push_back(SpriteInstance{
        .center = glm::vec3(sprite.position, 0.0f),
        .msdfRange = sprite.msdfRange,
        .right = glm::vec3(c, s, 0.0f) * sprite.size.x,
        .texture = sprite.texture,
        .down = glm::vec3(-s, c, 0.0f) * sprite.size.y,  // 2D has y down
        .pad = 0,
        .uv = sprite.uv,
        .color = sprite.color,
    });
    m_orders.push_back(sprite.order);
    ++m_groups.back().count;
}

void SpriteList::draw(const WorldSprite& sprite) {
    if (m_groups.empty()) {
        begin(glm::mat4(1.0f));
    }
    m_instances.push_back(SpriteInstance{
        .center = sprite.center,
        .msdfRange = 0.0f,
        .right = sprite.right,
        .texture = sprite.texture,
        .down = sprite.down,
        .pad = 0,
        .uv = sprite.uv,
        .color = sprite.color,
    });
    m_orders.push_back(sprite.order);
    ++m_groups.back().count;
}

void SpriteList::finish() {
    std::vector<uint32_t> index;
    std::vector<SpriteInstance> sorted;
    std::vector<float> sortedOrders;
    for (const Group& group : m_groups) {
        const auto begin = m_orders.begin() + group.first;
        if (group.count < 2 || std::is_sorted(begin, begin + group.count)) {
            continue;  // already in order: nothing to do (common when every sprite uses order 0)
        }
        // Sort this group's sprites by order. stable_sort keeps equal orders
        // in the order they were drawn, so "draw later = on top" still holds.
        index.resize(group.count);
        std::iota(index.begin(), index.end(), group.first);
        std::stable_sort(index.begin(), index.end(), [&](uint32_t a, uint32_t b) { return m_orders[a] < m_orders[b]; });
        sorted.clear();
        sortedOrders.clear();
        for (uint32_t i : index) {
            sorted.push_back(m_instances[i]);
            sortedOrders.push_back(m_orders[i]);
        }
        std::copy(sorted.begin(), sorted.end(), m_instances.begin() + group.first);
        std::copy(sortedOrders.begin(), sortedOrders.end(), m_orders.begin() + group.first);
    }
}

void SpriteList::clear() {
    m_groups.clear();
    m_instances.clear();
    m_orders.clear();
}

// ---------------------------------------------------------------------------
// SpriteBatch
// ---------------------------------------------------------------------------

namespace {

struct PushConstants {
    glm::mat4 viewProjection;
};

}  // namespace

SpriteBatch::~SpriteBatch() {
    destroy();
}

bool SpriteBatch::init(VulkanContext& ctx, BindlessTextures& textures) {
    m_ctx = &ctx;
    m_textures = &textures;

    const VkDescriptorSetLayout setLayout = textures.layout();
    VkPushConstantRange push{
        .stageFlags = VK_SHADER_STAGE_VERTEX_BIT,
        .offset = 0,
        .size = sizeof(PushConstants),
    };
    VkPipelineLayoutCreateInfo layoutInfo{
        .sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO,
        .setLayoutCount = 1,
        .pSetLayouts = &setLayout,
        .pushConstantRangeCount = 1,
        .pPushConstantRanges = &push,
    };
    AE_VK_CHECK(vkCreatePipelineLayout(ctx.device, &layoutInfo, nullptr, &m_layout));

    // One instance buffer per frame in flight: the CPU fills frame N+1's while
    // the GPU may still be drawing frame N.
    for (GpuBuffer& buffer : m_instanceBuffers) {
        if (!buffer.create(ctx, sizeof(SpriteInstance) * kMaxSprites, VK_BUFFER_USAGE_VERTEX_BUFFER_BIT,
                           MemoryUsage::CpuToGpu)) {
            return false;
        }
    }

    m_pipeline = buildPipeline(false);
    m_depthPipeline = buildPipeline(true);
    m_shaderWatcher.watch(paths::shader("sprite.vert"));
    m_shaderWatcher.watch(paths::shader("sprite.frag"));
    return m_pipeline != VK_NULL_HANDLE && m_depthPipeline != VK_NULL_HANDLE;
}

VkPipeline SpriteBatch::buildPipeline(bool depthTest) {
    VkDevice device = m_ctx->device;
    VkShaderModule vert = vk::loadShaderModule(device, paths::shader("sprite.vert"));
    VkShaderModule frag = vk::loadShaderModule(device, paths::shader("sprite.frag"));

    VkPipeline pipeline = VK_NULL_HANDLE;
    if (vert != VK_NULL_HANDLE && frag != VK_NULL_HANDLE) {
        // A single binding that advances once per *instance*, not per vertex:
        // all 6 vertices of a quad read the same SpriteInstance.
        PipelineBuilder builder;
        builder.shaders(vert, frag)
            .vertexInput({{0, sizeof(SpriteInstance), VK_VERTEX_INPUT_RATE_INSTANCE}},
                         {
                             {0, 0, VK_FORMAT_R32G32B32A32_SFLOAT, offsetof(SpriteInstance, center)},
                             {1, 0, VK_FORMAT_R32G32B32_SFLOAT, offsetof(SpriteInstance, right)},
                             {2, 0, VK_FORMAT_R32G32B32_SFLOAT, offsetof(SpriteInstance, down)},
                             {3, 0, VK_FORMAT_R32G32B32A32_SFLOAT, offsetof(SpriteInstance, uv)},
                             {4, 0, VK_FORMAT_R32G32B32A32_SFLOAT, offsetof(SpriteInstance, color)},
                             {5, 0, VK_FORMAT_R32_UINT, offsetof(SpriteInstance, texture)},
                         })
            .alphaBlend()
            .colorFormat(RenderTarget::kFormat)
            .layout(m_layout);
        if (depthTest) {
            // Test but don't write: a sprite's see-through parts must not
            // hide other sprites behind them.
            builder.depthTest(false).depthFormat(RenderTarget::kDepthFormat);
        }
        pipeline = builder.build(device);
    }
    vkDestroyShaderModule(device, vert, nullptr);
    vkDestroyShaderModule(device, frag, nullptr);
    return pipeline;
}

void SpriteBatch::reloadShadersIfChanged(DeletionQueue& deletions) {
    if (!m_shaderWatcher.poll()) {
        return;
    }
    VkPipeline fresh = buildPipeline(false);
    VkPipeline freshDepth = buildPipeline(true);
    if (fresh == VK_NULL_HANDLE || freshDepth == VK_NULL_HANDLE) {
        log::warn("Sprite shader reload failed; keeping the previous pipeline");
        vkDestroyPipeline(m_ctx->device, fresh, nullptr);
        vkDestroyPipeline(m_ctx->device, freshDepth, nullptr);
        return;
    }
    deletions.push([device = m_ctx->device, old = m_pipeline, oldDepth = m_depthPipeline] {
        vkDestroyPipeline(device, old, nullptr);
        vkDestroyPipeline(device, oldDepth, nullptr);
    });
    m_pipeline = fresh;
    m_depthPipeline = freshDepth;
    log::info("Reloaded sprite shaders");
}

void SpriteBatch::record(VkCommandBuffer cmd, uint32_t frameIndex, RenderTarget& target, const glm::vec4* clearColor,
                         bool depthTest) {
    AE_PROFILE_FUNCTION();
    m_list.finish();
    const auto& instances = m_list.instances();
    const uint32_t total = static_cast<uint32_t>(std::min<size_t>(instances.size(), kMaxSprites));
    if (instances.size() > kMaxSprites && !m_warnedFull) {
        log::warn("SpriteBatch: {} sprites in one frame; only the first {} are drawn", instances.size(), kMaxSprites);
        m_warnedFull = true;
    }
    // Safe to overwrite: this frame slot's fence has signaled.
    if (total > 0) {
        m_instanceBuffers[frameIndex].write(instances.data(), total * sizeof(SpriteInstance));
    }

    target.transition(cmd, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
    if (clearColor == nullptr || depthTest) {
        // We blend over (and depth-test against) an earlier pass: wait for
        // its writes. The layouts already match, so no transition does it.
        VkMemoryBarrier2 barrier{
            .sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER_2,
            .srcStageMask =
                VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT | VK_PIPELINE_STAGE_2_LATE_FRAGMENT_TESTS_BIT,
            .srcAccessMask =
                VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT | VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT,
            .dstStageMask = VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT |
                            VK_PIPELINE_STAGE_2_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_2_LATE_FRAGMENT_TESTS_BIT,
            .dstAccessMask = VK_ACCESS_2_COLOR_ATTACHMENT_READ_BIT | VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT |
                             VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_READ_BIT |
                             VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT,
        };
        VkDependencyInfo dep{
            .sType = VK_STRUCTURE_TYPE_DEPENDENCY_INFO,
            .memoryBarrierCount = 1,
            .pMemoryBarriers = &barrier,
        };
        vkCmdPipelineBarrier2(cmd, &dep);
    }
    VkRenderingAttachmentInfo depth{
        .sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO,
        .imageView = target.depthView,
        .imageLayout = VK_IMAGE_LAYOUT_DEPTH_ATTACHMENT_OPTIMAL,
        .loadOp = VK_ATTACHMENT_LOAD_OP_LOAD,
        .storeOp = VK_ATTACHMENT_STORE_OP_DONT_CARE,
    };
    VkRenderingAttachmentInfo color{
        .sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO,
        .imageView = target.view,
        .imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
        .loadOp = clearColor != nullptr ? VK_ATTACHMENT_LOAD_OP_CLEAR : VK_ATTACHMENT_LOAD_OP_LOAD,
        .storeOp = VK_ATTACHMENT_STORE_OP_STORE,
    };
    if (clearColor != nullptr) {
        color.clearValue.color = {{clearColor->r, clearColor->g, clearColor->b, clearColor->a}};
    }
    VkRenderingInfo renderInfo{
        .sType = VK_STRUCTURE_TYPE_RENDERING_INFO,
        .renderArea = {{0, 0}, target.extent},
        .layerCount = 1,
        .colorAttachmentCount = 1,
        .pColorAttachments = &color,
        .pDepthAttachment = depthTest ? &depth : nullptr,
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

    m_lastDraws = 0;
    if (total > 0) {
        vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, depthTest ? m_depthPipeline : m_pipeline);
        const VkDescriptorSet set = m_textures->set();
        vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, m_layout, 0, 1, &set, 0, nullptr);
        const VkDeviceSize offset = 0;
        vkCmdBindVertexBuffers(cmd, 0, 1, &m_instanceBuffers[frameIndex].buffer, &offset);

        for (const SpriteList::Group& group : m_list.groups()) {
            if (group.count == 0 || group.first >= total) {
                continue;
            }
            const uint32_t count = std::min(group.count, total - group.first);
            PushConstants pc{group.viewProjection};
            vkCmdPushConstants(cmd, m_layout, VK_SHADER_STAGE_VERTEX_BIT, 0, sizeof(pc), &pc);
            // 6 vertices (two triangles) per quad, `count` quads, starting at
            // this group's first instance.
            vkCmdDraw(cmd, 6, count, 0, group.first);
            ++m_lastDraws;
        }
    }
    vkCmdEndRendering(cmd);

    m_lastSprites = total;
    m_list.clear();
}

void SpriteBatch::destroy() {
    if (m_ctx == nullptr) {
        return;
    }
    vkDestroyPipeline(m_ctx->device, m_pipeline, nullptr);
    vkDestroyPipeline(m_ctx->device, m_depthPipeline, nullptr);
    vkDestroyPipelineLayout(m_ctx->device, m_layout, nullptr);
    for (GpuBuffer& buffer : m_instanceBuffers) {
        buffer.destroy();
    }
    m_pipeline = VK_NULL_HANDLE;
    m_depthPipeline = VK_NULL_HANDLE;
    m_layout = VK_NULL_HANDLE;
    m_ctx = nullptr;
}

}  // namespace ae
