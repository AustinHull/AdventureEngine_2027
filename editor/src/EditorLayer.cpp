#include "EditorLayer.h"

#include <adventure/core/Log.h>
#include <adventure/core/Paths.h>
#include <adventure/core/Profile.h>
#include <adventure/render/Screenshot.h>
#include <adventure/render/VkUtils.h>

#include <SDL3/SDL.h>
#include <imgui.h>
#include <imgui_internal.h>  // DockBuilder API for the default layout

#include <algorithm>
#include <cctype>
#include <cstring>
#include <string>

namespace ae::editor {
namespace {

constexpr const char* kViewport = "Viewport";
constexpr const char* kHierarchy = "Scene Hierarchy";
constexpr const char* kInspector = "Inspector";
constexpr const char* kContent = "Content Browser";
constexpr const char* kConsole = "Console";
constexpr const char* kStats = "Stats";
constexpr const char* kHistory = "History";

ImVec4 colorFor(log::Level level) {
    switch (level) {
        case log::Level::Trace: return {0.55f, 0.55f, 0.60f, 1.0f};
        case log::Level::Info: return {0.85f, 0.87f, 0.90f, 1.0f};
        case log::Level::Warn: return {1.00f, 0.80f, 0.30f, 1.0f};
        case log::Level::Error: return {1.00f, 0.40f, 0.40f, 1.0f};
    }
    return {1, 1, 1, 1};
}

bool isImage(const std::filesystem::path& path) {
    std::string ext = path.extension().string();
    std::transform(ext.begin(), ext.end(), ext.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return ext == ".png" || ext == ".jpg" || ext == ".jpeg" || ext == ".tga" || ext == ".bmp" || ext == ".ktx2";
}

std::string textureLabel(const DemoScene::SceneTexture& t) {
    return t.path.empty() ? std::string("<missing texture>") : t.path.filename().string();
}

// Undo for ImGui widgets. Call right after a widget that edits part of a
// value, passing the value as it was at the start of this frame:
//  - when the widget becomes active (click or start of a drag), remember that
//    starting value;
//  - when it's released after changing something, return true, and the
//    caller records one undo step from the remembered value to the current one.
// So dragging a slider for two seconds is one undo step, not 120.
template <typename T>
bool editFinished(T& before, const T& frameStart) {
    if (ImGui::IsItemActivated()) {
        before = frameStart;
    }
    return ImGui::IsItemDeactivatedAfterEdit();
}

}  // namespace

EditorLayer::EditorLayer(std::filesystem::path projectDir) : Layer("Editor"), m_projectDir(std::move(projectDir)) {}

bool EditorLayer::onAttach() {
    if (app().headless() || app().window() == nullptr) {
        log::error("The editor needs a window; it cannot run headless.");
        return false;
    }

    std::string error;
    if (!m_project.load(m_projectDir, error)) {
        log::warn("project.ini: {} (using defaults)", error);
    }
    std::strncpy(m_projectNameBuffer, m_project.name.c_str(), sizeof(m_projectNameBuffer) - 1);
    m_prefsPath = Preferences::defaultPath();
    m_prefs.load(m_prefsPath);

    const std::string ini = (paths::executableDir() / "editor_layout.ini").string();
    m_resetLayout = !std::filesystem::exists(ini);  // first run: build the default layout
    if (!m_imgui.init(app().vulkan(), *app().window(), app().swapchain(), ini)) {
        return false;
    }

    // ImGui only samples the target after the scene pass has rendered it and moved
    // it to SHADER_READ_ONLY in the same frame, so no initial transition is needed.
    if (!m_viewportTarget->create(app().vulkan(), m_requestedViewportExtent)) {
        return false;
    }
    m_viewportTexture = m_imgui.addTexture(m_viewportTarget->view);

    if (!m_meshPass.init(app().vulkan()) || !m_scene.init(app().vulkan(), m_meshPass, m_projectDir) ||
        !m_picking.init(app().vulkan())) {
        return false;
    }
    applyPreferences();
    m_scene.camera.moveSpeed = m_prefs.flySpeed;

    m_contentBrowser.setRoot(m_projectDir / "assets");
    m_contentBrowser.onOpenFile = [this](const std::filesystem::path& path) { openAsset(path); };
    m_shaderRebuilder.init();

    app().window()->setTitle("AdventureEditor | " + m_project.name);
    log::info("Project: {} ({})", m_project.name, m_projectDir.string());
    log::info("Viewport: click to select, W/E/R to move/rotate/scale, right drag to fly, Shift+middle (or Alt+left) "
              "drag to orbit, middle drag to pan, wheel to zoom, F to focus. Ctrl+Z / Ctrl+Y undo and redo.");
    return true;
}

void EditorLayer::onDetach() {
    if (m_prefsDirty) {
        m_prefs.save(m_prefsPath);
    }
    m_imgui.removeTexture(m_viewportTexture);
    m_picking.destroy();
    m_scene.destroy();
    m_meshPass.destroy();
    m_viewportTarget.reset();
    m_imgui.shutdown();
}

bool EditorLayer::onEvent(const SDL_Event& event) {
    m_imgui.processEvent(event);

    if (event.type == SDL_EVENT_DROP_FILE && event.drop.data != nullptr) {
        m_contentBrowser.importFile(std::filesystem::path(reinterpret_cast<const char8_t*>(event.drop.data)));
    }

    // Start flying when the right button goes down over the viewport; stop on
    // release, or if another window takes focus mid-flight.
    if (event.type == SDL_EVENT_MOUSE_BUTTON_DOWN && event.button.button == SDL_BUTTON_RIGHT && m_viewportHovered) {
        startCameraLook(event.button.x, event.button.y);
    } else if (m_cameraLooking && ((event.type == SDL_EVENT_MOUSE_BUTTON_UP && event.button.button == SDL_BUTTON_RIGHT) ||
                                   event.type == SDL_EVENT_WINDOW_FOCUS_LOST)) {
        stopCameraLook();
    }
    return false;  // the editor is the only layer; nothing below it to protect
}

void EditorLayer::onSwapchainRecreated() {
    m_imgui.onSwapchainRecreated(2);
}

void EditorLayer::resizeViewportIfNeeded() {
    const VkExtent2D want = m_requestedViewportExtent;
    if (want.width == 0 || want.height == 0) {
        return;
    }
    if (want.width == m_viewportTarget->extent.width && want.height == m_viewportTarget->extent.height) {
        return;
    }

    // Frames in flight may still be drawing into, or sampling, the old target.
    // Hand it to the deletion queue instead of stalling the GPU.
    std::shared_ptr<RenderTarget> old(std::move(m_viewportTarget));
    app().deferredDeletes().push([this, old, texture = m_viewportTexture] {
        m_imgui.removeTexture(texture);
        old->destroy();
    });

    m_viewportTarget = std::make_unique<RenderTarget>();
    m_viewportTarget->create(app().vulkan(), want);
    m_viewportTexture = m_imgui.addTexture(m_viewportTarget->view);
}

void EditorLayer::applyPreferences() {
    m_imgui.applyTheme(static_cast<int>(m_prefs.theme), m_prefs.uiScale);
    m_scene.camera.lookSensitivity = m_prefs.lookSensitivity;
    m_undo.setLimit(static_cast<size_t>(m_prefs.undoLimit));
}

void EditorLayer::selectObject(int index) {
    // Static scenery can't be selected, so it can't be edited either: every
    // way of selecting (clicks, the Hierarchy, undo) goes through here.
    if (index >= 0 && index < static_cast<int>(m_scene.objects.size()) &&
        m_scene.objects[static_cast<size_t>(index)].isStatic) {
        index = -1;
    }
    m_selected = index;
    m_selectedLight = -1;
}

void EditorLayer::selectLight(int index) {
    m_selectedLight = index;
    m_selected = -1;
}

// ---------------------------------------------------------------------------
// Undo
// ---------------------------------------------------------------------------

void EditorLayer::recordObjectEdit(int index, const SceneObject& before, const std::string& what) {
    const SceneObject& after = m_scene.objects[static_cast<size_t>(index)];
    if (!canRecord() || before == after) {
        return;
    }
    // Commands refer to objects by index. That stays valid because every
    // change to the object list also goes through the undo stack, so undoing
    // in order always finds the list as it was.
    m_undo.push(std::make_unique<ValueCommand<SceneObject>>(what, before, after, [this, index](const SceneObject& v) {
        m_scene.objects[static_cast<size_t>(index)] = v;
        selectObject(index);
    }));
}

void EditorLayer::recordLightEdit(int index, const Light& before, const std::string& what) {
    const Light& after = m_scene.lights[static_cast<size_t>(index)];
    if (!canRecord() || before == after) {
        return;
    }
    m_undo.push(std::make_unique<ValueCommand<Light>>(what, before, after, [this, index](const Light& v) {
        m_scene.lights[static_cast<size_t>(index)] = v;
        selectLight(index);
    }));
}

void EditorLayer::recordEnvironmentEdit(const Environment& before) {
    const Environment after{m_scene.ambient, m_scene.clearColor};
    if (!canRecord() || before == after) {
        return;
    }
    m_undo.push(std::make_unique<ValueCommand<Environment>>("Edit environment", before, after,
                                                            [this](const Environment& v) {
                                                                m_scene.ambient = v.ambient;
                                                                m_scene.clearColor = v.clearColor;
                                                            }));
}

void EditorLayer::addLight(Light light) {
    const int index = static_cast<int>(m_scene.lights.size());
    m_scene.lights.push_back(light);
    selectLight(index);
    if (!canRecord()) {
        return;
    }
    m_undo.push(std::make_unique<FunctionCommand>(
        "Add " + light.name,
        [this, index] {
            m_scene.lights.erase(m_scene.lights.begin() + index);
            selectLight(-1);
        },
        [this, index, light] {
            m_scene.lights.insert(m_scene.lights.begin() + index, light);
            selectLight(index);
        }));
}

void EditorLayer::deleteLight(int index) {
    const Light light = m_scene.lights[static_cast<size_t>(index)];
    m_scene.lights.erase(m_scene.lights.begin() + index);
    selectLight(-1);
    if (!canRecord()) {
        return;
    }
    m_undo.push(std::make_unique<FunctionCommand>(
        "Delete " + light.name,
        [this, index, light] {
            m_scene.lights.insert(m_scene.lights.begin() + index, light);
            selectLight(index);
        },
        [this, index] {
            m_scene.lights.erase(m_scene.lights.begin() + index);
            selectLight(-1);
        }));
}

void EditorLayer::undo() {
    if (canRecord() && m_undo.canUndo()) {
        log::info("Undo: {}", m_undo.undoDescription());
        m_undo.undo();
    }
}

void EditorLayer::redo() {
    if (canRecord() && m_undo.canRedo()) {
        log::info("Redo: {}", m_undo.redoDescription());
        m_undo.redo();
    }
}

// ---------------------------------------------------------------------------
// Frame
// ---------------------------------------------------------------------------

void EditorLayer::openAsset(const std::filesystem::path& path) {
    if (!isImage(path)) {
        log::info("No editor for {} yet", path.filename().string());
        return;
    }
    if (m_selected < 0 || m_selected >= static_cast<int>(m_scene.objects.size())) {
        log::warn("Select an object in the Scene Hierarchy first, then double-click the texture");
        return;
    }
    const int texture = m_scene.loadTexture(path);
    if (texture >= 0) {
        SceneObject& obj = m_scene.objects[static_cast<size_t>(m_selected)];
        const SceneObject before = obj;
        obj.texture = texture;
        recordObjectEdit(m_selected, before, "Apply " + path.filename().string() + " to " + obj.name);
        log::info("Applied {} to {}", path.filename().string(), obj.name);
    }
}

void EditorLayer::setPlayState(PlayState next) {
    if (m_playState == PlayState::Editing && next == PlayState::Playing) {
        m_editSnapshot = m_scene.objects;  // play mode never changes the edited scene
        m_editLightSnapshot = m_scene.lights;
        log::info("Entering play mode");
    } else if (next == PlayState::Editing && m_playState != PlayState::Editing) {
        m_scene.objects = m_editSnapshot;
        m_scene.lights = m_editLightSnapshot;
        if (m_selectedLight >= static_cast<int>(m_scene.lights.size())) {
            m_selectedLight = -1;  // a light added during play is gone again
        }
        log::info("Exited play mode; scene restored");
    }
    m_playState = next;
}

void EditorLayer::onFixedUpdate(float dt) {
    // Gameplay advances in fixed steps, and only while playing.
    if (m_playState == PlayState::Playing) {
        m_scene.update(dt);
    }
}

void EditorLayer::onUpdate(const FrameContext& frame) {
    processPickResult(frame);
    // Resize before building UI so this frame's ImGui::Image uses the new texture.
    resizeViewportIfNeeded();
    m_shaderRebuilder.poll();
    m_meshPass.reloadShadersIfChanged(app().deferredDeletes());

    updateCamera(frame.deltaTime);

    const float fps = frame.deltaTime > 0.0f ? 1.0f / frame.deltaTime : 0.0f;
    m_fpsSmoothed = m_fpsSmoothed == 0.0f ? fps : m_fpsSmoothed * 0.95f + fps * 0.05f;

    m_imgui.beginFrame();
    ImGuizmo::BeginFrame();
    buildUi(frame);
    m_imgui.endFrame();

    // Save preferences once nothing is being dragged, not on every slider step.
    if (m_prefsDirty && !ImGui::IsAnyItemActive()) {
        m_prefs.save(m_prefsPath);
        m_prefsDirty = false;
    }
}

void EditorLayer::onRender(FrameContext& frame) {
    VkCommandBuffer cmd = frame.cmd;

    // 1. Scene -> offscreen target, then make it sampleable for the Viewport panel.
    m_scene.buildDrawList(m_drawList);
    const float aspect =
        static_cast<float>(m_viewportTarget->extent.width) / static_cast<float>(m_viewportTarget->extent.height);
    const SceneView view = m_scene.view(aspect);
    m_meshPass.record(cmd, frame.frameIndex, *m_viewportTarget, view, m_drawList);
    m_viewportTarget->transition(cmd, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);

    // 2. On a click: draw IDs for the pixel under the mouse (read back later).
    if (m_pickRequested && !m_pickWaiting) {
        m_picking.record(cmd, frame.frameIndex, m_viewportTarget->extent, view.projection * view.view, m_drawList,
                         m_pickPixel);
        m_pickRequested = false;
        m_pickWaiting = true;
        m_pickSlot = frame.frameIndex;
        m_pickFrame = frame.frameNumber;
    }

    // 3. Editor UI -> swapchain.
    vk::transitionImage(cmd, frame.swapchainImage, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
    m_imgui.render(cmd, frame.swapchainView, frame.swapchainExtent);
    vk::transitionImage(cmd, frame.swapchainImage, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
                        VK_IMAGE_LAYOUT_PRESENT_SRC_KHR);
}

// ---------------------------------------------------------------------------
// UI
// ---------------------------------------------------------------------------

void EditorLayer::buildUi(const FrameContext& frame) {
    AE_PROFILE_FUNCTION();
    handleShortcuts();
    drawMenuBar();

    const ImGuiID dockspace = ImGui::DockSpaceOverViewport(0, ImGui::GetMainViewport());
    if (m_resetLayout) {
        setupDefaultLayout(dockspace);
        m_resetLayout = false;
    }

    drawViewport();
    if (m_showHierarchy) drawHierarchy();
    if (m_showInspector) drawInspector();
    if (m_showContent) m_contentBrowser.draw(&m_showContent, app().window()->handle());
    if (m_showConsole) drawConsole();
    if (m_showStats) drawStats(frame);
    if (m_showHistory) drawHistory();
    if (m_showPreferences) drawPreferences();
    if (m_showProjectSettings) drawProjectSettings();
    if (m_showDemo) ImGui::ShowDemoWindow(&m_showDemo);
}

void EditorLayer::handleShortcuts() {
    const ImGuiIO& io = ImGui::GetIO();
    if (io.WantTextInput || m_cameraLooking) {
        return;  // typing in a field, or WASD is flying the camera
    }
    if (ImGui::IsKeyChordPressed(ImGuiMod_Ctrl | ImGuiKey_Z)) {
        undo();
    } else if (ImGui::IsKeyChordPressed(ImGuiMod_Ctrl | ImGuiKey_Y) ||
               ImGui::IsKeyChordPressed(ImGuiMod_Ctrl | ImGuiMod_Shift | ImGuiKey_Z)) {
        redo();
    }
    if (io.KeyCtrl || io.KeyAlt) {
        return;
    }
    if (ImGui::IsKeyPressed(ImGuiKey_W, false)) m_gizmoOp = ImGuizmo::TRANSLATE;
    if (ImGui::IsKeyPressed(ImGuiKey_E, false)) m_gizmoOp = ImGuizmo::ROTATE;
    if (ImGui::IsKeyPressed(ImGuiKey_R, false)) m_gizmoOp = ImGuizmo::SCALE;
    if (ImGui::IsKeyPressed(ImGuiKey_F, false)) focusSelection();
    if (ImGui::IsKeyPressed(ImGuiKey_Delete, false) && m_selectedLight >= 0 &&
        m_selectedLight < static_cast<int>(m_scene.lights.size())) {
        deleteLight(m_selectedLight);
    }
}

void EditorLayer::setupDefaultLayout(ImGuiID dockspaceId) {
    ImGui::DockBuilderRemoveNode(dockspaceId);
    ImGui::DockBuilderAddNode(dockspaceId, ImGuiDockNodeFlags_DockSpace);
    ImGui::DockBuilderSetNodeSize(dockspaceId, ImGui::GetMainViewport()->WorkSize);

    ImGuiID center = dockspaceId;
    const ImGuiID left = ImGui::DockBuilderSplitNode(center, ImGuiDir_Left, 0.18f, nullptr, &center);
    const ImGuiID right = ImGui::DockBuilderSplitNode(center, ImGuiDir_Right, 0.24f, nullptr, &center);
    const ImGuiID bottom = ImGui::DockBuilderSplitNode(center, ImGuiDir_Down, 0.30f, nullptr, &center);
    ImGuiID leftBottom = 0;
    const ImGuiID leftTop = ImGui::DockBuilderSplitNode(left, ImGuiDir_Up, 0.65f, nullptr, &leftBottom);

    ImGui::DockBuilderDockWindow(kViewport, center);
    ImGui::DockBuilderDockWindow(kHierarchy, leftTop);
    ImGui::DockBuilderDockWindow(kStats, leftBottom);
    ImGui::DockBuilderDockWindow(kHistory, leftBottom);
    ImGui::DockBuilderDockWindow(kInspector, right);
    ImGui::DockBuilderDockWindow(kContent, bottom);
    ImGui::DockBuilderDockWindow(kConsole, bottom);
    ImGui::DockBuilderFinish(dockspaceId);
}

void EditorLayer::drawMenuBar() {
    if (!ImGui::BeginMainMenuBar()) {
        return;
    }
    if (ImGui::BeginMenu("File")) {
        if (ImGui::MenuItem("Import Asset...")) {
            m_contentBrowser.openImportDialog(app().window()->handle());
        }
        if (ImGui::MenuItem("Save Viewport Screenshot")) {
            vkDeviceWaitIdle(app().vulkan().device);
            saveRenderTargetPng(app().vulkan(), *m_viewportTarget, m_projectDir / "viewport.png");
        }
        ImGui::Separator();
        if (ImGui::MenuItem("Project Settings...")) {
            m_showProjectSettings = true;
        }
        ImGui::Separator();
        if (ImGui::MenuItem("Exit", "Alt+F4")) {
            app().requestQuit();
        }
        ImGui::EndMenu();
    }
    if (ImGui::BeginMenu("Edit")) {
        // The labels say what will be undone, e.g. "Undo Move Crate".
        const std::string undoLabel = m_undo.canUndo() ? "Undo " + m_undo.undoDescription() : "Undo";
        const std::string redoLabel = m_undo.canRedo() ? "Redo " + m_undo.redoDescription() : "Redo";
        if (ImGui::MenuItem(undoLabel.c_str(), "Ctrl+Z", false, canRecord() && m_undo.canUndo())) {
            undo();
        }
        if (ImGui::MenuItem(redoLabel.c_str(), "Ctrl+Y", false, canRecord() && m_undo.canRedo())) {
            redo();
        }
        if (!canRecord()) {
            ImGui::TextDisabled("Stop play mode to undo");
        }
        ImGui::MenuItem("History", nullptr, &m_showHistory);
        ImGui::Separator();
        if (ImGui::MenuItem("Preferences...")) {
            m_showPreferences = true;
        }
        ImGui::EndMenu();
    }
    if (ImGui::BeginMenu("View")) {
        ImGui::MenuItem(kHierarchy, nullptr, &m_showHierarchy);
        ImGui::MenuItem(kInspector, nullptr, &m_showInspector);
        ImGui::MenuItem(kContent, nullptr, &m_showContent);
        ImGui::MenuItem(kConsole, nullptr, &m_showConsole);
        ImGui::MenuItem(kStats, nullptr, &m_showStats);
        ImGui::MenuItem(kHistory, nullptr, &m_showHistory);
        ImGui::Separator();
        if (ImGui::MenuItem("Light Icons", nullptr, &m_prefs.showLightIcons)) {
            m_prefsDirty = true;
        }
        ImGui::MenuItem("ImGui Demo", nullptr, &m_showDemo);
        if (ImGui::MenuItem("Reset Layout")) {
            m_resetLayout = true;
        }
        ImGui::EndMenu();
    }
    if (ImGui::BeginMenu("Tools")) {
        if (ImGui::MenuItem("Recompile Shaders")) {
            m_shaderRebuilder.rebuildNow();
        }
        if (ImGui::MenuItem("Focus Selection", "F")) {
            focusSelection();
        }
        if (ImGui::MenuItem("Reset Camera")) {
            m_scene.camera = FlyCamera{};
            applyPreferences();
            m_scene.camera.moveSpeed = m_prefs.flySpeed;
        }
        ImGui::EndMenu();
    }

    drawToolbar();
    ImGui::EndMainMenuBar();
}

void EditorLayer::drawToolbar() {
    // Play / Pause / Stop, centered in the menu bar.
    const float width = 220.0f;
    ImGui::SetCursorPosX(std::max(ImGui::GetCursorPosX(), (ImGui::GetWindowWidth() - width) * 0.5f));

    const bool editing = m_playState == PlayState::Editing;
    ImGui::BeginDisabled(m_playState == PlayState::Playing);
    if (ImGui::Button(editing ? "  Play  " : " Resume ")) {
        setPlayState(PlayState::Playing);
    }
    ImGui::EndDisabled();

    ImGui::BeginDisabled(m_playState != PlayState::Playing);
    if (ImGui::Button(" Pause ")) {
        setPlayState(PlayState::Paused);
    }
    ImGui::EndDisabled();

    ImGui::BeginDisabled(editing);
    if (ImGui::Button(" Stop ")) {
        setPlayState(PlayState::Editing);
    }
    ImGui::EndDisabled();
}

void EditorLayer::drawHierarchy() {
    if (ImGui::Begin(kHierarchy, &m_showHierarchy)) {
        if (ImGui::TreeNodeEx("Scene", ImGuiTreeNodeFlags_DefaultOpen)) {
            for (int i = 0; i < static_cast<int>(m_scene.objects.size()); ++i) {
                ImGuiTreeNodeFlags flags = ImGuiTreeNodeFlags_Leaf | ImGuiTreeNodeFlags_NoTreePushOnOpen |
                                           ImGuiTreeNodeFlags_SpanAvailWidth;
                const SceneObject& obj = m_scene.objects[static_cast<size_t>(i)];
                if (i == m_selected) {
                    flags |= ImGuiTreeNodeFlags_Selected;
                }
                if (obj.isStatic) {
                    // Listed so you can see it's there, but greyed out and not selectable.
                    ImGui::BeginDisabled();
                    ImGui::TreeNodeEx(reinterpret_cast<void*>(static_cast<intptr_t>(i)), flags, "%s  (static)",
                                      obj.name.c_str());
                    ImGui::EndDisabled();
                    ImGui::SetItemTooltip("Static scenery: it can't be selected or edited.");
                    continue;
                }
                ImGui::TreeNodeEx(reinterpret_cast<void*>(static_cast<intptr_t>(i)), flags, "%s", obj.name.c_str());
                if (ImGui::IsItemClicked()) {
                    selectObject(i);
                }
                if (ImGui::IsItemHovered() && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) {
                    focusSelection();
                }
            }
            ImGui::TreePop();
        }

        if (ImGui::TreeNodeEx("Lights", ImGuiTreeNodeFlags_DefaultOpen)) {
            for (int i = 0; i < static_cast<int>(m_scene.lights.size()); ++i) {
                const Light& light = m_scene.lights[static_cast<size_t>(i)];
                ImGuiTreeNodeFlags flags = ImGuiTreeNodeFlags_Leaf | ImGuiTreeNodeFlags_NoTreePushOnOpen |
                                           ImGuiTreeNodeFlags_SpanAvailWidth;
                if (i == m_selectedLight) {
                    flags |= ImGuiTreeNodeFlags_Selected;
                }
                ImGui::BeginDisabled(!light.enabled);  // greyed out when switched off (still clickable below)
                ImGui::TreeNodeEx(reinterpret_cast<void*>(static_cast<intptr_t>(1000 + i)), flags, "%s",
                                  light.name.c_str());
                ImGui::EndDisabled();
                if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled) &&
                    ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
                    selectLight(i);
                }
                ImGui::SameLine();
                ImGui::TextDisabled("%s", lightTypeName(light.type));
            }
            ImGui::TreePop();
        }

        // New lights go a few units in front of the camera, where you can see them.
        const bool full = m_scene.lights.size() >= MeshPass::kMaxLights;
        ImGui::BeginDisabled(full);
        if (ImGui::Button("Add Light")) {
            ImGui::OpenPopup("AddLight");
        }
        ImGui::EndDisabled();
        if (full) {
            ImGui::SameLine();
            ImGui::TextDisabled("(%u max)", MeshPass::kMaxLights);
        }
        if (ImGui::BeginPopup("AddLight")) {
            for (LightType type : {LightType::Directional, LightType::Point, LightType::Spot}) {
                if (ImGui::MenuItem(lightTypeName(type))) {
                    addLight(Light::make(type, m_scene.camera.position + m_scene.camera.forward() * 4.0f));
                }
            }
            ImGui::EndPopup();
        }
        ImGui::Spacing();
        ImGui::TextDisabled("Double-click to focus. Full entities\nand scene files: milestone 6.");
    }
    ImGui::End();
}

void EditorLayer::drawInspector() {
    if (!ImGui::Begin(kInspector, &m_showInspector)) {
        ImGui::End();
        return;
    }

    if (m_selected >= 0 && m_selected < static_cast<int>(m_scene.objects.size()) &&
        !m_scene.objects[static_cast<size_t>(m_selected)].isStatic) {
        SceneObject& obj = m_scene.objects[static_cast<size_t>(m_selected)];
        const SceneObject start = obj;  // as it was before this frame's changes
        bool done = false;
        ImGui::SeparatorText(obj.name.c_str());
        ImGui::DragFloat3("Position", &obj.position.x, 0.05f);
        done |= editFinished(m_editBeforeObject, start);
        ImGui::DragFloat3("Rotation", &obj.rotation.x, 0.5f, -360.0f, 360.0f, "%.1f");
        done |= editFinished(m_editBeforeObject, start);
        ImGui::DragFloat("Scale", &obj.scale, 0.01f, 0.01f, 100.0f);
        done |= editFinished(m_editBeforeObject, start);
        ImGui::ColorEdit3("Tint", &obj.tint.x);
        done |= editFinished(m_editBeforeObject, start);
        ImGui::DragFloat("Spin (play)", &obj.spinSpeed, 0.5f, -720.0f, 720.0f, "%.0f deg/s");
        done |= editFinished(m_editBeforeObject, start);

        const auto& textures = m_scene.textures();
        const int current = std::clamp(obj.texture, 0, static_cast<int>(textures.size()) - 1);
        if (ImGui::BeginCombo("Texture", textureLabel(textures[static_cast<size_t>(current)]).c_str())) {
            for (int i = 0; i < static_cast<int>(textures.size()); ++i) {
                if (ImGui::Selectable(textureLabel(textures[static_cast<size_t>(i)]).c_str(), i == current) &&
                    i != current) {
                    obj.texture = i;
                    m_editBeforeObject = start;  // a pick from a list is an edit on its own
                    done = true;
                }
            }
            ImGui::EndCombo();
        }
        if (done) {
            recordObjectEdit(m_selected, m_editBeforeObject, "Edit " + obj.name);
        }
        ImGui::TextDisabled("Tip: double-click an image in the Content Browser to apply it.");
    } else if (m_selectedLight >= 0 && m_selectedLight < static_cast<int>(m_scene.lights.size())) {
        drawLightInspector(m_selectedLight);
    } else {
        ImGui::TextDisabled("Select an object or light: click it in the Viewport\nor in the Scene Hierarchy.");
    }

    ImGui::SeparatorText("Environment");
    const Environment envStart{m_scene.ambient, m_scene.clearColor};
    bool envDone = false;
    ImGui::SliderFloat("Ambient", &m_scene.ambient, 0.0f, 1.0f);
    envDone |= editFinished(m_editBeforeEnvironment, envStart);
    ImGui::ColorEdit3("Clear color", &m_scene.clearColor.x);
    envDone |= editFinished(m_editBeforeEnvironment, envStart);
    if (envDone) {
        recordEnvironmentEdit(m_editBeforeEnvironment);
    }

    // The editor camera is yours, not the scene's: not undoable, and its
    // speed is remembered in your preferences.
    ImGui::SeparatorText("Camera");
    ImGui::SliderFloat("Field of view", &m_scene.camera.fovY, 20.0f, 110.0f, "%.0f deg");
    if (ImGui::SliderFloat("Fly speed", &m_scene.camera.moveSpeed, 0.5f, 30.0f, "%.1f u/s")) {
        m_prefs.flySpeed = m_scene.camera.moveSpeed;
        m_prefsDirty = true;
    }
    ImGui::Text("Position  %.2f, %.2f, %.2f", m_scene.camera.position.x, m_scene.camera.position.y,
                m_scene.camera.position.z);

    ImGui::End();
}

void EditorLayer::drawLightInspector(int index) {
    Light& light = m_scene.lights[static_cast<size_t>(index)];
    const Light start = light;
    bool done = false;
    ImGui::SeparatorText(light.name.c_str());
    ImGui::Checkbox("Enabled", &light.enabled);
    done |= editFinished(m_editBeforeLight, start);

    if (ImGui::BeginCombo("Type", lightTypeName(light.type))) {
        for (LightType type : {LightType::Directional, LightType::Point, LightType::Spot}) {
            if (ImGui::Selectable(lightTypeName(type), type == light.type) && type != light.type) {
                // Keep where it is and its color, but take the new type's
                // brightness and shape: a sun's intensity of 1 is far too dim
                // for a bulb, which fades with distance.
                Light fresh = Light::make(type, light.position);
                fresh.color = light.color;
                fresh.enabled = light.enabled;
                if (type != LightType::Point && light.type != LightType::Point) {
                    fresh.direction = light.direction;
                }
                light = fresh;
                m_editBeforeLight = start;
                done = true;
            }
        }
        ImGui::EndCombo();
    }
    switch (light.type) {
        case LightType::Directional:
            ImGui::TextDisabled("Parallel light from one direction, like the sun.");
            break;
        case LightType::Point:
            ImGui::TextDisabled("Shines every way from a point, like a bulb.");
            break;
        case LightType::Spot:
            ImGui::TextDisabled("Shines in a cone, like a flashlight.");
            break;
    }

    ImGui::ColorEdit3("Color", &light.color.x);
    done |= editFinished(m_editBeforeLight, start);
    ImGui::DragFloat("Intensity", &light.intensity, 0.05f, 0.0f, 100.0f, "%.2f");
    done |= editFinished(m_editBeforeLight, start);

    if (light.type == LightType::Directional) {
        ImGui::DragFloat3("Icon position", &light.position.x, 0.05f);
        done |= editFinished(m_editBeforeLight, start);
        ImGui::SetItemTooltip("Where the Viewport shows the light. A directional light has no real position,\n"
                              "so moving this doesn't change the lighting.");
    } else {
        ImGui::DragFloat3("Position", &light.position.x, 0.05f);
        done |= editFinished(m_editBeforeLight, start);
    }
    if (light.type != LightType::Point) {
        ImGui::DragFloat3("Direction", &light.direction.x, 0.01f, -1.0f, 1.0f);
        done |= editFinished(m_editBeforeLight, start);
        ImGui::SetItemTooltip("The way the light travels. Only its direction matters, not its length.\n"
                              "Or press E and rotate it with the gizmo.");
    }
    if (light.type != LightType::Directional) {
        ImGui::DragFloat("Range", &light.range, 0.05f, 0.1f, 200.0f, "%.1f");
        done |= editFinished(m_editBeforeLight, start);
        ImGui::SetItemTooltip("The light fades to nothing at this distance.");
    }
    if (light.type == LightType::Spot) {
        ImGui::DragFloat("Inner angle", &light.innerConeDegrees, 0.2f, 0.0f, 89.0f, "%.1f deg");
        done |= editFinished(m_editBeforeLight, start);
        ImGui::SetItemTooltip("Full brightness inside this angle from the center of the cone.");
        ImGui::DragFloat("Outer angle", &light.outerConeDegrees, 0.2f, 1.0f, 89.0f, "%.1f deg");
        done |= editFinished(m_editBeforeLight, start);
        ImGui::SetItemTooltip("The light fades out between the inner and outer angles.");
        light.innerConeDegrees = std::min(light.innerConeDegrees, light.outerConeDegrees);
    }
    if (done) {
        recordLightEdit(index, m_editBeforeLight, "Edit " + light.name);
    }

    ImGui::Spacing();
    if (ImGui::Button("Delete Light")) {
        deleteLight(index);
    }
    ImGui::SetItemTooltip("Delete key");
}

void EditorLayer::drawHistory() {
    if (ImGui::Begin(kHistory, &m_showHistory)) {
        ImGui::TextDisabled("Click a step to go back (or forward) to it.");
        ImGui::BeginDisabled(!canRecord());
        // Row 0 is "the start"; row i (1-based) is the state after command i.
        if (ImGui::Selectable("(start)", m_undo.cursor() == 0)) {
            m_undo.jumpTo(0);
        }
        const auto& commands = m_undo.commands();
        for (size_t i = 0; i < commands.size(); ++i) {
            const bool undone = i >= m_undo.cursor();
            ImGui::PushID(static_cast<int>(i));
            if (undone) {
                ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled));
            }
            if (ImGui::Selectable(commands[i]->description().c_str(), m_undo.cursor() == i + 1)) {
                m_undo.jumpTo(i + 1);
            }
            if (undone) {
                ImGui::PopStyleColor();
            }
            ImGui::PopID();
        }
        ImGui::EndDisabled();
    }
    ImGui::End();
}

void EditorLayer::drawPreferences() {
    ImGui::SetNextWindowSize(ImVec2(460, 0), ImGuiCond_FirstUseEver);
    if (ImGui::Begin("Preferences", &m_showPreferences)) {
        bool changed = false;
        ImGui::SeparatorText("Camera");
        if (ImGui::SliderFloat("Fly speed", &m_prefs.flySpeed, 0.5f, 30.0f, "%.1f u/s")) {
            m_scene.camera.moveSpeed = m_prefs.flySpeed;
            changed = true;
        }
        changed |= ImGui::SliderFloat("Look sensitivity", &m_prefs.lookSensitivity, 0.02f, 0.5f, "%.2f deg/px");
        changed |= ImGui::SliderFloat("Orbit sensitivity", &m_prefs.orbitSensitivity, 0.05f, 1.0f, "%.2f deg/px");
        changed |= ImGui::Checkbox("Invert Y", &m_prefs.invertY);

        ImGui::SeparatorText("Gizmo snapping");
        changed |= ImGui::Checkbox("Snap by default", &m_prefs.snap);
        ImGui::SetItemTooltip("Hold Ctrl while dragging to do the opposite.");
        changed |= ImGui::DragFloat("Move step", &m_prefs.translateSnap, 0.01f, 0.01f, 10.0f, "%.2f");
        changed |= ImGui::DragFloat("Rotate step", &m_prefs.rotateSnap, 0.5f, 1.0f, 90.0f, "%.1f deg");
        changed |= ImGui::DragFloat("Scale step", &m_prefs.scaleSnap, 0.01f, 0.01f, 2.0f, "%.2f");

        ImGui::SeparatorText("Interface");
        int theme = static_cast<int>(m_prefs.theme);
        if (ImGui::Combo("Theme", &theme, "Dark\0Light\0Classic\0")) {
            m_prefs.theme = static_cast<Preferences::Theme>(theme);
            changed = true;
        }
        // Applying a new scale mid-drag would fight the slider, so wait until it's released.
        ImGui::SliderFloat("UI scale", &m_prefs.uiScale, 0.75f, 2.0f, "%.2f");
        if (ImGui::IsItemDeactivatedAfterEdit()) {
            changed = true;
        }
        changed |= ImGui::Checkbox("Show light icons", &m_prefs.showLightIcons);
        changed |= ImGui::SliderInt("Undo steps kept", &m_prefs.undoLimit, 10, 1000);

        if (changed) {
            applyPreferences();
            m_prefsDirty = true;
        }
        ImGui::Spacing();
        ImGui::TextDisabled("Saved automatically to\n%s", m_prefsPath.string().c_str());
        if (ImGui::Button("Restore defaults")) {
            m_prefs = Preferences{};
            m_scene.camera.moveSpeed = m_prefs.flySpeed;
            applyPreferences();
            m_prefsDirty = true;
        }
    }
    ImGui::End();
}

void EditorLayer::drawProjectSettings() {
    ImGui::SetNextWindowSize(ImVec2(460, 0), ImGuiCond_FirstUseEver);
    if (ImGui::Begin("Project Settings", &m_showProjectSettings)) {
        ImGui::TextDisabled("Shared by everyone on the project: saved in\n%s",
                            (m_projectDir / ProjectSettings::kFileName).string().c_str());
        ImGui::SeparatorText("Project");
        if (ImGui::InputText("Name", m_projectNameBuffer, sizeof(m_projectNameBuffer))) {
            m_project.name = m_projectNameBuffer;
        }
        static constexpr const char* kGames[] = {"demo3d", "gem-arena", "sprite-stress"};
        if (ImGui::BeginCombo("Runtime game", m_project.game.c_str())) {
            for (const char* game : kGames) {
                if (ImGui::Selectable(game, m_project.game == game)) {
                    m_project.game = game;
                }
            }
            ImGui::EndCombo();
        }
        ImGui::SetItemTooltip("Which built-in game AdventureRuntime plays for this project\n"
                              "(until projects carry their own scripts, milestone 8).");

        ImGui::SeparatorText("Runtime");
        ImGui::InputInt("Window width", &m_project.windowWidth);
        ImGui::InputInt("Window height", &m_project.windowHeight);
        m_project.windowWidth = std::clamp(m_project.windowWidth, 320, 7680);
        m_project.windowHeight = std::clamp(m_project.windowHeight, 240, 4320);
        ImGui::Checkbox("V-sync", &m_project.vsync);
        ImGui::SliderInt("Fixed updates per second", &m_project.fixedUpdateHz, 10, 240);
        ImGui::SetItemTooltip("How often gameplay steps (Layer::onFixedUpdate) run.\n"
                              "Takes effect the next time the editor or runtime starts.");

        ImGui::Spacing();
        if (ImGui::Button("Save")) {
            if (m_project.save(m_projectDir)) {
                log::info("Saved {}", (m_projectDir / ProjectSettings::kFileName).string());
                app().window()->setTitle("AdventureEditor | " + m_project.name);
            } else {
                log::error("Could not save {}", (m_projectDir / ProjectSettings::kFileName).string());
            }
        }
        ImGui::SameLine();
        if (ImGui::Button("Revert")) {
            std::string error;
            m_project = ProjectSettings{};
            m_project.load(m_projectDir, error);
            std::strncpy(m_projectNameBuffer, m_project.name.c_str(), sizeof(m_projectNameBuffer) - 1);
        }
    }
    ImGui::End();
}

void EditorLayer::drawConsole() {
    if (ImGui::Begin(kConsole, &m_showConsole)) {
        if (ImGui::Button("Clear")) {
            log::clearRecent();
        }
        ImGui::SameLine();
        ImGui::Checkbox("Auto-scroll", &m_autoScrollConsole);
        ImGui::Separator();

        if (ImGui::BeginChild("##log", ImVec2(0, 0), ImGuiChildFlags_None, ImGuiWindowFlags_HorizontalScrollbar)) {
            for (const log::Entry& entry : log::recent()) {
                ImGui::PushStyleColor(ImGuiCol_Text, colorFor(entry.level));
                ImGui::TextUnformatted(entry.message.c_str());
                ImGui::PopStyleColor();
            }
            if (m_autoScrollConsole && ImGui::GetScrollY() >= ImGui::GetScrollMaxY()) {
                ImGui::SetScrollHereY(1.0f);
            }
        }
        ImGui::EndChild();
    }
    ImGui::End();
}

void EditorLayer::drawStats(const FrameContext& frame) {
    if (ImGui::Begin(kStats, &m_showStats)) {
        ImGui::Text("GPU: %s", app().vulkan().deviceName.c_str());
        ImGui::Text("FPS: %.0f (%.2f ms)", m_fpsSmoothed, m_fpsSmoothed > 0 ? 1000.0f / m_fpsSmoothed : 0.0f);
        ImGui::Text("Frame: %llu", static_cast<unsigned long long>(frame.frameNumber));
        ImGui::Text("Draw calls: %zu", m_drawList.size());
        ImGui::Text("Textures: %zu", m_scene.textures().size());
        ImGui::Text("Undo steps: %zu", m_undo.commands().size());
        ImGui::Text("Viewport: %u x %u", m_viewportTarget->extent.width, m_viewportTarget->extent.height);
        ImGui::Text("Window: %u x %u", frame.swapchainExtent.width, frame.swapchainExtent.height);
    }
    ImGui::End();
}

}  // namespace ae::editor
