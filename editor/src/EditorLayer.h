#pragma once

#include "ContentBrowser.h"
#include "ImGuiLayer.h"
#include "ShaderRebuilder.h"

#include <adventure/core/Application.h>
#include <adventure/render/MeshPass.h>
#include <adventure/render/RenderTarget.h>
#include <adventure/scene/DemoScene.h>

#include <imgui.h>

#include <filesystem>
#include <memory>
#include <vector>

namespace ae::editor {

enum class PlayState { Editing, Playing, Paused };

// AdventureEditor: the developer kit. A layer on an ordinary engine
// Application: the scene renders into an offscreen target, shown in a
// dockable Viewport panel and surrounded by tools.
class EditorLayer final : public Layer {
public:
    explicit EditorLayer(std::filesystem::path projectDir);

    bool onAttach() override;
    void onDetach() override;
    bool onEvent(const SDL_Event& event) override;
    void onFixedUpdate(float dt) override;
    void onUpdate(const FrameContext& frame) override;
    void onRender(FrameContext& frame) override;
    void onSwapchainRecreated() override;

private:
    void buildUi(const FrameContext& frame);
    void setupDefaultLayout(unsigned int dockspaceId);
    void drawMenuBar();
    void drawToolbar();
    void drawViewport();
    void drawLightIcons(const ImVec2& imageMin, const ImVec2& imageSize);
    void drawLightInspector(Light& light);
    void drawHierarchy();
    void drawInspector();
    void drawConsole();
    void drawStats(const FrameContext& frame);

    void resizeViewportIfNeeded();
    void updateCamera(float dt);
    void startCameraLook(float x, float y);
    void stopCameraLook();
    void openAsset(const std::filesystem::path& path);
    void setPlayState(PlayState next);

    std::filesystem::path m_projectDir;
    ImGuiLayer m_imgui;
    ContentBrowser m_contentBrowser;
    ShaderRebuilder m_shaderRebuilder;

    // Scene rendered into the Viewport panel.
    std::unique_ptr<RenderTarget> m_viewportTarget = std::make_unique<RenderTarget>();
    VkDescriptorSet m_viewportTexture = VK_NULL_HANDLE;
    VkExtent2D m_requestedViewportExtent{1280, 720};
    MeshPass m_meshPass;
    DemoScene m_scene;
    std::vector<DrawItem> m_drawList;

    // Play mode works on the live objects; Stop restores this snapshot.
    PlayState m_playState = PlayState::Editing;
    std::vector<SceneObject> m_editSnapshot;
    std::vector<Light> m_editLightSnapshot;
    // What the Inspector shows: an object, a light, or nothing. At most one is >= 0.
    int m_selected = 1;
    int m_selectedLight = -1;

    // Viewport camera: fly while the right mouse button is held over the viewport.
    bool m_viewportHovered = false;
    bool m_viewportFocused = false;
    bool m_cameraLooking = false;
    ImVec2 m_lookStartCursor{0.0f, 0.0f};  // where the cursor goes back to when flying ends

    bool m_showHierarchy = true;
    bool m_showInspector = true;
    bool m_showContent = true;
    bool m_showConsole = true;
    bool m_showStats = true;
    bool m_showDemo = false;
    bool m_showLightIcons = true;
    bool m_resetLayout = false;
    bool m_autoScrollConsole = true;
    float m_fpsSmoothed = 0.0f;
};

}  // namespace ae::editor
