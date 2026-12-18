#pragma once

#include "adventure/platform/Window.h"
#include "adventure/render/FrameManager.h"
#include "adventure/render/Swapchain.h"
#include "adventure/render/VulkanContext.h"

#include <cstdint>
#include <memory>
#include <string>

union SDL_Event;

namespace ae {

struct ApplicationDesc {
    std::string name = "AdventureEngine";
    int width = 1600;
    int height = 900;
    bool vsync = true;
#ifdef AE_DEBUG
    bool validation = true;
#else
    bool validation = false;
#endif
    // Headless: no window, no swapchain. Useful for CI, automated tests and
    // servers. Rendering still happens into offscreen targets.
    bool headless = false;
    VkExtent2D headlessExtent{1280, 720};
};

// What a frame hands to the app's onRender().
struct FrameContext {
    VkCommandBuffer cmd = VK_NULL_HANDLE;
    uint32_t frameIndex = 0;    // 0..kFramesInFlight-1, for per-frame resources
    uint64_t frameNumber = 0;   // total frames rendered so far
    float time = 0.0f;          // seconds since start
    float deltaTime = 0.0f;     // seconds since last frame

    // The swapchain image to draw into this frame. VK_NULL_HANDLE when headless.
    // It arrives in UNDEFINED layout; onRender() MUST leave it in PRESENT_SRC_KHR.
    VkImage swapchainImage = VK_NULL_HANDLE;
    VkImageView swapchainView = VK_NULL_HANDLE;
    VkExtent2D swapchainExtent{};
    VkFormat swapchainFormat = VK_FORMAT_UNDEFINED;
};

// Base class for every program built on the engine: the game runtime and the
// editor are both Applications. It owns the window, Vulkan context, swapchain
// and frame loop; subclasses fill in the hooks.
class Application {
public:
    explicit Application(ApplicationDesc desc);
    virtual ~Application();

    Application(const Application&) = delete;
    Application& operator=(const Application&) = delete;

    // Runs until requestQuit() or the window closes. Returns the exit code.
    int run();
    void requestQuit() { m_running = false; }

protected:
    virtual bool onInit() { return true; }
    virtual void onShutdown() {}  // the GPU is idle when this is called
    virtual void onEvent(const SDL_Event& /*event*/) {}
    virtual void onUpdate(const FrameContext& /*frame*/) {}
    virtual void onRender(FrameContext& frame) = 0;
    virtual void onSwapchainRecreated() {}

    const ApplicationDesc& desc() const { return m_desc; }
    bool headless() const { return m_desc.headless; }
    VulkanContext& vulkan() { return m_vulkan; }
    Swapchain& swapchain() { return m_swapchain; }
    Window* window() { return m_window.get(); }
    uint64_t frameNumber() const { return m_frameNumber; }

    // Queue for destroying GPU objects that the current or previous frames may
    // still be using. Runs once those frames have finished on the GPU.
    DeletionQueue& deferredDeletes() { return m_frames.current().deletions; }

    // Output extent for this frame: swapchain extent, or headlessExtent.
    VkExtent2D outputExtent() const;

private:
    bool initPlatform();
    void processEvents();
    void recreateSwapchain();
    void renderFrame(float time, float dt);

    ApplicationDesc m_desc;
    std::unique_ptr<Window> m_window;
    VulkanContext m_vulkan;
    Swapchain m_swapchain;
    FrameManager m_frames;

    bool m_running = false;
    bool m_swapchainDirty = false;
    bool m_sdlInitialized = false;
    uint64_t m_frameNumber = 0;
};

}  // namespace ae
