#pragma once

#include "adventure/render/BindlessTextures.h"
#include "adventure/render/SpriteBatch.h"

namespace ae {

class VulkanContext;

// What a 2D game needs to draw: its own bindless texture array, two samplers
// and a sprite batch. One per layer that draws 2D.
struct Renderer2D {
    BindlessTextures textures;
    VkSampler pixelSampler = VK_NULL_HANDLE;   // nearest, clamped: crisp pixel art, no bleeding
    VkSampler smoothSampler = VK_NULL_HANDLE;  // linear, clamped: MSDF text and smooth images
    SpriteBatch batch;

    bool init(VulkanContext& ctx);
    // Atlases and fonts using `textures` must be destroyed first.
    void destroy(VulkanContext& ctx);
};

}  // namespace ae
