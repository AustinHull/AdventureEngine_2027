// AdventureRuntime: the player that runs a game built with the engine.
//
// It runs one of the built-in samples, chosen with --game:
//   scene          the project's startup scene (default)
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
//   AdventureRuntime [--project <dir>] [--game scene|gem-arena|sprite-stress] [--sprites N]
//                    [--scene scenes/other.scene.json]
//   (the project's project.ini picks the game, window size and update rate
//   unless the command line says otherwise)
//   AdventureRuntime --headless --frames 60 --screenshot out.png
//   AdventureRuntime --no-vsync --validation | --no-validation

#include <adventure/core/Application.h>
#include <adventure/core/Log.h>
#include <adventure/core/Project.h>
#include <adventure/render/RenderTarget.h>
#include <adventure/render/Screenshot.h>
#include <adventure/render/VkUtils.h>
#include <adventure/scene/FlyCamera.h>
#include <adventure/scene/SceneRenderer.h>
#include <adventure/scene/SceneSerializer.h>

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
    std::string game;   // empty: the project's (project.ini)
    std::string scene;  // empty: the project's startup scene; relative to assets/
    bool vsyncForcedOff = false;
    uint32_t sprites = 20000;
};

// Plays a scene file: loads it, steps its systems at the fixed rate and draws
// it through its primary camera. Flying (right mouse, WASD or a gamepad)
// takes over from the scene's camera, to look around while developing.
class GameLayer final : public ae::Layer {
public:
    explicit GameLayer(const RuntimeOptions& options)
        : Layer("Game"),
          m_maxFrames(options.maxFrames),
          m_screenshotPath(options.screenshotPath),
          m_projectDir(options.projectDir),
          m_scenePath(options.scene) {}

    bool onAttach() override {
        if (app().headless() && m_maxFrames == 0) {
            m_maxFrames = 1;  // headless always terminates
        }
        if (m_scenePath.empty()) {
            ae::log::error("This project has no startup scene: set 'scene' in {}", ae::ProjectSettings::kFileName);
            return false;
        }
        std::string error;
        if (!ae::loadScene(m_scene, m_projectDir / "assets" / m_scenePath, error)) {
            ae::log::error("Could not load {}: {}", (m_projectDir / "assets" / m_scenePath).string(), error);
            return false;
        }
        if (m_scene.primaryCamera() == ae::kNoEntity) {
            ae::log::warn("The scene has no camera; using a default view");
            m_flying = true;
        }
        // Imports happen as things are first drawn, before the frame continues,
        // so what's on screen never depends on how fast they are.
        m_assets.open(m_projectDir, {.background = false, .writeMeta = false});
        return m_target.create(app().vulkan(), app().outputExtent()) && m_renderer.init(app().vulkan(), m_assets);
    }

    void onDetach() override {
        if (app().headless() && !m_screenshotPath.empty()) {
            ae::saveRenderTargetPng(app().vulkan(), m_target, m_screenshotPath);
        }
        ae::log::info("Rendered {} frames", app().frameNumber());
        m_renderer.destroy();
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
        m_renderer.update(app().deferredDeletes());

        if (!app().headless()) {
            const bool looking = SDL_GetWindowRelativeMouseMode(app().window()->handle());
            const ae::FlyCameraInput fly = ae::readFlyCameraInput(input, {.mouse = looking});
            if (!m_flying && (fly.move != glm::vec3(0.0f) || fly.lookDelta != glm::vec2(0.0f) ||
                              fly.lookRate != glm::vec2(0.0f))) {
                startFlying();
            }
            if (m_flying) {
                m_flyCamera.update(frame.deltaTime, fly);
            }
        }
    }

    void onRender(ae::FrameContext& frame) override {
        VkCommandBuffer cmd = frame.cmd;

        // Draw the scene into our offscreen target...
        const float aspect = static_cast<float>(m_target.extent.width) / static_cast<float>(m_target.extent.height);
        m_renderer.record(cmd, frame.frameIndex, m_target, m_scene,
                          m_flying ? ae::SceneCamera::fromFlyCamera(m_flyCamera, aspect)
                                   : ae::SceneCamera::fromEntity(m_scene, m_scene.primaryCamera(), aspect));

        if (frame.swapchainImage != VK_NULL_HANDLE) {
            // ...then copy it onto the swapchain image to present it.
            m_target.presentTo(cmd, frame.swapchainImage, frame.swapchainExtent);
        }

        if (m_maxFrames != 0 && frame.frameNumber + 1 >= m_maxFrames) {
            app().requestQuit();
        }
    }

private:
    // Continue from where the scene's camera is looking.
    void startFlying() {
        const ae::Entity camera = m_scene.primaryCamera();
        const glm::mat4 world = m_scene.worldMatrix(camera);
        m_flyCamera.position = glm::vec3(world[3]);
        m_flyCamera.lookAt(m_flyCamera.position - glm::vec3(world[2]));
        m_flyCamera.fovY = m_scene.registry().get<ae::CameraComponent>(camera).fovY;
        m_flying = true;
    }

    ae::RenderTarget m_target;
    ae::AssetDatabase m_assets;
    ae::SceneRenderer m_renderer;
    ae::Scene m_scene;
    ae::FlyCamera m_flyCamera;
    bool m_flying = false;
    uint64_t m_maxFrames = 0;
    std::filesystem::path m_screenshotPath;
    std::filesystem::path m_projectDir;
    std::string m_scenePath;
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
        } else if (arg == "--scene" && hasValue) {
            out.scene = argv[++i];
            out.game = "scene";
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
    if (options.game == "demo3d") {
        options.game = "scene";  // its old name
    }
    if (options.scene.empty()) {
        options.scene = project.scene;
    }
    options.app.name = project.name;
    options.app.width = project.windowWidth;
    options.app.height = project.windowHeight;
    options.app.vsync = project.vsync && !options.vsyncForcedOff;
    options.app.fixedTimestep = project.fixedTimestep();

    ae::Application app(options.app);
    if (options.game == "scene") {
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
        ae::log::error("Unknown game '{}' (try scene, gem-arena or sprite-stress)", options.game);
        return 2;
    }
    return app.run();
}
