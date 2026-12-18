#pragma once

#include <volk.h>

#include <vector>

namespace ae {

// Descriptors tell shaders where their resources are: "binding 0 of set 1 is
// this texture with this sampler". They replace glBindTexture /
// glBindBufferBase, and they're grouped into sets that are bound all at once.
//
//   VkDescriptorSetLayout  the shape of a set (which bindings, of what type)
//   VkDescriptorPool       memory that sets are allocated from
//   VkDescriptorSet        one filled-in instance of a layout
//
// Milestone 2 uses classic descriptor sets. A later milestone moves textures to
// one large bindless array (descriptor indexing is already enabled).

class DescriptorLayoutBuilder {
public:
    DescriptorLayoutBuilder& add(uint32_t binding, VkDescriptorType type, VkShaderStageFlags stages);
    VkDescriptorSetLayout build(VkDevice device) const;

private:
    std::vector<VkDescriptorSetLayoutBinding> m_bindings;
};

// A single pool sized for the whole app. Sets can be freed individually.
class DescriptorAllocator {
public:
    void init(VkDevice device, uint32_t maxSets);
    void destroy();

    VkDescriptorSet allocate(VkDescriptorSetLayout layout);
    void free(VkDescriptorSet set);

private:
    VkDevice m_device = VK_NULL_HANDLE;
    VkDescriptorPool m_pool = VK_NULL_HANDLE;
};

// Points descriptor bindings at actual resources.
void writeUniformBuffer(VkDevice device, VkDescriptorSet set, uint32_t binding, VkBuffer buffer, VkDeviceSize size);
void writeCombinedImageSampler(VkDevice device, VkDescriptorSet set, uint32_t binding, VkImageView view,
                               VkSampler sampler);

}  // namespace ae
