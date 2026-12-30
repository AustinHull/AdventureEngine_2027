#pragma once

#include "AudioPreview.h"
#include "ContentBrowser.h"
#include "ImGuiLayer.h"
#include "Preferences.h"
#include "ShaderRebuilder.h"
#include "Thumbnails.h"

#include <adventure/assets/AssetDatabase.h>
#include <adventure/core/Application.h>
#include <adventure/core/Project.h>
#include <adventure/core/UndoStack.h>
#include <adventure/render/PickingPass.h>
#include <adventure/render/RenderTarget.h>
#include <adventure/scene/FlyCamera.h>
#include <adventure/scene/Scene.h>
#include <adventure/scene/SceneRenderer.h>

#include <glm/vec2.hpp>
#include <imgui.h>
// ImGuizmo's header uses ImGui types without including imgui.h itself.
#include <ImGuizmo.h>

#include <filesystem>
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace ae::editor {

enum class PlayState { Editing, Playing, Paused };

// AdventureEditor: the developer kit. A layer on an ordinary engine
// Application: the scene renders into an offscreen target, shown in a
// dockable Viewport panel and surrounded by tools.
//
// The code is split in three files: EditorLayer.cpp (lifecycle, menus, panels,
// undo, scene files) and EditorViewport.cpp (the Viewport: camera controls,
// gizmos, picking, icons) and EditorAssets.cpp (asset Inspector, dropping
// assets into the scene).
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
    void drawEntityNode(Entity entity);
    void handleEntityDrop(Entity target);
    void drawAddEntityMenu(Entity parent);
    bool drawComponents(Entity entity);  // true if something changed this frame
    void drawConsole();
    void drawStats(const FrameContext& frame);
    void drawHistory();
    void drawPreferences();
    void drawProjectSettings();
    void drawSceneDialogs();

    void resizeViewportIfNeeded();

    // --- EditorAssets.cpp ---------------------------------------------------
    bool drawAssetField(const char* label, AssetRef& ref, AssetType type);
    void drawAssetInspector();
    void drawAssetDialogs();
    void openAsset(uint64_t id, const std::filesystem::path& path);
    // Puts a model or a texture (as a sprite) in the scene.
    void addAssetToScene(uint64_t id, const glm::vec3& position);
    int countUses(uint64_t asset) const;  // entities in this scene that refer to it

    void setPlayState(PlayState next);
    void applyPreferences();

    // Selection is by EntityInfo::id, which survives undo and reloading.
    // select() takes effect at the start of the next frame, so a value being
    // typed for the old entity is still applied to it. Static scenery can't
    // be selected.
    void select(uint64_t id) {
        m_nextSelection = id;
        m_selectedAsset = 0;
    }
    void select(Entity entity) { select(entity == kNoEntity ? 0 : m_scene.info(entity).id); }
    void applySelection();
    Entity selected() const;  // kNoEntity if nothing is

    // Undo: every change to the scene is recorded through these, as text from
    // SceneSerializer, by entity ID. Nothing is recorded in play mode (Stop
    // restores the scene anyway).
    bool canRecord() const { return m_playState == PlayState::Editing; }
    void recordEntityEdit(uint64_t id, const std::string& before, const std::string& what);
    void recordCreated(Entity entity, const std::string& what);
    void deleteEntity(Entity entity);
    void duplicateEntity(Entity entity);
    void moveEntity(Entity entity, Entity parent, int index);
    void undo();
    void redo();

    // One Inspector edit, from its first change until the widget is let go:
    // a two-second drag is one undo step.
    struct EditSession {
        bool open = false;
        uint64_t entity = 0;  // 0 = the environment
        std::string before;
        SceneEnvironment environmentBefore;
        std::string what;
        unsigned int widget = 0;
    };
    void trackEdit(bool changed, uint64_t entity, const std::string& before, const SceneEnvironment& environmentBefore,
                   const std::string& what);
    void finishEdit();

    // Scene files. Anything that would lose unsaved changes goes through
    // confirmUnsaved(), which asks first.
    void newScene();
    bool openScene(const std::filesystem::path& path);
    void saveScene();
    bool saveSceneTo(const std::filesystem::path& path);
    void setScene(Scene scene, const std::filesystem::path& path);
    void confirmUnsaved(std::function<void()> action);
    void updateTitle();
    std::vector<std::string> findAssets(bool (*accept)(const std::filesystem::path&)) const;

    // --- EditorViewport.cpp: the Viewport panel -----------------------------
    void drawViewport();
    void drawViewportToolbar(const ImVec2& origin);
    void drawIcons(const ImVec2& imageMin, const ImVec2& imageSize);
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
    AssetDatabase m_assets;
    Thumbnails m_thumbnails;
    AudioPreview m_audio;
    SceneRenderer m_renderer;
    Scene m_scene;
    FlyCamera m_camera;  // the editor's own view, not part of the scene
    std::filesystem::path m_scenePath;  // empty until the scene is saved somewhere
    std::string m_title;

    // Play mode changes the live scene; Stop loads this back.
    PlayState m_playState = PlayState::Editing;
    std::string m_playSnapshot;

    uint64_t m_selection = 0;  // 0 = nothing
    uint64_t m_nextSelection = 0;
    EditSession m_edit;
    // The asset the Inspector shows instead of the selected entity; 0 = none.
    uint64_t m_selectedAsset = 0;
    uint64_t m_settingsAsset = 0;  // whose settings are being edited below
    ImportSettings m_settings;
    uint64_t m_dialogAsset = 0;    // being renamed or deleted
    bool m_openRenameDialog = false;
    bool m_openDeleteDialog = false;
    char m_renameBuffer[128] = {};
    std::string m_dialogError;
    std::string m_gizmoBefore;  // the entity when the current gizmo drag began
    std::function<void()> m_afterUi;  // a change to make once the panels are drawn
    char m_nameBuffer[256] = {};
    uint64_t m_nameBufferEntity = 0;

    // Dialogs.
    std::function<void()> m_pendingAction;  // waiting for an answer about unsaved changes
    bool m_openUnsavedDialog = false;
    bool m_openSaveAsDialog = false;
    bool m_openOpenDialog = false;
    bool m_quitConfirmed = false;
    char m_saveAsBuffer[128] = {};
    std::vector<std::string> m_assetList;  // refreshed when a list of assets opens

    // Viewport state.
    bool m_viewportHovered = false;
    bool m_viewportFocused = false;
    bool m_iconHovered = false;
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
