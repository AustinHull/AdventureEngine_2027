#include "adventure/render/BindlessTextures.h"

#include "adventure/core/Log.h"
#include "adventure/render/Descriptors.h"
#include "adventure/render/Texture.h"
#include "adventure/render/VkUtils.h"
#include "adventure/render/VulkanContext.h"

namespace ae {

BindlessTextures::~BindlessTextures() {
    destroy();
}

void BindlessTextures::init(VulkanContext& ctx, VkSampler sampler) {
    m_ctx = &ctx;
    m_sampler = sampler;
    VkDevice device = ctx.device;

    const VkDescriptorBindingFlags bindingFlags =
        VK_DESCRIPTOR_BINDING_PARTIALLY_BOUND_BIT | VK_DESCRIPTOR_BINDING_UPDATE_AFTER_BIND_BIT;
    VkDescriptorSetLayoutBindingFlagsCreateInfo flagsInfo{
        .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_BINDING_FLAGS_CREATE_INFO,
        .bindingCount = 1,
        .pBindingFlags = &bindingFlags,
    };
    VkDescriptorSetLayoutBinding binding{
        .binding = 0,
        .descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
        .descriptorCount = kCapacity,
        .stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT,
    };
    VkDescriptorSetLayoutCreateInfo layoutInfo{
        .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO,
        .pNext = &flagsInfo,
        .flags = VK_DESCRIPTOR_SET_LAYOUT_CREATE_UPDATE_AFTER_BIND_POOL_BIT,
        .bindingCount = 1,
        .pBindings = &binding,
    };
    AE_VK_CHECK(vkCreateDescriptorSetLayout(device, &layoutInfo, nullptr, &m_layout));

    VkDescriptorPoolSize size{VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, kCapacity};
    VkDescriptorPoolCreateInfo poolInfo{
        .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO,
        .flags = VK_DESCRIPTOR_POOL_CREATE_UPDATE_AFTER_BIND_BIT,
        .maxSets = 1,
        .poolSizeCount = 1,
        .pPoolSizes = &size,
    };
    AE_VK_CHECK(vkCreateDescriptorPool(device, &poolInfo, nullptr, &m_pool));

    VkDescriptorSetAllocateInfo allocInfo{
        .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO,
        .descriptorPool = m_pool,
        .descriptorSetCount = 1,
        .pSetLayouts = &m_layout,
    };
    AE_VK_CHECK(vkAllocateDescriptorSets(device, &allocInfo, &m_set));
}

uint32_t BindlessTextures::add(const Texture& texture, VkSampler sampler) {
    uint32_t slot = kInvalid;
    if (!m_freeSlots.empty()) {
        slot = m_freeSlots.back();
        m_freeSlots.pop_back();
    } else if (m_nextSlot < kCapacity) {
        slot = m_nextSlot++;
    } else {
        log::error("Bindless texture array is full ({} textures)", kCapacity);
        return kInvalid;
    }

    VkDescriptorImageInfo info{
        .sampler = sampler != VK_NULL_HANDLE ? sampler : m_sampler,
        .imageView = texture.view,
        .imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
    };
    VkWriteDescriptorSet write{
        .sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET,
        .dstSet = m_set,
        .dstBinding = 0,
        .dstArrayElement = slot,
        .descriptorCount = 1,
        .descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
        .pImageInfo = &info,
    };
    vkUpdateDescriptorSets(m_ctx->device, 1, &write, 0, nullptr);
    return slot;
}

void BindlessTextures::remove(uint32_t index) {
    if (index != kInvalid) {
        m_freeSlots.push_back(index);
    }
}

void BindlessTextures::destroy() {
    if (m_ctx == nullptr) {
        return;
    }
    vkDestroyDescriptorPool(m_ctx->device, m_pool, nullptr);
    vkDestroyDescriptorSetLayout(m_ctx->device, m_layout, nullptr);
    m_pool = VK_NULL_HANDLE;
    m_layout = VK_NULL_HANDLE;
    m_set = VK_NULL_HANDLE;
    m_freeSlots.clear();
    m_nextSlot = 0;
    m_ctx = nullptr;
}

}  // namespace ae
