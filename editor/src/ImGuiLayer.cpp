#include "ImGuiLayer.h"

#include <adventure/core/Log.h>
#include <adventure/core/Profile.h>
#include <adventure/platform/Window.h>
#include <adventure/render/Swapchain.h>
#include <adventure/render/VkUtils.h>
#include <adventure/render/VulkanContext.h>

#include <SDL3/SDL.h>
#include <imgui.h>
#include <imgui_impl_sdl3.h>
#include <imgui_impl_vulkan.h>

namespace ae::editor {
namespace {

void checkVk(VkResult result) {
    if (result != VK_SUCCESS) {
        log::error("ImGui Vulkan backend error: {}", vk::resultString(result));
    }
}

void applyEditorStyle(int theme) {
    if (theme == 1) {
        ImGui::StyleColorsLight();
    } else if (theme == 2) {
        ImGui::StyleColorsClassic();
    } else {
        ImGui::StyleColorsDark();
    }
    ImGuiStyle& style = ImGui::GetStyle();
    style.WindowRounding = 4.0f;
    style.FrameRounding = 3.0f;
    style.TabRounding = 3.0f;
    style.GrabRounding = 3.0f;
    style.WindowBorderSize = 1.0f;
    if (theme != 0) {
        return;  // the colors below are the editor's own dark theme
    }

    ImVec4* c = style.Colors;
    c[ImGuiCol_WindowBg] = ImVec4(0.10f, 0.11f, 0.13f, 1.0f);
    c[ImGuiCol_TitleBg] = ImVec4(0.08f, 0.09f, 0.10f, 1.0f);
    c[ImGuiCol_TitleBgActive] = ImVec4(0.12f, 0.14f, 0.17f, 1.0f);
    c[ImGuiCol_Tab] = ImVec4(0.13f, 0.15f, 0.18f, 1.0f);
    c[ImGuiCol_TabSelected] = ImVec4(0.20f, 0.33f, 0.50f, 1.0f);
    c[ImGuiCol_TabHovered] = ImVec4(0.26f, 0.42f, 0.62f, 1.0f);
    c[ImGuiCol_Header] = ImVec4(0.20f, 0.33f, 0.50f, 0.6f);
    c[ImGuiCol_HeaderHovered] = ImVec4(0.26f, 0.42f, 0.62f, 0.8f);
    c[ImGuiCol_Button] = ImVec4(0.18f, 0.22f, 0.28f, 1.0f);
    c[ImGuiCol_ButtonHovered] = ImVec4(0.26f, 0.42f, 0.62f, 1.0f);
    c[ImGuiCol_FrameBg] = ImVec4(0.15f, 0.17f, 0.20f, 1.0f);
}

}  // namespace

bool ImGuiLayer::init(VulkanContext& ctx, Window& window, Swapchain& swapchain, const std::string& iniPath) {
    IMGUI_CHECKVERSION();
    ImGui::CreateContext();

    ImGuiIO& io = ImGui::GetIO();
    io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard | ImGuiConfigFlags_DockingEnable;
    // Panels move only by their title bar or tab. Otherwise dragging in the
    // Viewport (to orbit, say) would drag the whole panel, because the scene
    // image itself isn't a widget that takes the mouse.
    io.ConfigWindowsMoveFromTitleBarOnly = true;
    // Multi-viewport (dragging panels outside the main window) is supported by
    // ImGui but adds extra swapchains; enable it once the basics are solid.
    m_iniPath = iniPath;
    io.IniFilename = m_iniPath.c_str();

    const float scale = SDL_GetWindowDisplayScale(window.handle());
    m_dpiScale = scale > 0.0f ? scale : 1.0f;
    applyTheme(0, 1.0f);

    // The backend was compiled with IMGUI_IMPL_VULKAN_NO_PROTOTYPES, so hand it
    // our function loader (the same one volk uses).
    const bool loaded = ImGui_ImplVulkan_LoadFunctions(
        VK_API_VERSION_1_3,
        [](const char* name, void* userData) -> PFN_vkVoidFunction {
            return vkGetInstanceProcAddr(*static_cast<VkInstance*>(userData), name);
        },
        &ctx.instance);
    if (!loaded) {
        log::error("ImGui could not load Vulkan functions");
        return false;
    }

    if (!ImGui_ImplSDL3_InitForVulkan(window.handle())) {
        log::error("ImGui_ImplSDL3_InitForVulkan failed");
        return false;
    }

    m_colorFormat = swapchain.format;

    ImGui_ImplVulkan_InitInfo info{};
    info.ApiVersion = VK_API_VERSION_1_3;
    info.Instance = ctx.instance;
    info.PhysicalDevice = ctx.physicalDevice;
    info.Device = ctx.device;
    info.QueueFamily = ctx.graphicsQueueFamily;
    info.Queue = ctx.graphicsQueue;
    info.DescriptorPoolSize = 2048;  // the backend's own pool: fonts, the viewport, asset previews
    info.MinImageCount = 2;
    info.ImageCount = static_cast<uint32_t>(swapchain.images.size());
    info.UseDynamicRendering = true;
    info.PipelineInfoMain.PipelineRenderingCreateInfo = {
        .sType = VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO,
        .colorAttachmentCount = 1,
        .pColorAttachmentFormats = &m_colorFormat,
    };
    info.CheckVkResultFn = checkVk;

    if (!ImGui_ImplVulkan_Init(&info)) {
        log::error("ImGui_ImplVulkan_Init failed");
        return false;
    }

    m_initialized = true;
    return true;
}

void ImGuiLayer::shutdown() {
    if (!m_initialized) {
        return;
    }
    ImGui_ImplVulkan_Shutdown();
    ImGui_ImplSDL3_Shutdown();
    ImGui::DestroyContext();
    m_initialized = false;
}

void ImGuiLayer::applyTheme(int theme, float uiScale) {
    // Rebuilding the style resets every size, so scale it again each time:
    // by the monitor's DPI scale and the user's UI scale.
    applyEditorStyle(theme);
    const float scale = m_dpiScale * uiScale;
    if (scale != 1.0f) {
        ImGui::GetStyle().ScaleAllSizes(scale);
    }
    ImGui::GetStyle().FontScaleDpi = m_dpiScale;
    ImGui::GetStyle().FontScaleMain = uiScale;
}

void ImGuiLayer::processEvent(const SDL_Event& event) {
    ImGui_ImplSDL3_ProcessEvent(&event);
}

void ImGuiLayer::beginFrame() {
    ImGui_ImplVulkan_NewFrame();
    ImGui_ImplSDL3_NewFrame();
    ImGui::NewFrame();
}

void ImGuiLayer::endFrame() {
    ImGui::Render();
}

void ImGuiLayer::render(VkCommandBuffer cmd, VkImageView target, VkExtent2D extent) {
    AE_PROFILE_FUNCTION();
    VkRenderingAttachmentInfo color{
        .sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO,
        .imageView = target,
        .imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
        .loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR,
        .storeOp = VK_ATTACHMENT_STORE_OP_STORE,
    };
    color.clearValue.color = {{0.05f, 0.05f, 0.06f, 1.0f}};

    VkRenderingInfo renderInfo{
        .sType = VK_STRUCTURE_TYPE_RENDERING_INFO,
        .renderArea = {{0, 0}, extent},
        .layerCount = 1,
        .colorAttachmentCount = 1,
        .pColorAttachments = &color,
    };
    vkCmdBeginRendering(cmd, &renderInfo);
    ImGui_ImplVulkan_RenderDrawData(ImGui::GetDrawData(), cmd);
    vkCmdEndRendering(cmd);
}

void ImGuiLayer::onSwapchainRecreated(uint32_t minImageCount) {
    ImGui_ImplVulkan_SetMinImageCount(minImageCount);
}

VkDescriptorSet ImGuiLayer::addTexture(VkImageView view) {
    return ImGui_ImplVulkan_AddTexture(view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
}

void ImGuiLayer::removeTexture(VkDescriptorSet set) {
    if (set != VK_NULL_HANDLE) {
        ImGui_ImplVulkan_RemoveTexture(set);
    }
}

}  // namespace ae::editor
