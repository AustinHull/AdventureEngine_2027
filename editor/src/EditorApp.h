#pragma once

#include "ContentBrowser.h"
#include "ImGuiLayer.h"

#include <adventure/core/Application.h>
#include <adventure/render/RenderTarget.h>
#include <adventure/render/TrianglePass.h>

#include <filesystem>

namespace ae::editor {

enum class PlayState { Editing, Playing, Paused };

// AdventureEditor: the developer kit. It is an ordinary engine Application
// whose scene renders into an offscreen target, shown in a dockable Viewport
// panel and surrounded by tools.
class EditorApp final : public Application {
public:
    EditorApp(ApplicationDesc desc, std::filesystem::path projectDir);

protected:
    bool onInit() override;
    void onShutdown() override;
    void onEvent(const SDL_Event& event) override;
    void onUpdate(const FrameContext& frame) override;
    void onRender(FrameContext& frame) override;
    void onSwapchainRecreated() override;

private:
    void buildUi(const FrameContext& frame);
    void setupDefaultLayout(unsigned int dockspaceId);
    void drawMenuBar();
    void drawToolbar();
    void drawViewport();
    void drawHierarchy();
    void drawInspector();
    void drawConsole();
    void drawStats(const FrameContext& frame);

    void resizeViewportIfNeeded();

    std::filesystem::path m_projectDir;
    ImGuiLayer m_imgui;
    ContentBrowser m_contentBrowser;

    // Scene rendered into the Viewport panel.
    RenderTarget m_viewportTarget;
    VkDescriptorSet m_viewportTexture = VK_NULL_HANDLE;
    VkExtent2D m_requestedViewportExtent{1280, 720};
    TrianglePass m_triangle;
    TrianglePass::Params m_params;

    // Stand-in for real scene state until the ECS lands (milestone 6).
    PlayState m_playState = PlayState::Editing;
    float m_spinSpeed = 0.8f;  // radians/second while playing
    float m_editRotation = 0.0f;

    bool m_showHierarchy = true;
    bool m_showInspector = true;
    bool m_showContent = true;
    bool m_showConsole = true;
    bool m_showStats = true;
    bool m_showDemo = false;
    bool m_resetLayout = false;
    bool m_autoScrollConsole = true;
    float m_fpsSmoothed = 0.0f;
};

}  // namespace ae::editor
