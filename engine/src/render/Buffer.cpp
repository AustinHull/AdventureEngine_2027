#include "adventure/render/Buffer.h"

#include "adventure/render/VkUtils.h"
#include "adventure/render/VulkanContext.h"

#include <cstring>
#include <utility>

namespace ae {

GpuBuffer::~GpuBuffer() {
    destroy();
}

GpuBuffer::GpuBuffer(GpuBuffer&& other) noexcept {
    *this = std::move(other);
}

GpuBuffer& GpuBuffer::operator=(GpuBuffer&& other) noexcept {
    if (this != &other) {
        destroy();
        buffer = std::exchange(other.buffer, VK_NULL_HANDLE);
        size = std::exchange(other.size, 0);
        mapped = std::exchange(other.mapped, nullptr);
        m_allocator = std::exchange(other.m_allocator, VK_NULL_HANDLE);
        m_allocation = std::exchange(other.m_allocation, VK_NULL_HANDLE);
    }
    return *this;
}

bool GpuBuffer::create(VulkanContext& ctx, VkDeviceSize newSize, VkBufferUsageFlags usage, MemoryUsage memory) {
    destroy();

    VkBufferCreateInfo info{
        .sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO,
        .size = newSize,
        .usage = usage,
    };

    VmaAllocationCreateInfo alloc{};
    alloc.usage = VMA_MEMORY_USAGE_AUTO;
    switch (memory) {
        case MemoryUsage::GpuOnly:
            alloc.usage = VMA_MEMORY_USAGE_AUTO_PREFER_DEVICE;
            break;
        case MemoryUsage::CpuToGpu:
            alloc.flags = VMA_ALLOCATION_CREATE_HOST_ACCESS_SEQUENTIAL_WRITE_BIT | VMA_ALLOCATION_CREATE_MAPPED_BIT;
            break;
        case MemoryUsage::GpuToCpu:
            alloc.flags = VMA_ALLOCATION_CREATE_HOST_ACCESS_RANDOM_BIT | VMA_ALLOCATION_CREATE_MAPPED_BIT;
            break;
    }

    VmaAllocationInfo result{};
    AE_VK_CHECK(vmaCreateBuffer(ctx.allocator, &info, &alloc, &buffer, &m_allocation, &result));
    m_allocator = ctx.allocator;
    size = newSize;
    mapped = result.pMappedData;
    return true;
}

void GpuBuffer::read(void* data, size_t bytes, size_t offset) {
    if (mapped == nullptr) {
        return;
    }
    vmaInvalidateAllocation(m_allocator, m_allocation, offset, bytes);
    std::memcpy(data, static_cast<const uint8_t*>(mapped) + offset, bytes);
}

void GpuBuffer::write(const void* data, size_t bytes, size_t offset) {
    std::memcpy(static_cast<char*>(mapped) + offset, data, bytes);
    vmaFlushAllocation(m_allocator, m_allocation, offset, bytes);
}

void GpuBuffer::destroy() {
    if (buffer != VK_NULL_HANDLE) {
        vmaDestroyBuffer(m_allocator, buffer, m_allocation);
    }
    buffer = VK_NULL_HANDLE;
    m_allocation = VK_NULL_HANDLE;
    mapped = nullptr;
    size = 0;
}

GpuBuffer createDeviceBuffer(VulkanContext& ctx, const void* data, size_t size, VkBufferUsageFlags usage) {
    GpuBuffer staging;
    staging.create(ctx, size, VK_BUFFER_USAGE_TRANSFER_SRC_BIT, MemoryUsage::CpuToGpu);
    staging.write(data, size);

    GpuBuffer device;
    device.create(ctx, size, usage | VK_BUFFER_USAGE_TRANSFER_DST_BIT, MemoryUsage::GpuOnly);

    ctx.immediateSubmit([&](VkCommandBuffer cmd) {
        VkBufferCopy region{.srcOffset = 0, .dstOffset = 0, .size = size};
        vkCmdCopyBuffer(cmd, staging.buffer, device.buffer, 1, &region);
    });
    // immediateSubmit waited for the GPU, so the staging buffer can go now.
    return device;
}

}  // namespace ae
