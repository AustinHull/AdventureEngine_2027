#include "adventure/render/Renderer2D.h"

#include "adventure/render/Texture.h"
#include "adventure/render/VulkanContext.h"

namespace ae {

bool Renderer2D::init(VulkanContext& ctx) {
    pixelSampler = createSampler(ctx, /*linear=*/false, /*repeat=*/false);
    smoothSampler = createSampler(ctx, /*linear=*/true, /*repeat=*/false);
    textures.init(ctx, pixelSampler);
    return batch.init(ctx, textures);
}

void Renderer2D::destroy(VulkanContext& ctx) {
    batch.destroy();
    textures.destroy();
    vkDestroySampler(ctx.device, pixelSampler, nullptr);
    vkDestroySampler(ctx.device, smoothSampler, nullptr);
    pixelSampler = VK_NULL_HANDLE;
    smoothSampler = VK_NULL_HANDLE;
}

}  // namespace ae
