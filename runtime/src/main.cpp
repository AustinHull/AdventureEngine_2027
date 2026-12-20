// AdventureRuntime: the player that runs a game built with the engine.
//
// It runs one of the built-in samples, chosen with --game:
//   demo3d         the 3D demo scene: textured, lit crates on a grid (default)
//   gem-arena      a small 2D game: collect gems, avoid slimes
//   sprite-stress  thousands of sprites through one SpriteBatch (--sprites N)
// Later it will load a packaged project (scenes, assets, scripts) exported
// from the editor.
//
// Controls: hold the right mouse button to look; WASD move, Q/E down/up, Shift fast.
//           Gamepad: left stick move, right stick look, triggers down/up, stick click fast.
//           F12 saves screenshot.png; Esc quits.
//
// Usage:
//   AdventureRuntime [--project <dir>] [--game demo3d|gem-arena|sprite-stress] [--sprites N]
//   (the project's project.ini picks the game, window size and update rate
//   unless the command line says otherwise)
//   AdventureRuntime --headless --frames 60 --screenshot out.png
//   AdventureRuntime --no-vsync --validation | --no-validation

#include <adventure/core/Application.h>
#include <adventure/core/Log.h>
#include <adventure/core/Project.h>
#include <adventure/render/MeshPass.h>
#include <adventure/render/RenderTarget.h>
#include <adventure/render/Screenshot.h>
#include <adventure/render/VkUtils.h>
#include <adventure/scene/DemoScene.h>

#include "GemArenaLayer.h"
#include "SpriteStressLayer.h"

#include <SDL3/SDL.h>
#include <SDL3/SDL_main.h>

#include <charconv>
#include <filesystem>
#include <string>
#include <string_view>

namespace {

struct RuntimeOptions {
    ae::ApplicationDesc app;
    uint64_t maxFrames = 0;  // 0 = run until closed
    std::filesystem::path screenshotPath;
    std::filesystem::path projectDir;  // empty: the chosen game's sample project
    std::string game;  // empty: the project's (project.ini), else demo3d
    bool vsyncForcedOff = false;
    uint32_t sprites = 20000;
};

// The game: the demo scene, a fly camera, and presenting to the window.
// Gameplay (the spinning crates) runs in onFixedUpdate at a fixed 60 Hz; the
// camera runs in onUpdate every frame so it stays responsive at any FPS.
class GameLayer final : public ae::Layer {
public:
    explicit GameLayer(const RuntimeOptions& options)
        : Layer("Game"),
          m_maxFrames(options.maxFrames),
          m_screenshotPath(options.screenshotPath),
          m_projectDir(options.projectDir) {}

    bool onAttach() override {
        if (app().headless() && m_maxFrames == 0) {
            m_maxFrames = 1;  // headless always terminates
        }
        if (!m_target.create(app().vulkan(), app().outputExtent()) || !m_meshPass.init(app().vulkan())) {
            return false;
        }
        return m_scene.init(app().vulkan(), m_meshPass, m_projectDir);
    }

    void onDetach() override {
        if (app().headless() && !m_screenshotPath.empty()) {
            ae::saveRenderTargetPng(app().vulkan(), m_target, m_screenshotPath);
        }
        ae::log::info("Rendered {} frames", app().frameNumber());
        m_scene.destroy();
        m_meshPass.destroy();
        m_target.destroy();
    }

    void onSwapchainRecreated() override { m_target.create(app().vulkan(), app().outputExtent()); }

    bool onEvent(const SDL_Event& event) override {
        // Look around while the right mouse button is held: relative mode
        // hides the cursor and reports raw movement.
        if (event.type == SDL_EVENT_MOUSE_BUTTON_DOWN && event.button.button == SDL_BUTTON_RIGHT) {
            SDL_SetWindowRelativeMouseMode(app().window()->handle(), true);
            return true;
        }
        if (event.type == SDL_EVENT_MOUSE_BUTTON_UP && event.button.button == SDL_BUTTON_RIGHT) {
            SDL_SetWindowRelativeMouseMode(app().window()->handle(), false);
            return true;
        }
        return false;
    }

    void onFixedUpdate(float dt) override { m_scene.update(dt); }

    void onUpdate(const ae::FrameContext& frame) override {
        const ae::Input& input = app().input();
        if (input.keyPressed(ae::Key::Escape)) {
            app().requestQuit();
        }
        if (input.keyPressed(ae::Key::F12)) {
            // The previous frame's image is still in the target.
            vkDeviceWaitIdle(app().vulkan().device);
            ae::saveRenderTargetPng(app().vulkan(), m_target,
                                    m_screenshotPath.empty() ? "screenshot.png" : m_screenshotPath);
        }
        m_meshPass.reloadShadersIfChanged(app().deferredDeletes());

        if (!app().headless()) {
            const bool looking = SDL_GetWindowRelativeMouseMode(app().window()->handle());
            m_scene.camera.update(frame.deltaTime, ae::readFlyCameraInput(input, {.mouse = looking}));
        }
    }

    void onRender(ae::FrameContext& frame) override {
        VkCommandBuffer cmd = frame.cmd;

        // Draw the scene into our offscreen target...
        m_scene.buildDrawList(m_drawList);
        const float aspect = static_cast<float>(m_target.extent.width) / static_cast<float>(m_target.extent.height);
        m_meshPass.record(cmd, frame.frameIndex, m_target, m_scene.view(aspect), m_drawList);

        if (frame.swapchainImage != VK_NULL_HANDLE) {
            // ...then copy it onto the swapchain image to present it.
            m_target.presentTo(cmd, frame.swapchainImage, frame.swapchainExtent);
        }

        if (m_maxFrames != 0 && frame.frameNumber + 1 >= m_maxFrames) {
            app().requestQuit();
        }
    }

private:
    ae::RenderTarget m_target;
    ae::MeshPass m_meshPass;
    ae::DemoScene m_scene;
    std::vector<ae::DrawItem> m_drawList;
    uint64_t m_maxFrames = 0;
    std::filesystem::path m_screenshotPath;
    std::filesystem::path m_projectDir;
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
        } else if (arg == "--game" && hasValue) {
            out.game = argv[++i];
        } else if (arg == "--sprites" && hasValue) {
            const std::string_view v = argv[++i];
            std::from_chars(v.data(), v.data() + v.size(), out.sprites);
        } else if (arg == "--no-vsync") {
            out.vsyncForcedOff = true;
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
    // Which project: --project, else the sample that goes with --game, else Sandbox.
    const std::filesystem::path samples = AE_SAMPLES_DIR;
    if (options.projectDir.empty()) {
        options.projectDir = (options.game == "gem-arena" || options.game == "sprite-stress") ? samples / "GemArena"
                                                                                                 : samples / "Sandbox";
    }
    // The project's settings: which game, window size, v-sync, update rate.
    // Command-line flags win over them.
    ae::ProjectSettings project;
    std::string error;
    if (!project.load(options.projectDir, error)) {
        ae::log::warn("{}: {} (using defaults)", ae::ProjectSettings::kFileName, error);
    }
    if (options.game.empty()) {
        options.game = project.game;
    }
    options.app.name = project.name;
    options.app.width = project.windowWidth;
    options.app.height = project.windowHeight;
    options.app.vsync = project.vsync && !options.vsyncForcedOff;
    options.app.fixedTimestep = project.fixedTimestep();

    ae::Application app(options.app);
    if (options.game == "demo3d") {
        app.pushLayer(std::make_unique<GameLayer>(options));
    } else if (options.game == "gem-arena") {
        app.pushLayer(std::make_unique<gem_arena::GemArenaLayer>(gem_arena::GemArenaLayer::Options{
            .projectDir = options.projectDir,
            .maxFrames = options.maxFrames,
            .screenshotPath = options.screenshotPath,
        }));
    } else if (options.game == "sprite-stress") {
        app.pushLayer(std::make_unique<SpriteStressLayer>(options.projectDir, options.sprites, options.maxFrames,
                                                          options.screenshotPath));
    } else {
        ae::log::error("Unknown game '{}' (try demo3d, gem-arena or sprite-stress)", options.game);
        return 2;
    }
    return app.run();
}
