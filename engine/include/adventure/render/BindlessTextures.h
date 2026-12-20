#pragma once

#include <volk.h>

#include <cstdint>
#include <vector>

namespace ae {

class VulkanContext;
class Texture;

// Every texture in one descriptor array, bound once per frame.
//
// Classic descriptor sets mean one set per material and a vkCmdBindDescriptorSets
// before each draw. Bindless instead puts all textures into a single array
// (`uniform sampler2D textures[]` in GLSL); each draw passes an index in its
// push constants. Binding changes disappear, and later the GPU can choose
// textures itself (GPU-driven rendering).
//
// The set is created with UPDATE_AFTER_BIND + PARTIALLY_BOUND, so slots can be
// filled while frames that use other slots are still in flight, and empty
// slots are legal as long as shaders don't read them.
class BindlessTextures {
public:
    static constexpr uint32_t kCapacity = 1024;
    static constexpr uint32_t kInvalid = UINT32_MAX;

    BindlessTextures() = default;
    ~BindlessTextures();
    BindlessTextures(const BindlessTextures&) = delete;
    BindlessTextures& operator=(const BindlessTextures&) = delete;

    void init(VulkanContext& ctx, VkSampler sampler);
    void destroy();

    // Writes the texture into a free slot and returns its index. `sampler`
    // overrides the default from init(), e.g. nearest filtering for pixel art.
    uint32_t add(const Texture& texture, VkSampler sampler = VK_NULL_HANDLE);
    // Frees a slot. Only call once no in-flight frame can sample it
    // (queue it on Application::deferredDeletes()).
    void remove(uint32_t index);

    VkDescriptorSetLayout layout() const { return m_layout; }
    VkDescriptorSet set() const { return m_set; }

private:
    VulkanContext* m_ctx = nullptr;
    VkSampler m_sampler = VK_NULL_HANDLE;
    VkDescriptorPool m_pool = VK_NULL_HANDLE;
    VkDescriptorSetLayout m_layout = VK_NULL_HANDLE;
    VkDescriptorSet m_set = VK_NULL_HANDLE;
    std::vector<uint32_t> m_freeSlots;
    uint32_t m_nextSlot = 0;
};

}  // namespace ae
