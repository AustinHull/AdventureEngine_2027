#include "adventure/render/Descriptors.h"

#include "adventure/render/VkUtils.h"

#include <array>

namespace ae {

DescriptorLayoutBuilder& DescriptorLayoutBuilder::add(uint32_t binding, VkDescriptorType type,
                                                      VkShaderStageFlags stages) {
    m_bindings.push_back({
        .binding = binding,
        .descriptorType = type,
        .descriptorCount = 1,
        .stageFlags = stages,
    });
    return *this;
}

VkDescriptorSetLayout DescriptorLayoutBuilder::build(VkDevice device) const {
    VkDescriptorSetLayoutCreateInfo info{
        .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO,
        .bindingCount = static_cast<uint32_t>(m_bindings.size()),
        .pBindings = m_bindings.data(),
    };
    VkDescriptorSetLayout layout = VK_NULL_HANDLE;
    AE_VK_CHECK(vkCreateDescriptorSetLayout(device, &info, nullptr, &layout));
    return layout;
}

void DescriptorAllocator::init(VkDevice device, uint32_t maxSets) {
    m_device = device;
    const std::array<VkDescriptorPoolSize, 2> sizes{{
        {VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, maxSets},
        {VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, maxSets},
    }};
    VkDescriptorPoolCreateInfo info{
        .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO,
        .flags = VK_DESCRIPTOR_POOL_CREATE_FREE_DESCRIPTOR_SET_BIT,
        .maxSets = maxSets,
        .poolSizeCount = static_cast<uint32_t>(sizes.size()),
        .pPoolSizes = sizes.data(),
    };
    AE_VK_CHECK(vkCreateDescriptorPool(device, &info, nullptr, &m_pool));
}

void DescriptorAllocator::destroy() {
    if (m_pool != VK_NULL_HANDLE) {
        vkDestroyDescriptorPool(m_device, m_pool, nullptr);  // frees every set from it
        m_pool = VK_NULL_HANDLE;
    }
}

VkDescriptorSet DescriptorAllocator::allocate(VkDescriptorSetLayout layout) {
    VkDescriptorSetAllocateInfo info{
        .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO,
        .descriptorPool = m_pool,
        .descriptorSetCount = 1,
        .pSetLayouts = &layout,
    };
    VkDescriptorSet set = VK_NULL_HANDLE;
    AE_VK_CHECK(vkAllocateDescriptorSets(m_device, &info, &set));
    return set;
}

void DescriptorAllocator::free(VkDescriptorSet set) {
    if (set != VK_NULL_HANDLE) {
        vkFreeDescriptorSets(m_device, m_pool, 1, &set);
    }
}

void writeUniformBuffer(VkDevice device, VkDescriptorSet set, uint32_t binding, VkBuffer buffer, VkDeviceSize size) {
    VkDescriptorBufferInfo info{.buffer = buffer, .offset = 0, .range = size};
    VkWriteDescriptorSet write{
        .sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET,
        .dstSet = set,
        .dstBinding = binding,
        .descriptorCount = 1,
        .descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER,
        .pBufferInfo = &info,
    };
    vkUpdateDescriptorSets(device, 1, &write, 0, nullptr);
}

void writeCombinedImageSampler(VkDevice device, VkDescriptorSet set, uint32_t binding, VkImageView view,
                               VkSampler sampler) {
    VkDescriptorImageInfo info{
        .sampler = sampler,
        .imageView = view,
        .imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
    };
    VkWriteDescriptorSet write{
        .sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET,
        .dstSet = set,
        .dstBinding = binding,
        .descriptorCount = 1,
        .descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
        .pImageInfo = &info,
    };
    vkUpdateDescriptorSets(device, 1, &write, 0, nullptr);
}

}  // namespace ae
