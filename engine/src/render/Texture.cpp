#include "adventure/render/Texture.h"

#include "adventure/core/Log.h"
#include "adventure/core/Profile.h"
#include "adventure/render/Buffer.h"
#include "adventure/render/Ktx2.h"
#include "adventure/render/VkUtils.h"
#include "adventure/render/VulkanContext.h"

#include <stb_image.h>

#include <algorithm>
#include <bit>
#include <utility>
#include <vector>

namespace ae {
namespace {

uint32_t mipCountFor(uint32_t width, uint32_t height) {
    return static_cast<uint32_t>(std::bit_width(std::max(width, height)));  // floor(log2(max)) + 1
}

VkImageSubresourceRange mipRange(uint32_t baseMip, uint32_t count) {
    return {VK_IMAGE_ASPECT_COLOR_BIT, baseMip, count, 0, 1};
}

}  // namespace

Texture::~Texture() {
    destroy();
}

Texture::Texture(Texture&& other) noexcept {
    *this = std::move(other);
}

Texture& Texture::operator=(Texture&& other) noexcept {
    if (this != &other) {
        destroy();
        image = std::exchange(other.image, VK_NULL_HANDLE);
        view = std::exchange(other.view, VK_NULL_HANDLE);
        extent = std::exchange(other.extent, {});
        mipLevels = std::exchange(other.mipLevels, 1);
        m_device = std::exchange(other.m_device, VK_NULL_HANDLE);
        m_allocator = std::exchange(other.m_allocator, VK_NULL_HANDLE);
        m_allocation = std::exchange(other.m_allocation, VK_NULL_HANDLE);
    }
    return *this;
}

bool Texture::createFromPixels(VulkanContext& ctx, const uint8_t* rgba, uint32_t width, uint32_t height, bool srgb,
                               bool mipmaps) {
    destroy();
    m_device = ctx.device;
    m_allocator = ctx.allocator;
    extent = {width, height};

    const VkFormat format = srgb ? VK_FORMAT_R8G8B8A8_SRGB : VK_FORMAT_R8G8B8A8_UNORM;

    // Mip generation uses linear-filtered blits, which the format must support.
    VkFormatProperties formatProps{};
    vkGetPhysicalDeviceFormatProperties(ctx.physicalDevice, format, &formatProps);
    const bool canBlit = (formatProps.optimalTilingFeatures & VK_FORMAT_FEATURE_SAMPLED_IMAGE_FILTER_LINEAR_BIT) != 0;
    if (mipmaps && !canBlit) {
        log::warn("Format does not support linear blits; texture will have no mipmaps");
    }
    mipLevels = (mipmaps && canBlit) ? mipCountFor(width, height) : 1;

    VkImageCreateInfo imageInfo{
        .sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO,
        .imageType = VK_IMAGE_TYPE_2D,
        .format = format,
        .extent = {width, height, 1},
        .mipLevels = mipLevels,
        .arrayLayers = 1,
        .samples = VK_SAMPLE_COUNT_1_BIT,
        .tiling = VK_IMAGE_TILING_OPTIMAL,
        .usage = VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT,
        .initialLayout = VK_IMAGE_LAYOUT_UNDEFINED,
    };
    VmaAllocationCreateInfo allocInfo{};
    allocInfo.usage = VMA_MEMORY_USAGE_AUTO_PREFER_DEVICE;
    AE_VK_CHECK(vmaCreateImage(ctx.allocator, &imageInfo, &allocInfo, &image, &m_allocation, nullptr));

    const size_t bytes = size_t{width} * height * 4;
    GpuBuffer staging;
    staging.create(ctx, bytes, VK_BUFFER_USAGE_TRANSFER_SRC_BIT, MemoryUsage::CpuToGpu);
    staging.write(rgba, bytes);

    ctx.immediateSubmit([&](VkCommandBuffer cmd) {
        // 1. Every mip level becomes a copy destination.
        vk::transitionImage(cmd, image, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                            mipRange(0, mipLevels));

        // 2. Copy the pixels into level 0.
        VkBufferImageCopy copy{
            .imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1},
            .imageExtent = {width, height, 1},
        };
        vkCmdCopyBufferToImage(cmd, staging.buffer, image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &copy);

        // 3. Build the chain: level i is a half-size blit of level i-1.
        int32_t w = static_cast<int32_t>(width);
        int32_t h = static_cast<int32_t>(height);
        for (uint32_t level = 1; level < mipLevels; ++level) {
            vk::transitionImage(cmd, image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                                mipRange(level - 1, 1));

            const int32_t nw = std::max(w / 2, 1);
            const int32_t nh = std::max(h / 2, 1);
            VkImageBlit2 blit{
                .sType = VK_STRUCTURE_TYPE_IMAGE_BLIT_2,
                .srcSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, level - 1, 0, 1},
                .srcOffsets = {{0, 0, 0}, {w, h, 1}},
                .dstSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, level, 0, 1},
                .dstOffsets = {{0, 0, 0}, {nw, nh, 1}},
            };
            VkBlitImageInfo2 info{
                .sType = VK_STRUCTURE_TYPE_BLIT_IMAGE_INFO_2,
                .srcImage = image,
                .srcImageLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                .dstImage = image,
                .dstImageLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                .regionCount = 1,
                .pRegions = &blit,
                .filter = VK_FILTER_LINEAR,
            };
            vkCmdBlitImage2(cmd, &info);
            w = nw;
            h = nh;
        }

        // 4. Hand everything to the shaders. Levels 0..n-2 are TRANSFER_SRC now;
        //    the last level is still TRANSFER_DST.
        if (mipLevels > 1) {
            vk::transitionImage(cmd, image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                                VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, mipRange(0, mipLevels - 1));
        }
        vk::transitionImage(cmd, image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                            mipRange(mipLevels - 1, 1));
    });

    VkImageViewCreateInfo viewInfo{
        .sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO,
        .image = image,
        .viewType = VK_IMAGE_VIEW_TYPE_2D,
        .format = format,
        .subresourceRange = mipRange(0, mipLevels),
    };
    AE_VK_CHECK(vkCreateImageView(ctx.device, &viewInfo, nullptr, &view));
    return true;
}

bool Texture::createFromKtx2(VulkanContext& ctx, const ktx2::Image& ktx) {
    destroy();
    m_device = ctx.device;
    m_allocator = ctx.allocator;
    extent = {ktx.width, ktx.height};
    mipLevels = static_cast<uint32_t>(ktx.levels.size());

    if (ktx2::isBlockCompressed(ktx.format) && !ctx.supportsBC) {
        log::error("This GPU has no BC texture compression support");
        return false;
    }
    VkFormatProperties formatProps{};
    vkGetPhysicalDeviceFormatProperties(ctx.physicalDevice, ktx.format, &formatProps);
    if ((formatProps.optimalTilingFeatures & VK_FORMAT_FEATURE_SAMPLED_IMAGE_BIT) == 0) {
        log::error("This GPU can't sample the KTX2 file's format (VkFormat {})", static_cast<int>(ktx.format));
        return false;
    }

    VkImageCreateInfo imageInfo{
        .sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO,
        .imageType = VK_IMAGE_TYPE_2D,
        .format = ktx.format,
        .extent = {ktx.width, ktx.height, 1},
        .mipLevels = mipLevels,
        .arrayLayers = 1,
        .samples = VK_SAMPLE_COUNT_1_BIT,
        .tiling = VK_IMAGE_TILING_OPTIMAL,
        .usage = VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT,
        .initialLayout = VK_IMAGE_LAYOUT_UNDEFINED,
    };
    VmaAllocationCreateInfo allocInfo{};
    allocInfo.usage = VMA_MEMORY_USAGE_AUTO_PREFER_DEVICE;
    AE_VK_CHECK(vmaCreateImage(ctx.allocator, &imageInfo, &allocInfo, &image, &m_allocation, nullptr));

    // Stage the whole file and copy each level from its offset. KTX2 aligns
    // level data to the format's block size, as vkCmdCopyBufferToImage requires.
    GpuBuffer staging;
    staging.create(ctx, ktx.data.size(), VK_BUFFER_USAGE_TRANSFER_SRC_BIT, MemoryUsage::CpuToGpu);
    staging.write(ktx.data.data(), ktx.data.size());

    std::vector<VkBufferImageCopy> regions;
    for (uint32_t level = 0; level < mipLevels; ++level) {
        regions.push_back({
            .bufferOffset = ktx.levels[level].offset,
            .imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, level, 0, 1},
            .imageExtent = {std::max(1u, ktx.width >> level), std::max(1u, ktx.height >> level), 1},
        });
    }

    ctx.immediateSubmit([&](VkCommandBuffer cmd) {
        vk::transitionImage(cmd, image, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                            mipRange(0, mipLevels));
        vkCmdCopyBufferToImage(cmd, staging.buffer, image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                               static_cast<uint32_t>(regions.size()), regions.data());
        vk::transitionImage(cmd, image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                            mipRange(0, mipLevels));
    });

    VkImageViewCreateInfo viewInfo{
        .sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO,
        .image = image,
        .viewType = VK_IMAGE_VIEW_TYPE_2D,
        .format = ktx.format,
        .subresourceRange = mipRange(0, mipLevels),
    };
    AE_VK_CHECK(vkCreateImageView(ctx.device, &viewInfo, nullptr, &view));
    return true;
}

bool Texture::loadFromFile(VulkanContext& ctx, const std::filesystem::path& path, bool srgb, bool mipmaps) {
    AE_PROFILE_FUNCTION();
    if (path.extension() == ".ktx2") {
        ktx2::Image ktx;
        std::string error;
        if (!ktx2::load(path, ktx, error, ctx.supportsBC)) {
            log::error("Could not load texture '{}': {}", path.string(), error);
            return false;
        }
        if (!createFromKtx2(ctx, ktx)) {
            return false;
        }
        log::info("Loaded texture {} ({}x{}, {} mips, KTX2{})", path.filename().string(), extent.width, extent.height,
                  mipLevels, ktx2::isBlockCompressed(ktx.format) ? ", block-compressed" : "");
        return true;
    }

    int w = 0;
    int h = 0;
    int channels = 0;
    stbi_uc* pixels = stbi_load(path.string().c_str(), &w, &h, &channels, STBI_rgb_alpha);
    if (pixels == nullptr) {
        log::error("Could not load texture '{}': {}", path.string(), stbi_failure_reason());
        return false;
    }
    const bool ok = createFromPixels(ctx, pixels, static_cast<uint32_t>(w), static_cast<uint32_t>(h), srgb, mipmaps);
    stbi_image_free(pixels);
    if (ok) {
        log::info("Loaded texture {} ({}x{}, {} mips)", path.filename().string(), w, h, mipLevels);
    }
    return ok;
}

bool Texture::createFallback(VulkanContext& ctx) {
    constexpr uint32_t kSize = 64;
    constexpr uint32_t kCell = 8;
    std::vector<uint8_t> pixels(kSize * kSize * 4);
    for (uint32_t y = 0; y < kSize; ++y) {
        for (uint32_t x = 0; x < kSize; ++x) {
            const bool magenta = ((x / kCell) + (y / kCell)) % 2 == 0;
            uint8_t* p = &pixels[(y * kSize + x) * 4];
            p[0] = magenta ? 255 : 0;
            p[1] = 0;
            p[2] = magenta ? 255 : 0;
            p[3] = 255;
        }
    }
    return createFromPixels(ctx, pixels.data(), kSize, kSize, true, false);
}

void Texture::destroy() {
    if (image == VK_NULL_HANDLE) {
        return;
    }
    vkDestroyImageView(m_device, view, nullptr);
    vmaDestroyImage(m_allocator, image, m_allocation);
    image = VK_NULL_HANDLE;
    view = VK_NULL_HANDLE;
    m_allocation = VK_NULL_HANDLE;
}

VkSampler createSampler(VulkanContext& ctx, bool linear, bool repeat) {
    const VkFilter filter = linear ? VK_FILTER_LINEAR : VK_FILTER_NEAREST;
    const VkSamplerAddressMode mode = repeat ? VK_SAMPLER_ADDRESS_MODE_REPEAT : VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;

    VkSamplerCreateInfo info{
        .sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO,
        .magFilter = filter,
        .minFilter = filter,
        .mipmapMode = linear ? VK_SAMPLER_MIPMAP_MODE_LINEAR : VK_SAMPLER_MIPMAP_MODE_NEAREST,
        .addressModeU = mode,
        .addressModeV = mode,
        .addressModeW = mode,
        .anisotropyEnable = linear ? VK_TRUE : VK_FALSE,
        .maxAnisotropy = std::min(16.0f, ctx.properties.limits.maxSamplerAnisotropy),
        .minLod = 0.0f,
        // Pixel art always uses the full image: smaller mips would blur it.
        .maxLod = linear ? VK_LOD_CLAMP_NONE : 0.0f,
    };
    VkSampler sampler = VK_NULL_HANDLE;
    AE_VK_CHECK(vkCreateSampler(ctx.device, &info, nullptr, &sampler));
    return sampler;
}

}  // namespace ae
