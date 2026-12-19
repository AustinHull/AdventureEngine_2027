#pragma once

#include "adventure/core/FixedTimestep.h"
#include "adventure/core/Input.h"
#include "adventure/core/Layer.h"
#include "adventure/platform/Window.h"
#include "adventure/render/FrameManager.h"
#include "adventure/render/Swapchain.h"
#include "adventure/render/VulkanContext.h"

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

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
    // Length of one gameplay step (Layer::onFixedUpdate). Headless runs take
    // exactly one step per frame so their output is reproducible.
    double fixedTimestep = 1.0 / 60.0;
};

// What a frame hands to the app's onRender().
struct FrameContext {
    VkCommandBuffer cmd = VK_NULL_HANDLE;
    uint32_t frameIndex = 0;    // 0..kFramesInFlight-1, for per-frame resources
    uint64_t frameNumber = 0;   // total frames rendered so far
    float time = 0.0f;          // seconds since start
    float deltaTime = 0.0f;     // seconds since last frame
    float fixedAlpha = 0.0f;    // 0..1: progress toward the next fixed step (see FixedTimestep)

    // The swapchain image to draw into this frame. VK_NULL_HANDLE when headless.
    // It arrives in UNDEFINED layout; onRender() MUST leave it in PRESENT_SRC_KHR.
    VkImage swapchainImage = VK_NULL_HANDLE;
    VkImageView swapchainView = VK_NULL_HANDLE;
    VkExtent2D swapchainExtent{};
    VkFormat swapchainFormat = VK_FORMAT_UNDEFINED;
};

// Runs a program built on the engine. It owns the window, Vulkan context,
// swapchain, input and frame loop; what the program actually does lives in
// the Layers pushed onto it (see Layer.h):
//
//   ae::Application app(desc);
//   app.pushLayer(std::make_unique<MyGameLayer>());
//   return app.run();
class Application {
public:
    explicit Application(ApplicationDesc desc);
    virtual ~Application();

    Application(const Application&) = delete;
    Application& operator=(const Application&) = delete;

    // Initializes the platform and GPU, attaches the layers, then runs the
    // frame loop until requestQuit() or the window closes. Returns the exit code.
    int run();
    void requestQuit() { m_running = false; }

    // Layers pushed before run() are attached once the GPU is ready. Layers
    // pushed while running (even from another layer's callback) are attached
    // at the start of the next frame.
    Layer& pushLayer(std::unique_ptr<Layer> layer);
    Layer& pushOverlay(std::unique_ptr<Layer> layer);

    const ApplicationDesc& desc() const { return m_desc; }
    bool headless() const { return m_desc.headless; }
    VulkanContext& vulkan() { return m_vulkan; }
    Swapchain& swapchain() { return m_swapchain; }
    Window* window() { return m_window.get(); }
    const Input& input() const { return m_input; }
    uint64_t frameNumber() const { return m_frameNumber; }

    // Queue for destroying GPU objects that the current or previous frames may
    // still be using. Runs once those frames have finished on the GPU.
    DeletionQueue& deferredDeletes() { return m_frames.current().deletions; }

    // Output extent for this frame: swapchain extent, or headlessExtent.
    VkExtent2D outputExtent() const;

protected:
    // For subclasses that need setup before or teardown after the layers.
    // Most programs don't subclass at all.
    virtual bool onInit() { return true; }
    virtual void onShutdown() {}  // after every layer is detached; the GPU is idle

private:
    bool initPlatform();
    bool attach(Layer& layer);
    void attachPending();
    void processEvents();
    void recreateSwapchain();
    void renderFrame(float time, float dt);

    ApplicationDesc m_desc;
    std::unique_ptr<Window> m_window;
    VulkanContext m_vulkan;
    Swapchain m_swapchain;
    FrameManager m_frames;
    Input m_input;
    LayerStack m_layers{this};
    struct PendingLayer {
        std::unique_ptr<Layer> layer;
        bool overlay = false;
    };
    std::vector<PendingLayer> m_pending;
    std::vector<Layer*> m_attached;  // in attach order, for detaching in reverse
    FixedTimestep m_fixed;

    bool m_running = false;
    bool m_started = false;  // platform and GPU are up; new layers attach immediately
    bool m_swapchainDirty = false;
    bool m_sdlInitialized = false;
    uint64_t m_frameNumber = 0;
};

}  // namespace ae
