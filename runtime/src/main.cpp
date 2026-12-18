// AdventureRuntime: the player that runs a game built with the engine.
//
// Right now it renders the demo scene (textured, lit crates on a grid). Later
// it will load a packaged project (scenes, assets, scripts) exported from the
// editor.
//
// Controls: hold the right mouse button to look; WASD move, Q/E down/up, Shift fast.
//           F12 saves screenshot.png; Esc quits.
//
// Usage:
//   AdventureRuntime [--project <dir>]
//   AdventureRuntime --headless --frames 60 --screenshot out.png
//   AdventureRuntime --no-vsync --validation | --no-validation

#include <adventure/core/Application.h>
#include <adventure/core/Log.h>
#include <adventure/render/MeshPass.h>
#include <adventure/render/RenderTarget.h>
#include <adventure/render/Screenshot.h>
#include <adventure/render/VkUtils.h>
#include <adventure/scene/DemoScene.h>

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
    std::filesystem::path projectDir = AE_DEFAULT_PROJECT_DIR;
};

class RuntimeApp final : public ae::Application {
public:
    explicit RuntimeApp(RuntimeOptions options)
        : Application(options.app),
          m_maxFrames(options.maxFrames),
          m_screenshotPath(std::move(options.screenshotPath)),
          m_projectDir(std::move(options.projectDir)) {
        if (headless() && m_maxFrames == 0) {
            m_maxFrames = 1;  // headless always terminates
        }
    }

protected:
    bool onInit() override {
        if (!m_target.create(vulkan(), outputExtent()) || !m_meshPass.init(vulkan())) {
            return false;
        }
        return m_scene.init(vulkan(), m_meshPass, m_projectDir);
    }

    void onSwapchainRecreated() override { m_target.create(vulkan(), outputExtent()); }

    void onEvent(const SDL_Event& event) override {
        if (event.type == SDL_EVENT_KEY_DOWN) {
            if (event.key.key == SDLK_ESCAPE) {
                requestQuit();
            } else if (event.key.key == SDLK_F12) {
                m_screenshotRequested = true;
            }
        } else if (event.type == SDL_EVENT_MOUSE_BUTTON_DOWN && event.button.button == SDL_BUTTON_RIGHT) {
            SDL_SetWindowRelativeMouseMode(window()->handle(), true);  // hide cursor, report raw motion
        } else if (event.type == SDL_EVENT_MOUSE_BUTTON_UP && event.button.button == SDL_BUTTON_RIGHT) {
            SDL_SetWindowRelativeMouseMode(window()->handle(), false);
        }
    }

    void onUpdate(const ae::FrameContext& frame) override {
        if (m_screenshotRequested) {
            // The previous frame's image is still in the target.
            vkDeviceWaitIdle(vulkan().device);
            ae::saveRenderTargetPng(vulkan(), m_target, m_screenshotPath.empty() ? "screenshot.png" : m_screenshotPath);
            m_screenshotRequested = false;
        }
        m_meshPass.reloadShadersIfChanged(deferredDeletes());

        if (!headless()) {
            ae::FlyCameraInput input = ae::readFlyCameraKeys();
            float dx = 0.0f;
            float dy = 0.0f;
            SDL_GetRelativeMouseState(&dx, &dy);  // always read, so motion doesn't pile up
            if (SDL_GetWindowRelativeMouseMode(window()->handle())) {
                input.lookDelta = {dx, dy};
            }
            m_scene.camera.update(frame.deltaTime, input);
        }
        // Headless runs use a fixed timestep so screenshots are reproducible.
        m_scene.update(headless() ? 1.0f / 60.0f : frame.deltaTime);
    }

    void onRender(ae::FrameContext& frame) override {
        VkCommandBuffer cmd = frame.cmd;

        // Draw the scene into our offscreen target...
        m_scene.buildDrawList(m_drawList);
        const float aspect = static_cast<float>(m_target.extent.width) / static_cast<float>(m_target.extent.height);
        m_meshPass.record(cmd, frame.frameIndex, m_target, m_scene.view(aspect), m_drawList);

        if (frame.swapchainImage != VK_NULL_HANDLE) {
            // ...then copy it onto the swapchain image and present it.
            m_target.transition(cmd, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);
            ae::vk::transitionImage(cmd, frame.swapchainImage, VK_IMAGE_LAYOUT_UNDEFINED,
                                    VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
            ae::vk::blitImage(cmd, m_target.image, m_target.extent, frame.swapchainImage, frame.swapchainExtent);
            ae::vk::transitionImage(cmd, frame.swapchainImage, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                                    VK_IMAGE_LAYOUT_PRESENT_SRC_KHR);
        }

        if (m_maxFrames != 0 && frame.frameNumber + 1 >= m_maxFrames) {
            requestQuit();
        }
    }

    void onShutdown() override {
        if (headless() && !m_screenshotPath.empty()) {
            ae::saveRenderTargetPng(vulkan(), m_target, m_screenshotPath);
        }
        ae::log::info("Rendered {} frames", frameNumber());
        m_scene.destroy();
        m_meshPass.destroy();
        m_target.destroy();
    }

private:
    ae::RenderTarget m_target;
    ae::MeshPass m_meshPass;
    ae::DemoScene m_scene;
    std::vector<ae::DrawItem> m_drawList;
    uint64_t m_maxFrames = 0;
    std::filesystem::path m_screenshotPath;
    std::filesystem::path m_projectDir;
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
        } else if (arg == "--project" && hasValue) {
            out.projectDir = argv[++i];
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
