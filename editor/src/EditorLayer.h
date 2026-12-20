#pragma once

#include "ContentBrowser.h"
#include "ImGuiLayer.h"
#include "Preferences.h"
#include "ShaderRebuilder.h"

#include <adventure/core/Application.h>
#include <adventure/core/Project.h>
#include <adventure/core/UndoStack.h>
#include <adventure/render/MeshPass.h>
#include <adventure/render/PickingPass.h>
#include <adventure/render/RenderTarget.h>
#include <adventure/scene/DemoScene.h>

#include <glm/vec2.hpp>
#include <imgui.h>
// ImGuizmo's header uses ImGui types without including imgui.h itself.
#include <ImGuizmo.h>

#include <filesystem>
#include <memory>
#include <string>
#include <vector>

namespace ae::editor {

enum class PlayState { Editing, Playing, Paused };

// The scene settings that aren't an object or a light.
struct Environment {
    float ambient = 0.0f;
    glm::vec4 clearColor{0.0f};
    bool operator==(const Environment&) const = default;
};

// AdventureEditor: the developer kit. A layer on an ordinary engine
// Application: the scene renders into an offscreen target, shown in a
// dockable Viewport panel and surrounded by tools.
//
// The code is split in two files: EditorLayer.cpp (lifecycle, menus, panels,
// undo) and EditorViewport.cpp (the Viewport: camera controls, gizmos,
// picking, light icons).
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
    // --- EditorLayer.cpp: panels -------------------------------------------
    void buildUi(const FrameContext& frame);
    void handleShortcuts();
    void setupDefaultLayout(unsigned int dockspaceId);
    void drawMenuBar();
    void drawToolbar();
    void drawHierarchy();
    void drawInspector();
    void drawLightInspector(int index);
    void drawConsole();
    void drawStats(const FrameContext& frame);
    void drawHistory();
    void drawPreferences();
    void drawProjectSettings();

    void resizeViewportIfNeeded();
    void openAsset(const std::filesystem::path& path);
    void setPlayState(PlayState next);
    void applyPreferences();
    void selectObject(int index);
    void selectLight(int index);

    // Undo: every change to the scene goes through these, which record a
    // command holding the old and new value. Nothing is recorded in play mode
    // (Stop restores the scene anyway).
    bool canRecord() const { return m_playState == PlayState::Editing; }
    void recordObjectEdit(int index, const SceneObject& before, const std::string& what);
    void recordLightEdit(int index, const Light& before, const std::string& what);
    void recordEnvironmentEdit(const Environment& before);
    void addLight(Light light);
    void deleteLight(int index);
    void undo();
    void redo();

    // --- EditorViewport.cpp: the Viewport panel -----------------------------
    void drawViewport();
    void drawViewportToolbar(const ImVec2& origin);
    void drawLightIcons(const ImVec2& imageMin, const ImVec2& imageSize);
    void drawSelectionBox(const ImVec2& imageMin, const ImVec2& imageSize);
    void drawGizmo(const ImVec2& imageMin, const ImVec2& imageSize);
    void handleViewportMouse(const ImVec2& imageMin, const ImVec2& imageSize);
    void updateCamera(float dt);
    void startCameraLook(float x, float y);
    void stopCameraLook();
    void focusSelection();
    glm::vec3 orbitPivot() const;
    void processPickResult(const FrameContext& frame);

    std::filesystem::path m_projectDir;
    ProjectSettings m_project;
    Preferences m_prefs;
    std::filesystem::path m_prefsPath;
    bool m_prefsDirty = false;
    ImGuiLayer m_imgui;
    ContentBrowser m_contentBrowser;
    ShaderRebuilder m_shaderRebuilder;
    UndoStack m_undo;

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

    // Values from when the current Inspector edit or gizmo drag began.
    SceneObject m_editBeforeObject;
    Light m_editBeforeLight;
    Environment m_editBeforeEnvironment;
    std::string m_editWhat;

    // Viewport state.
    bool m_viewportHovered = false;
    bool m_viewportFocused = false;
    bool m_lightIconHovered = false;
    bool m_cameraLooking = false;             // right mouse: fly
    bool m_orbiting = false;                  // Alt + left mouse: orbit
    bool m_panning = false;                   // middle mouse: pan
    ImVec2 m_lookStartCursor{0.0f, 0.0f};     // where the cursor goes back to when flying ends
    float m_speedMessageTimer = 0.0f;         // shows "Fly speed" after a scroll while flying

    // Gizmo.
    ImGuizmo::OPERATION m_gizmoOp = ImGuizmo::TRANSLATE;
    ImGuizmo::MODE m_gizmoMode = ImGuizmo::WORLD;
    bool m_gizmoWasUsing = false;

    // Picking: a click asks for the object under the mouse; the answer comes
    // back kFramesInFlight frames later (see PickingPass).
    PickingPass m_picking;
    bool m_pickRequested = false;
    glm::ivec2 m_pickPixel{0};
    bool m_pickWaiting = false;
    uint32_t m_pickSlot = 0;
    uint64_t m_pickFrame = 0;

    bool m_showHierarchy = true;
    bool m_showInspector = true;
    bool m_showContent = true;
    bool m_showConsole = true;
    bool m_showStats = true;
    bool m_showHistory = false;
    bool m_showPreferences = false;
    bool m_showProjectSettings = false;
    bool m_showDemo = false;
    bool m_resetLayout = false;
    bool m_autoScrollConsole = true;
    float m_fpsSmoothed = 0.0f;
    char m_projectNameBuffer[128] = {};
};

}  // namespace ae::editor
