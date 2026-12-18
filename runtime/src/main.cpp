// AdventureRuntime: the player that runs a game built with the engine.
//
// Right now it renders the milestone-1 triangle. Later it will load a packaged
// project (scenes, assets, scripts) exported from the editor.
//
// Usage:
//   AdventureRuntime                         windowed; F12 saves screenshot.png
//   AdventureRuntime --headless --frames 60 --screenshot out.png
//                                            no window; renders N frames and saves a PNG
//   AdventureRuntime --no-vsync --no-validation

#include <adventure/core/Application.h>
#include <adventure/core/Log.h>
#include <adventure/render/RenderTarget.h>
#include <adventure/render/Screenshot.h>
#include <adventure/render/TrianglePass.h>
#include <adventure/render/VkUtils.h>

#include <SDL3/SDL.h>
#include <SDL3/SDL_main.h>

#include <charconv>
#include <filesystem>
#include <string_view>

namespace {

struct RuntimeOptions {
    ae::ApplicationDesc app;
    uint64_t maxFrames = 0;  // 0 = run until closed
    std::filesystem::path screenshotPath;
};

class RuntimeApp final : public ae::Application {
public:
    explicit RuntimeApp(RuntimeOptions options)
        : Application(options.app), m_maxFrames(options.maxFrames), m_screenshotPath(std::move(options.screenshotPath)) {
        if (headless() && m_maxFrames == 0) {
            m_maxFrames = 1;  // headless always terminates
        }
    }

protected:
    bool onInit() override {
        if (!m_scene.create(vulkan(), outputExtent())) {
            return false;
        }
        return m_triangle.init(vulkan(), ae::RenderTarget::kFormat);
    }

    void onSwapchainRecreated() override { m_scene.create(vulkan(), outputExtent()); }

    void onEvent(const SDL_Event& event) override {
        if (event.type == SDL_EVENT_KEY_DOWN) {
            if (event.key.key == SDLK_ESCAPE) {
                requestQuit();
            } else if (event.key.key == SDLK_F12) {
                m_screenshotRequested = true;
            }
        }
    }

    void onUpdate(const ae::FrameContext& frame) override {
        if (m_screenshotRequested) {
            // The previous frame's image is still in the scene target.
            vkDeviceWaitIdle(vulkan().device);
            ae::saveRenderTargetPng(vulkan(), m_scene, m_screenshotPath.empty() ? "screenshot.png" : m_screenshotPath);
            m_screenshotRequested = false;
        }
        m_params.rotation = frame.time * 0.8f;
    }

    void onRender(ae::FrameContext& frame) override {
        VkCommandBuffer cmd = frame.cmd;

        // Draw the scene into our offscreen target...
        m_triangle.record(cmd, m_scene, m_params);

        if (frame.swapchainImage != VK_NULL_HANDLE) {
            // ...then copy it onto the swapchain image and present it.
            m_scene.transition(cmd, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);
            ae::vk::transitionImage(cmd, frame.swapchainImage, VK_IMAGE_LAYOUT_UNDEFINED,
                                    VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
            ae::vk::blitImage(cmd, m_scene.image, m_scene.extent, frame.swapchainImage, frame.swapchainExtent);
            ae::vk::transitionImage(cmd, frame.swapchainImage, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                                    VK_IMAGE_LAYOUT_PRESENT_SRC_KHR);
        }

        if (m_maxFrames != 0 && frame.frameNumber + 1 >= m_maxFrames) {
            requestQuit();
        }
    }

    void onShutdown() override {
        if (headless() && !m_screenshotPath.empty()) {
            ae::saveRenderTargetPng(vulkan(), m_scene, m_screenshotPath);
        }
        ae::log::info("Rendered {} frames", frameNumber());
    }

private:
    ae::RenderTarget m_scene;
    ae::TrianglePass m_triangle;
    ae::TrianglePass::Params m_params;
    uint64_t m_maxFrames = 0;
    std::filesystem::path m_screenshotPath;
    bool m_screenshotRequested = false;
};

bool parseArgs(int argc, char** argv, RuntimeOptions& out) {
    out.app.name = "AdventureRuntime";
    for (int i = 1; i < argc; ++i) {
        const std::string_view arg = argv[i];
        const bool hasValue = i + 1 < argc;
        if (arg == "--headless") {
            out.app.headless = true;
        } else if (arg == "--frames" && hasValue) {
            const std::string_view v = argv[++i];
            std::from_chars(v.data(), v.data() + v.size(), out.maxFrames);
        } else if (arg == "--screenshot" && hasValue) {
            out.screenshotPath = argv[++i];
        } else if (arg == "--no-vsync") {
            out.app.vsync = false;
        } else if (arg == "--validation") {
            out.app.validation = true;
        } else if (arg == "--no-validation") {
            out.app.validation = false;
        } else {
            ae::log::error("Unknown argument '{}'", arg);
            return false;
        }
    }
    return true;
}

}  // namespace

int main(int argc, char** argv) {
    RuntimeOptions options;
    if (!parseArgs(argc, argv, options)) {
        return 2;
    }
    RuntimeApp app(std::move(options));
    return app.run();
}
