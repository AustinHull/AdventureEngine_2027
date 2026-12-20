#pragma once

#include "adventure/render/Vma.h"

#include <cstddef>

namespace ae {

class VulkanContext;

// A VkBuffer plus its VMA allocation. Movable, not copyable.
//
// Coming from OpenGL: glGenBuffers + glBufferData did allocation, placement and
// upload in one call. In Vulkan you choose where the memory lives:
//   - GpuOnly:  fastest for the GPU, but the CPU can't write it directly. Fill it
//               with a staging copy (see createDeviceBuffer below).
//   - CpuToGpu: mapped, CPU-writable memory. Use it for data that changes every
//               frame (uniform buffers) and for staging buffers.
enum class MemoryUsage { GpuOnly, CpuToGpu, GpuToCpu };

class GpuBuffer {
public:
    GpuBuffer() = default;
    ~GpuBuffer();
    GpuBuffer(GpuBuffer&& other) noexcept;
    GpuBuffer& operator=(GpuBuffer&& other) noexcept;
    GpuBuffer(const GpuBuffer&) = delete;
    GpuBuffer& operator=(const GpuBuffer&) = delete;

    bool create(VulkanContext& ctx, VkDeviceSize size, VkBufferUsageFlags usage, MemoryUsage memory);
    void destroy();

    bool valid() const { return buffer != VK_NULL_HANDLE; }

    // Copies into a mapped buffer and flushes, so the GPU sees the data even on
    // memory that isn't host-coherent.
    void write(const void* data, size_t bytes, size_t offset = 0);
    // Copies out of a mapped buffer the GPU wrote to, after invalidating the
    // CPU's cached view of it (needed on memory that isn't host-coherent).
    void read(void* data, size_t bytes, size_t offset = 0);

    VkBuffer buffer = VK_NULL_HANDLE;
    VkDeviceSize size = 0;
    void* mapped = nullptr;  // non-null for CpuToGpu / GpuToCpu buffers

private:
    VmaAllocator m_allocator = VK_NULL_HANDLE;
    VmaAllocation m_allocation = VK_NULL_HANDLE;
};

// Creates a GPU-only buffer and fills it with `data` through a temporary
// staging buffer and a one-off copy command. Use it for meshes and other
// static data.
GpuBuffer createDeviceBuffer(VulkanContext& ctx, const void* data, size_t size, VkBufferUsageFlags usage);

}  // namespace ae
