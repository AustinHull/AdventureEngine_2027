#include "adventure/core/Application.h"

#include "adventure/core/Log.h"
#include "adventure/core/Profile.h"
#include "adventure/render/VkUtils.h"

#include <SDL3/SDL.h>

namespace ae {

Application::Application(ApplicationDesc desc) : m_desc(std::move(desc)), m_fixed(m_desc.fixedTimestep) {}

Application::~Application() {
    // Layers may own GPU objects, so they go before the device does.
    m_layers.clear();
    m_frames.destroy();
    m_swapchain.destroy();
    m_vulkan.shutdown();
    m_window.reset();
    if (m_sdlInitialized) {
        SDL_Quit();
    }
}

bool Application::initPlatform() {
    const SDL_InitFlags flags = m_desc.headless ? 0 : (SDL_INIT_VIDEO | SDL_INIT_GAMEPAD);
    if (!SDL_Init(flags)) {
        log::error("SDL_Init failed: {}", SDL_GetError());
        return false;
    }
    m_sdlInitialized = true;

    if (!m_desc.headless) {
        m_window = std::make_unique<Window>(WindowDesc{m_desc.name, m_desc.width, m_desc.height, true});
        if (!m_window->valid()) {
            return false;
        }
    }

    VulkanContextDesc vkDesc{
        .appName = m_desc.name,
        .enableValidation = m_desc.validation,
        .window = m_window.get(),
    };
    if (!m_vulkan.init(vkDesc)) {
        return false;
    }

    if (!m_desc.headless && !m_swapchain.create(m_vulkan, m_window->framebufferExtent(), m_desc.vsync)) {
        return false;
    }
    m_frames.init(m_vulkan);
    return true;
}

VkExtent2D Application::outputExtent() const {
    return m_desc.headless ? m_desc.headlessExtent : m_swapchain.extent;
}

Layer& Application::pushLayer(std::unique_ptr<Layer> layer) {
    Layer& added = *layer;
    if (m_started) {
        m_pending.push_back({std::move(layer), false});  // a layer callback may be iterating the stack
    } else {
        m_layers.pushLayer(std::move(layer));
    }
    return added;
}

Layer& Application::pushOverlay(std::unique_ptr<Layer> layer) {
    Layer& added = *layer;
    if (m_started) {
        m_pending.push_back({std::move(layer), true});
    } else {
        m_layers.pushOverlay(std::move(layer));
    }
    return added;
}

void Application::attachPending() {
    std::vector<PendingLayer> pending = std::move(m_pending);
    m_pending.clear();
    for (PendingLayer& p : pending) {
        Layer& added = p.overlay ? m_layers.pushOverlay(std::move(p.layer)) : m_layers.pushLayer(std::move(p.layer));
        if (!attach(added)) {
            requestQuit();
        }
    }
}

bool Application::attach(Layer& layer) {
    if (!layer.onAttach()) {
        log::error("Layer '{}' failed to start", layer.name());
        return false;
    }
    m_attached.push_back(&layer);
    return true;
}

int Application::run() {
    AE_PROFILE_THREAD_NAME("Main");
    bool ok = initPlatform() && onInit();
    m_started = ok;
    for (auto it = m_layers.begin(); ok && it != m_layers.end(); ++it) {
        ok = attach(**it);
    }

    if (ok) {
        m_running = true;
        const uint64_t start = SDL_GetTicksNS();
        uint64_t last = start;

        while (m_running) {
            attachPending();
            {
                AE_PROFILE_SCOPE("Events");
                m_input.beginFrame();
                processEvents();
            }
            if (!m_running) {
                break;
            }

            // Don't render while minimized (the swapchain would be 0x0).
            if (m_window && m_window->minimized()) {
                SDL_WaitEventTimeout(nullptr, 100);
                last = SDL_GetTicksNS();  // don't count the time away as one huge frame
                continue;
            }
            if (m_swapchainDirty) {
                recreateSwapchain();
            }

            const uint64_t now = SDL_GetTicksNS();
            const float time = static_cast<float>(static_cast<double>(now - start) * 1e-9);
            // Headless runs pretend each frame took exactly one fixed step, so
            // N frames always simulate the same thing (reproducible screenshots).
            const double dt = m_desc.headless ? m_fixed.step() : static_cast<double>(now - last) * 1e-9;
            last = now;

            {
                AE_PROFILE_SCOPE("FixedUpdate");
                const int steps = m_fixed.advance(dt);
                const float step = static_cast<float>(m_fixed.step());
                for (int i = 0; i < steps; ++i) {
                    for (auto& layer : m_layers) {
                        layer->onFixedUpdate(step);
                    }
                }
            }

            renderFrame(time, static_cast<float>(dt));
            AE_PROFILE_FRAME();
        }
    } else {
        log::error("Initialization failed");
    }

    if (m_vulkan.device != VK_NULL_HANDLE) {
        vkDeviceWaitIdle(m_vulkan.device);
    }
    m_frames.flushAllDeletions();
    for (auto it = m_attached.rbegin(); it != m_attached.rend(); ++it) {
        (*it)->onDetach();
    }
    m_attached.clear();
    m_frames.flushAllDeletions();  // anything a layer queued while detaching
    onShutdown();
    return ok ? 0 : 1;
}

void Application::processEvents() {
    if (m_desc.headless) {
        return;
    }
    SDL_Event event;
    while (SDL_PollEvent(&event)) {
        m_input.handleEvent(event);
        const bool handled = m_layers.dispatchEvent(event);
        if (handled && (event.type == SDL_EVENT_QUIT || event.type == SDL_EVENT_WINDOW_CLOSE_REQUESTED)) {
            continue;  // a layer wants to stay open, e.g. to ask about unsaved changes
        }
        switch (event.type) {
            case SDL_EVENT_QUIT:
            case SDL_EVENT_WINDOW_CLOSE_REQUESTED:
                m_running = false;
                break;
            case SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED:
                m_swapchainDirty = true;
                break;
            default:
                break;
        }
    }
}

void Application::recreateSwapchain() {
    vkDeviceWaitIdle(m_vulkan.device);
    m_swapchain.recreate(m_window->framebufferExtent());
    m_swapchainDirty = false;
    for (auto& layer : m_layers) {
        layer->onSwapchainRecreated();
    }
}

void Application::renderFrame(float time, float dt) {
    FrameData& frame = m_frames.current();
    VkDevice device = m_vulkan.device;

    // 1. Wait until the GPU has finished the last frame that used these resources.
    {
        // Time spent here means the CPU is ahead and waiting for the GPU.
        AE_PROFILE_SCOPE("WaitForGpu");
        AE_VK_CHECK(vkWaitForFences(device, 1, &frame.inFlight, VK_TRUE, UINT64_MAX));
    }
    // Everything queued for deletion the last time this slot was used is now safe to destroy.
    frame.deletions.flush();

    // 2. Ask the swapchain for the next image to draw into.
    uint32_t imageIndex = 0;
    if (!m_desc.headless) {
        VkResult acquire =
            vkAcquireNextImageKHR(device, m_swapchain.handle, UINT64_MAX, frame.imageAcquired, VK_NULL_HANDLE, &imageIndex);
        if (acquire == VK_ERROR_OUT_OF_DATE_KHR) {
            m_swapchainDirty = true;
            return;  // fence is still signaled, so nothing to undo
        }
        if (acquire == VK_SUBOPTIMAL_KHR) {
            m_swapchainDirty = true;  // still usable this frame
        } else {
            AE_VK_CHECK(acquire);
        }
    }

    // Only reset the fence once we know we will submit work that signals it.
    AE_VK_CHECK(vkResetFences(device, 1, &frame.inFlight));
    AE_VK_CHECK(vkResetCommandPool(device, frame.commandPool, 0));

    // 3. Record this frame's commands.
    VkCommandBufferBeginInfo begin{
        .sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO,
        .flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT,
    };
    AE_VK_CHECK(vkBeginCommandBuffer(frame.cmd, &begin));

    FrameContext ctx{
        .cmd = frame.cmd,
        .frameIndex = m_frames.index(),
        .frameNumber = m_frameNumber,
        .time = time,
        .deltaTime = dt,
        .fixedAlpha = m_fixed.alpha(),
    };
    if (!m_desc.headless) {
        ctx.swapchainImage = m_swapchain.images[imageIndex];
        ctx.swapchainView = m_swapchain.views[imageIndex];
        ctx.swapchainExtent = m_swapchain.extent;
        ctx.swapchainFormat = m_swapchain.format;
    }

    {
        AE_PROFILE_SCOPE("Update");
        for (auto& layer : m_layers) {
            layer->onUpdate(ctx);
        }
    }
    {
        AE_PROFILE_SCOPE("Render");
        for (auto& layer : m_layers) {
            layer->onRender(ctx);
        }
    }

    AE_VK_CHECK(vkEndCommandBuffer(frame.cmd));

    // 4. Submit: wait for the image to be acquired, signal when rendering is done.
    VkCommandBufferSubmitInfo cmdInfo{
        .sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_SUBMIT_INFO,
        .commandBuffer = frame.cmd,
    };
    VkSemaphoreSubmitInfo waitInfo{
        .sType = VK_STRUCTURE_TYPE_SEMAPHORE_SUBMIT_INFO,
        .semaphore = frame.imageAcquired,
        .stageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT,
    };
    VkSemaphoreSubmitInfo signalInfo{
        .sType = VK_STRUCTURE_TYPE_SEMAPHORE_SUBMIT_INFO,
        .semaphore = m_desc.headless ? VK_NULL_HANDLE : m_swapchain.renderFinished[imageIndex],
        .stageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT,
    };
    VkSubmitInfo2 submit{
        .sType = VK_STRUCTURE_TYPE_SUBMIT_INFO_2,
        .waitSemaphoreInfoCount = m_desc.headless ? 0u : 1u,
        .pWaitSemaphoreInfos = &waitInfo,
        .commandBufferInfoCount = 1,
        .pCommandBufferInfos = &cmdInfo,
        .signalSemaphoreInfoCount = m_desc.headless ? 0u : 1u,
        .pSignalSemaphoreInfos = &signalInfo,
    };
    {
        AE_PROFILE_SCOPE("Submit");
        AE_VK_CHECK(vkQueueSubmit2(m_vulkan.graphicsQueue, 1, &submit, frame.inFlight));
    }

    // 5. Present: hand the image back to the window system once rendering is done.
    if (!m_desc.headless) {
        VkPresentInfoKHR present{
            .sType = VK_STRUCTURE_TYPE_PRESENT_INFO_KHR,
            .waitSemaphoreCount = 1,
            .pWaitSemaphores = &m_swapchain.renderFinished[imageIndex],
            .swapchainCount = 1,
            .pSwapchains = &m_swapchain.handle,
            .pImageIndices = &imageIndex,
        };
        AE_PROFILE_SCOPE("Present");
        VkResult result = vkQueuePresentKHR(m_vulkan.graphicsQueue, &present);
        if (result == VK_ERROR_OUT_OF_DATE_KHR || result == VK_SUBOPTIMAL_KHR) {
            m_swapchainDirty = true;
        } else {
            AE_VK_CHECK(result);
        }
    }

    m_frames.advance();
    ++m_frameNumber;
}

}  // namespace ae
