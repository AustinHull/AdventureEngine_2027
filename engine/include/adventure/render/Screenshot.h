#pragma once

#include <filesystem>

namespace ae {

class VulkanContext;
class RenderTarget;

// Copies `target` back to the CPU and writes it as a PNG. Waits on the GPU, so
// use it for screenshots and automated tests, not every frame. The target is
// returned to the layout it was in.
bool saveRenderTargetPng(VulkanContext& ctx, RenderTarget& target, const std::filesystem::path& path);

}  // namespace ae
