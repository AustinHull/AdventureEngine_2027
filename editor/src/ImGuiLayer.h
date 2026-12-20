#pragma once

#include <volk.h>

#include <string>

union SDL_Event;

namespace ae {
class VulkanContext;
class Window;
class Swapchain;
}  // namespace ae

namespace ae::editor {

// Owns Dear ImGui's context and its SDL3 + Vulkan backends.
// ImGui draws straight onto the swapchain image with dynamic rendering.
class ImGuiLayer {
public:
    bool init(VulkanContext& ctx, Window& window, Swapchain& swapchain, const std::string& iniPath);
    void shutdown();

    void processEvent(const SDL_Event& event);
    // 0 = the editor's dark theme, 1 = light, 2 = classic. uiScale multiplies
    // every size and the font, on top of the monitor's DPI scale.
    void applyTheme(int theme, float uiScale);
    void beginFrame();
    void endFrame();  // calls ImGui::Render()

    // Records ImGui's draw commands into `target` (must be COLOR_ATTACHMENT_OPTIMAL).
    void render(VkCommandBuffer cmd, VkImageView target, VkExtent2D extent);

    void onSwapchainRecreated(uint32_t minImageCount);

    // Registers a sampled image so ImGui::Image() can show it. Returns the ImTextureID.
    VkDescriptorSet addTexture(VkImageView view);
    void removeTexture(VkDescriptorSet set);

private:
    bool m_initialized = false;
    float m_dpiScale = 1.0f;
    VkFormat m_colorFormat = VK_FORMAT_UNDEFINED;
    std::string m_iniPath;
};

}  // namespace ae::editor
