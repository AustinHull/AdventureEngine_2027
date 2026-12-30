#include "EditorLayer.h"

#include <adventure/core/Log.h>
#include <adventure/core/Paths.h>
#include <adventure/core/Profile.h>
#include <adventure/render/Screenshot.h>
#include <adventure/render/VkUtils.h>
#include <adventure/scene/ComponentRegistry.h>
#include <adventure/scene/SceneSerializer.h>

#include <SDL3/SDL.h>
#include <imgui.h>
#include <imgui_internal.h>  // DockBuilder API for the default layout

#include <algorithm>
#include <cctype>
#include <cstring>
#include <string>
#include <utility>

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

bool isScene(const std::filesystem::path& path) {
    return path.filename().string().ends_with(kSceneExtension);
}

// A path the way components and settings store it: relative to assets/, with
// forward slashes on every platform.
std::string assetPath(const std::filesystem::path& assets, const std::filesystem::path& file) {
    std::error_code ec;
    return std::filesystem::relative(file, assets, ec).generic_string();
}

template <size_t N>
void copyText(char (&buffer)[N], const std::string& text) {
    const size_t n = std::min(text.size(), N - 1);
    std::memcpy(buffer, text.data(), n);
    buffer[n] = '\0';
}

constexpr const char* kEntityPayload = "AE_ENTITY";  // drag and drop in the Hierarchy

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
    copyText(m_projectNameBuffer, m_project.name);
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

    if (!m_renderer.init(app().vulkan(), m_projectDir / "assets") || !m_picking.init(app().vulkan())) {
        return false;
    }
    applyPreferences();
    m_camera.moveSpeed = m_prefs.flySpeed;

    m_contentBrowser.setRoot(m_projectDir / "assets");
    m_contentBrowser.onOpenFile = [this](const std::filesystem::path& path) { openAsset(path); };
    m_shaderRebuilder.init();

    // Start with the project's startup scene. If that doesn't load, start with
    // an untitled one, so saving can't overwrite a file that needs fixing.
    if (m_project.scene.empty() || !openScene(m_projectDir / "assets" / m_project.scene)) {
        newScene();
    }
    updateTitle();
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
    m_renderer.destroy();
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
    // Closing the window with unsaved changes asks about them first.
    if ((event.type == SDL_EVENT_QUIT || event.type == SDL_EVENT_WINDOW_CLOSE_REQUESTED) && !m_quitConfirmed) {
        finishEdit();
        if (m_undo.isModified()) {
            confirmUnsaved([this] {
                m_quitConfirmed = true;
                app().requestQuit();
            });
            return true;
        }
    }
    return false;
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
    m_camera.lookSensitivity = m_prefs.lookSensitivity;
    m_undo.setLimit(static_cast<size_t>(m_prefs.undoLimit));
}

// ---------------------------------------------------------------------------
// Selection
// ---------------------------------------------------------------------------

Entity EditorLayer::selected() const {
    const Entity entity = m_scene.find(m_selection);
    return entity != kNoEntity && !m_scene.info(entity).isStatic ? entity : kNoEntity;
}

void EditorLayer::applySelection() {
    if (m_nextSelection == m_selection) {
        return;
    }
    finishEdit();  // an edit still open belongs to the old entity
    const Entity entity = m_scene.find(m_nextSelection);
    if (entity == kNoEntity || m_scene.info(entity).isStatic) {
        m_nextSelection = 0;
    }
    m_selection = m_nextSelection;
}

// ---------------------------------------------------------------------------
// Undo
// ---------------------------------------------------------------------------

void EditorLayer::recordEntityEdit(uint64_t id, const std::string& before, const std::string& what) {
    const Entity entity = m_scene.find(id);
    if (!canRecord() || entity == kNoEntity) {
        return;
    }
    std::string after = entityToJson(m_scene, entity, false);
    if (before == after) {
        return;
    }
    m_undo.push(std::make_unique<ValueCommand<std::string>>(what, before, std::move(after), [this, id](const std::string& v) {
        const Entity e = m_scene.find(id);
        if (e != kNoEntity && applyEntityJson(m_scene, e, v)) {
            select(id);
        }
    }));
}

void EditorLayer::recordCreated(Entity entity, const std::string& what) {
    const uint64_t id = m_scene.info(entity).id;
    select(id);
    if (!canRecord()) {
        return;
    }
    const Entity parent = m_scene.info(entity).parent;
    const uint64_t parentId = parent == kNoEntity ? 0 : m_scene.info(parent).id;
    m_undo.push(std::make_unique<FunctionCommand>(
        what,
        [this, id] {
            if (const Entity e = m_scene.find(id); e != kNoEntity) {
                m_scene.destroy(e);
            }
        },
        [this, id, parentId, index = m_scene.siblingIndex(entity), text = entityToJson(m_scene, entity, true)] {
            entityFromJson(m_scene, text, m_scene.find(parentId), index, false);
            select(id);
        }));
}

void EditorLayer::deleteEntity(Entity entity) {
    bool hasStatic = false;
    m_scene.forEach([&](Entity e) { hasStatic |= m_scene.info(e).isStatic && m_scene.isInside(e, entity); });
    if (hasStatic) {
        log::warn("Can't delete {}: it is, or contains, static scenery", m_scene.info(entity).name);
        return;
    }
    const EntityInfo& info = m_scene.info(entity);
    const uint64_t id = info.id;
    const uint64_t parentId = info.parent == kNoEntity ? 0 : m_scene.info(info.parent).id;
    const int index = m_scene.siblingIndex(entity);
    const std::string what = "Delete " + info.name;
    std::string text = entityToJson(m_scene, entity, true);
    m_scene.destroy(entity);
    if (!canRecord()) {
        return;
    }
    m_undo.push(std::make_unique<FunctionCommand>(
        what,
        [this, id, parentId, index, text = std::move(text)] {
            entityFromJson(m_scene, text, m_scene.find(parentId), index, false);
            select(id);
        },
        [this, id] {
            if (const Entity e = m_scene.find(id); e != kNoEntity) {
                m_scene.destroy(e);
            }
        }));
}

void EditorLayer::duplicateEntity(Entity entity) {
    const EntityInfo& info = m_scene.info(entity);
    const std::string name = info.name;
    const Entity copy = entityFromJson(m_scene, entityToJson(m_scene, entity, true), info.parent,
                                       m_scene.siblingIndex(entity) + 1, /*newIds=*/true);
    if (copy != kNoEntity) {
        m_scene.info(copy).name = name + " (copy)";
        recordCreated(copy, "Duplicate " + name);
    }
}

void EditorLayer::moveEntity(Entity entity, Entity parent, int index) {
    // Where an entity sits in the tree, and its transform there.
    struct Place {
        uint64_t parent;
        int index;
        TransformComponent transform;
    };
    const auto placeOf = [this](Entity e) {
        const Entity p = m_scene.info(e).parent;
        return Place{p == kNoEntity ? 0 : m_scene.info(p).id, m_scene.siblingIndex(e), m_scene.transform(e)};
    };
    const Place before = placeOf(entity);
    if (!m_scene.setParent(entity, parent, index)) {
        return;  // onto itself or something inside it
    }
    const Place after = placeOf(entity);
    const uint64_t id = m_scene.info(entity).id;
    select(id);
    if (!canRecord() || (before.parent == after.parent && before.index == after.index)) {
        return;
    }
    m_undo.push(std::make_unique<ValueCommand<Place>>("Reparent " + m_scene.info(entity).name, before, after,
                                                      [this, id](const Place& place) {
                                                          const Entity e = m_scene.find(id);
                                                          if (e == kNoEntity) {
                                                              return;
                                                          }
                                                          m_scene.setParent(e, m_scene.find(place.parent), place.index,
                                                                            /*keepWorld=*/false);
                                                          m_scene.transform(e) = place.transform;
                                                          select(id);
                                                      }));
}

// Call after drawing the widgets that edit `entity` (0 = the environment).
// An edit opens at the first real change, keeping the value from before it,
// and is recorded once the widget that made it is no longer held. That covers
// sliders, typed numbers, checkboxes, lists and color popups alike.
void EditorLayer::trackEdit(bool changed, uint64_t entity, const std::string& before,
                            const SceneEnvironment& environmentBefore, const std::string& what) {
    const unsigned int active = ImGui::GetActiveID();
    if (changed && !m_edit.open) {
        m_edit = {true, entity, before, environmentBefore, what, active};
    }
    if (m_edit.open && m_edit.entity == entity && (active == 0 || active != m_edit.widget)) {
        finishEdit();
    }
}

void EditorLayer::finishEdit() {
    if (!m_edit.open) {
        return;
    }
    m_edit.open = false;
    if (m_edit.entity != 0) {
        recordEntityEdit(m_edit.entity, m_edit.before, m_edit.what);
    } else if (canRecord() && m_edit.environmentBefore != m_scene.environment) {
        m_undo.push(std::make_unique<ValueCommand<SceneEnvironment>>(
            m_edit.what, m_edit.environmentBefore, m_scene.environment,
            [this](const SceneEnvironment& v) { m_scene.environment = v; }));
    }
}

void EditorLayer::undo() {
    finishEdit();
    if (canRecord() && m_undo.canUndo()) {
        log::info("Undo: {}", m_undo.undoDescription());
        m_undo.undo();
    }
}

void EditorLayer::redo() {
    finishEdit();
    if (canRecord() && m_undo.canRedo()) {
        log::info("Redo: {}", m_undo.redoDescription());
        m_undo.redo();
    }
}

// ---------------------------------------------------------------------------
// Scene files
// ---------------------------------------------------------------------------

void EditorLayer::updateTitle() {
    std::string title = "AdventureEditor | " + m_project.name + " | " +
                        (m_scenePath.empty() ? "Untitled scene" : m_scenePath.filename().string()) +
                        (m_undo.isModified() ? " *" : "");
    if (title != m_title) {
        m_title = std::move(title);
        app().window()->setTitle(m_title);
    }
}

void EditorLayer::setScene(Scene scene, const std::filesystem::path& path) {
    setPlayState(PlayState::Editing);
    m_scene = std::move(scene);
    m_scenePath = path;
    m_edit = {};
    m_undo.clear();
    select(kNoEntity);
}

void EditorLayer::newScene() {
    setScene(makeDefaultScene(), {});
}

bool EditorLayer::openScene(const std::filesystem::path& path) {
    Scene scene;
    std::string error;
    if (!loadScene(scene, path, error)) {
        log::error("Could not open {}: {}", path.filename().string(), error);
        return false;
    }
    log::info("Opened {} ({} entities)", path.filename().string(), scene.size());
    setScene(std::move(scene), path);
    return true;
}

bool EditorLayer::saveSceneTo(const std::filesystem::path& path) {
    if (!canRecord()) {
        log::warn("Stop play mode before saving: the scene is as the game left it, not as you made it");
        return false;
    }
    finishEdit();
    std::string error;
    if (!ae::saveScene(m_scene, path, error)) {
        log::error("Could not save the scene: {}", error);
        return false;
    }
    m_scenePath = path;
    m_undo.markSaved();
    log::info("Saved {}", path.filename().string());
    return true;
}

void EditorLayer::saveScene() {
    if (m_scenePath.empty()) {
        m_openSaveAsDialog = true;
    } else {
        saveSceneTo(m_scenePath);
    }
}

void EditorLayer::confirmUnsaved(std::function<void()> action) {
    finishEdit();
    if (!m_undo.isModified()) {
        action();
        return;
    }
    m_pendingAction = std::move(action);
    m_openUnsavedDialog = true;
}

std::vector<std::string> EditorLayer::findAssets(bool (*accept)(const std::filesystem::path&)) const {
    std::vector<std::string> found;
    const auto root = m_projectDir / "assets";
    std::error_code ec;
    for (auto it = std::filesystem::recursive_directory_iterator(
             root, std::filesystem::directory_options::skip_permission_denied, ec);
         !ec && it != std::filesystem::recursive_directory_iterator(); it.increment(ec)) {
        std::error_code entryError;
        if (it->is_regular_file(entryError) && accept(it->path())) {
            found.push_back(assetPath(root, it->path()));
        }
    }
    std::sort(found.begin(), found.end());
    return found;
}

void EditorLayer::drawSceneDialogs() {
    const auto runPending = [this] {
        if (auto action = std::exchange(m_pendingAction, nullptr)) {
            action();
        }
    };
    constexpr ImGuiWindowFlags kFlags = ImGuiWindowFlags_AlwaysAutoResize;

    if (std::exchange(m_openUnsavedDialog, false)) {
        ImGui::OpenPopup("Unsaved changes");
    }
    if (ImGui::BeginPopupModal("Unsaved changes", nullptr, kFlags)) {
        ImGui::Text("Save your changes to %s first?",
                    m_scenePath.empty() ? "this scene" : m_scenePath.filename().string().c_str());
        ImGui::Spacing();
        if (ImGui::Button("Save")) {
            ImGui::CloseCurrentPopup();
            setPlayState(PlayState::Editing);
            if (m_scenePath.empty()) {
                m_openSaveAsDialog = true;  // continues once it's saved
            } else if (saveSceneTo(m_scenePath)) {
                runPending();
            } else {
                m_pendingAction = nullptr;  // saving failed: keep the scene open
            }
        }
        ImGui::SameLine();
        if (ImGui::Button("Don't save")) {
            ImGui::CloseCurrentPopup();
            runPending();
        }
        ImGui::SameLine();
        if (ImGui::Button("Cancel") || ImGui::IsKeyPressed(ImGuiKey_Escape, false)) {
            m_pendingAction = nullptr;
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndPopup();
    }

    if (std::exchange(m_openSaveAsDialog, false)) {
        std::string name = m_scenePath.empty() ? "untitled" : m_scenePath.filename().string();
        if (name.ends_with(kSceneExtension)) {
            name.resize(name.size() - std::strlen(kSceneExtension));
        }
        copyText(m_saveAsBuffer, name);
        ImGui::OpenPopup("Save scene as");
    }
    if (ImGui::BeginPopupModal("Save scene as", nullptr, kFlags)) {
        if (ImGui::IsWindowAppearing()) {
            ImGui::SetKeyboardFocusHere();
        }
        const bool enter = ImGui::InputText("Name", m_saveAsBuffer, sizeof(m_saveAsBuffer),
                                            ImGuiInputTextFlags_EnterReturnsTrue);
        const std::string name = m_saveAsBuffer;
        // Characters Windows doesn't allow in file names; also keeps the file in this folder.
        const bool valid = !name.empty() && name.find_first_of("/\\:*?\"<>|") == std::string::npos && name[0] != '.';
        const auto path = m_projectDir / "assets" / "scenes" / (name + kSceneExtension);
        std::error_code ec;
        const bool replaces = valid && path != m_scenePath && std::filesystem::exists(path, ec);
        if (!valid) {
            ImGui::TextDisabled("Use a name without / \\ : * ? \" < > |");
        } else if (replaces) {
            ImGui::TextColored(ImVec4(1.0f, 0.75f, 0.3f, 1.0f), "%s already exists and will be replaced.",
                               path.filename().string().c_str());
        } else {
            ImGui::TextDisabled("assets/scenes/%s", path.filename().string().c_str());
        }
        ImGui::BeginDisabled(!valid);
        // Enter saves, but never replaces a file: that takes a click.
        if (ImGui::Button(replaces ? "Replace" : "Save") || (enter && valid && !replaces)) {
            ImGui::CloseCurrentPopup();
            if (saveSceneTo(path)) {
                m_contentBrowser.markDirty();
                runPending();
            } else {
                m_pendingAction = nullptr;
            }
        }
        ImGui::EndDisabled();
        ImGui::SameLine();
        if (ImGui::Button("Cancel") || ImGui::IsKeyPressed(ImGuiKey_Escape, false)) {
            m_pendingAction = nullptr;
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndPopup();
    }

    if (std::exchange(m_openOpenDialog, false)) {
        m_assetList = findAssets(isScene);
        ImGui::OpenPopup("Open scene");
    }
    if (ImGui::BeginPopupModal("Open scene", nullptr, kFlags)) {
        if (m_assetList.empty()) {
            ImGui::TextDisabled("No %s files in this project's assets folder yet.", kSceneExtension);
        }
        for (const std::string& scene : m_assetList) {
            if (ImGui::Selectable(scene.c_str())) {
                openScene(m_projectDir / "assets" / scene);
            }
        }
        ImGui::Spacing();
        if (ImGui::Button("Cancel") || ImGui::IsKeyPressed(ImGuiKey_Escape, false)) {
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndPopup();
    }
}

// ---------------------------------------------------------------------------
// Frame
// ---------------------------------------------------------------------------

void EditorLayer::openAsset(const std::filesystem::path& path) {
    if (!isImage(path)) {
        if (isScene(path)) {
            confirmUnsaved([this, path] { openScene(path); });
        } else {
            log::info("No editor for {} yet", path.filename().string());
        }
        return;
    }
    const Entity entity = selected();
    const std::string texture = assetPath(m_projectDir / "assets", path);
    auto* mesh = entity == kNoEntity ? nullptr : m_scene.registry().try_get<MeshRendererComponent>(entity);
    auto* sprite = entity == kNoEntity ? nullptr : m_scene.registry().try_get<SpriteRendererComponent>(entity);
    if (mesh == nullptr && sprite == nullptr) {
        log::warn("Select something with a Mesh or Sprite Renderer first, then double-click the texture");
        return;
    }
    const EntityInfo& info = m_scene.info(entity);
    const std::string before = entityToJson(m_scene, entity, false);
    (sprite != nullptr ? sprite->texture : mesh->texture) = texture;
    recordEntityEdit(info.id, before, "Apply " + path.filename().string() + " to " + info.name);
    log::info("Applied {} to {}", path.filename().string(), info.name);
}

void EditorLayer::setPlayState(PlayState next) {
    if (m_playState == PlayState::Editing && next == PlayState::Playing) {
        finishEdit();
        m_playSnapshot = sceneToJson(m_scene);  // everything: entities, components, environment
        log::info("Entering play mode");
    } else if (next == PlayState::Editing && m_playState != PlayState::Editing) {
        m_edit = {};
        std::string error;
        if (!sceneFromJson(m_scene, m_playSnapshot, error)) {
            log::error("Could not restore the scene: {}", error);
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
    m_renderer.reloadShadersIfChanged(app().deferredDeletes());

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
    const float aspect =
        static_cast<float>(m_viewportTarget->extent.width) / static_cast<float>(m_viewportTarget->extent.height);
    const SceneCamera view = SceneCamera::fromFlyCamera(m_camera, aspect);
    m_renderer.record(cmd, frame.frameIndex, *m_viewportTarget, m_scene, view);
    m_viewportTarget->transition(cmd, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);

    // 2. On a click: draw IDs for the pixel under the mouse (read back later).
    if (m_pickRequested && !m_pickWaiting) {
        m_picking.record(cmd, frame.frameIndex, m_viewportTarget->extent, view.projection * view.view,
                         m_renderer.pickItems(), m_pickPixel);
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
    applySelection();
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
    drawSceneDialogs();

    // Tree changes asked for while the tree was being drawn.
    if (auto action = std::exchange(m_afterUi, nullptr)) {
        applySelection();
        action();
    }
    updateTitle();
}

void EditorLayer::handleShortcuts() {
    const ImGuiIO& io = ImGui::GetIO();
    if (io.WantTextInput || m_cameraLooking || ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopup)) {
        return;  // typing in a field, WASD is flying the camera, or a dialog is up
    }
    if (ImGui::IsAnyItemActive() || ImGuizmo::IsUsing()) {
        return;  // mid-drag: changing the scene underneath it would corrupt that edit
    }
    if (ImGui::IsKeyChordPressed(ImGuiMod_Ctrl | ImGuiKey_Z)) {
        undo();
    } else if (ImGui::IsKeyChordPressed(ImGuiMod_Ctrl | ImGuiKey_Y) ||
               ImGui::IsKeyChordPressed(ImGuiMod_Ctrl | ImGuiMod_Shift | ImGuiKey_Z)) {
        redo();
    } else if (ImGui::IsKeyChordPressed(ImGuiMod_Ctrl | ImGuiKey_S)) {
        saveScene();
    } else if (ImGui::IsKeyChordPressed(ImGuiMod_Ctrl | ImGuiMod_Shift | ImGuiKey_S)) {
        m_openSaveAsDialog = canRecord();
    } else if (ImGui::IsKeyChordPressed(ImGuiMod_Ctrl | ImGuiKey_N)) {
        confirmUnsaved([this] { newScene(); });
    } else if (ImGui::IsKeyChordPressed(ImGuiMod_Ctrl | ImGuiKey_O)) {
        confirmUnsaved([this] { m_openOpenDialog = true; });
    } else if (ImGui::IsKeyChordPressed(ImGuiMod_Ctrl | ImGuiKey_D) && selected() != kNoEntity) {
        duplicateEntity(selected());
    }
    if (io.KeyCtrl || io.KeyAlt) {
        return;
    }
    if (ImGui::IsKeyPressed(ImGuiKey_W, false)) m_gizmoOp = ImGuizmo::TRANSLATE;
    if (ImGui::IsKeyPressed(ImGuiKey_E, false)) m_gizmoOp = ImGuizmo::ROTATE;
    if (ImGui::IsKeyPressed(ImGuiKey_R, false)) m_gizmoOp = ImGuizmo::SCALE;
    if (ImGui::IsKeyPressed(ImGuiKey_F, false)) focusSelection();
    if (ImGui::IsKeyPressed(ImGuiKey_Delete, false) && selected() != kNoEntity) {
        deleteEntity(selected());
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
        if (ImGui::MenuItem("New Scene", "Ctrl+N")) {
            confirmUnsaved([this] { newScene(); });
        }
        if (ImGui::MenuItem("Open Scene...", "Ctrl+O")) {
            confirmUnsaved([this] { m_openOpenDialog = true; });
        }
        if (ImGui::MenuItem("Save Scene", "Ctrl+S", false, canRecord())) {
            saveScene();
        }
        if (ImGui::MenuItem("Save Scene As...", "Ctrl+Shift+S", false, canRecord())) {
            m_openSaveAsDialog = true;
        }
        ImGui::Separator();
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
            confirmUnsaved([this] { app().requestQuit(); });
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
        if (ImGui::MenuItem("Light and Camera Icons", nullptr, &m_prefs.showLightIcons)) {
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
            m_camera = FlyCamera{};
            applyPreferences();
            m_camera.moveSpeed = m_prefs.flySpeed;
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

void EditorLayer::drawAddEntityMenu(Entity parent) {
    const auto add = [&](const char* name) {
        const Entity entity = m_scene.create(name, parent);
        if (parent == kNoEntity) {
            // A few units in front of the camera, where you can see it.
            m_scene.transform(entity).position = m_camera.position + m_camera.forward() * 4.0f;
        }
        return entity;
    };
    entt::registry& registry = m_scene.registry();
    Entity created = kNoEntity;
    if (ImGui::MenuItem("Empty")) {
        created = add("Entity");
    }
    ImGui::Separator();
    if (ImGui::MenuItem("Cube")) {
        created = add("Cube");
        registry.emplace<MeshRendererComponent>(created);
    }
    if (ImGui::MenuItem("Plane")) {
        created = add("Plane");
        registry.emplace<MeshRendererComponent>(created).mesh = MeshShape::Plane;
    }
    if (ImGui::MenuItem("Sprite")) {
        created = add("Sprite");
        registry.emplace<SpriteRendererComponent>(created);
    }
    ImGui::Separator();
    for (LightType type : {LightType::Directional, LightType::Point, LightType::Spot}) {
        const std::string name = std::string(lightTypeName(type)) + " Light";
        if (ImGui::MenuItem(name.c_str())) {
            created = add(name.c_str());
            registry.emplace<LightComponent>(created, LightComponent::make(type));
            if (type == LightType::Directional) {
                m_scene.transform(created).rotation = TransformComponent::eulerLookingAlong({-0.45f, -1.0f, -0.35f});
            } else if (type == LightType::Spot) {
                m_scene.transform(created).rotation = {-90.0f, 0.0f, 0.0f};  // straight down
            }
        }
    }
    if (ImGui::MenuItem("Camera")) {
        created = add("Camera");
        // Not primary if there's one already, so adding it doesn't change the game's view.
        const bool first = registry.view<CameraComponent>().empty();
        registry.emplace<CameraComponent>(created).primary = first;
        if (parent == kNoEntity) {
            m_scene.transform(created).position = m_camera.position;
            m_scene.transform(created).rotation = TransformComponent::eulerLookingAlong(m_camera.forward());
        }
    }
    if (created != kNoEntity) {
        recordCreated(created, "Add " + m_scene.info(created).name);
    }
}

// Dropping an entity on another: the middle of the row puts it inside, the
// top and bottom edges put it before or after.
void EditorLayer::handleEntityDrop(Entity target) {
    if (!ImGui::BeginDragDropTarget()) {
        return;
    }
    const ImVec2 min = ImGui::GetItemRectMin();
    const ImVec2 max = ImGui::GetItemRectMax();
    const float where = (ImGui::GetMousePos().y - min.y) / std::max(1.0f, max.y - min.y);
    const bool before = where < 0.25f;
    const bool after = where > 0.75f;
    if (const ImGuiPayload* payload = ImGui::AcceptDragDropPayload(
            kEntityPayload, ImGuiDragDropFlags_AcceptBeforeDelivery | ImGuiDragDropFlags_AcceptNoDrawDefaultRect)) {
        uint64_t id = 0;
        std::memcpy(&id, payload->Data, sizeof(id));
        const Entity dragged = m_scene.find(id);
        if (dragged != kNoEntity && !m_scene.isInside(target, dragged)) {
            ImDrawList* draw = ImGui::GetWindowDrawList();
            const ImU32 color = ImGui::GetColorU32(ImGuiCol_DragDropTarget);
            if (before || after) {
                const float y = before ? min.y : max.y;
                draw->AddLine(ImVec2(min.x, y), ImVec2(max.x, y), color, 2.0f);
            } else {
                draw->AddRect(min, max, color, 0.0f, 0, 2.0f);
            }
            if (payload->IsDelivery()) {
                const Entity parent = before || after ? m_scene.info(target).parent : target;
                int index = -1;
                if (before || after) {
                    index = m_scene.siblingIndex(target) + (after ? 1 : 0);
                    // Taking it out of the same list first shifts what follows.
                    if (m_scene.info(dragged).parent == parent && m_scene.siblingIndex(dragged) < index) {
                        --index;
                    }
                }
                // Not now: we're in the middle of walking the tree.
                m_afterUi = [this, dragged, parent, index] { moveEntity(dragged, parent, index); };
            }
        }
    }
    ImGui::EndDragDropTarget();
}

void EditorLayer::drawEntityNode(Entity entity) {
    const EntityInfo& info = m_scene.info(entity);
    const bool leaf = info.children.empty();
    ImGuiTreeNodeFlags flags = ImGuiTreeNodeFlags_SpanAvailWidth | ImGuiTreeNodeFlags_OpenOnArrow |
                               ImGuiTreeNodeFlags_DefaultOpen;
    if (leaf) {
        flags |= ImGuiTreeNodeFlags_Leaf;
    }
    if (info.id == m_selection) {
        flags |= ImGuiTreeNodeFlags_Selected;
    }
    const auto* light = m_scene.registry().try_get<LightComponent>(entity);
    const bool dim = info.isStatic || (light != nullptr && !light->enabled);
    ImGui::PushID(reinterpret_cast<void*>(static_cast<uintptr_t>(info.id)));
    if (dim) {
        ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled));
    }
    const bool open = ImGui::TreeNodeEx("node", flags, "%s%s", info.name.empty() ? "(unnamed)" : info.name.c_str(),
                                        info.isStatic ? "  (static)" : "");
    if (dim) {
        ImGui::PopStyleColor();
    }

    if (info.isStatic) {
        // Listed so you can see it's there, but not selectable.
        ImGui::SetItemTooltip("Static scenery: it can't be selected or edited.");
    } else {
        if (ImGui::IsItemClicked() || ImGui::IsItemClicked(ImGuiMouseButton_Right)) {
            select(info.id);
        }
        if (ImGui::IsItemHovered() && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) {
            m_afterUi = [this] { focusSelection(); };
        }
        if (ImGui::BeginDragDropSource()) {
            ImGui::SetDragDropPayload(kEntityPayload, &info.id, sizeof(info.id));
            ImGui::TextUnformatted(info.name.c_str());
            ImGui::EndDragDropSource();
        }
        handleEntityDrop(entity);
        if (ImGui::BeginPopupContextItem("context")) {
            // Changes wait until the tree has been drawn (see m_afterUi).
            if (ImGui::BeginMenu("Add child")) {
                drawAddEntityMenu(entity);
                ImGui::EndMenu();
            }
            if (ImGui::MenuItem("Duplicate", "Ctrl+D")) {
                m_afterUi = [this, entity] { duplicateEntity(entity); };
            }
            if (ImGui::MenuItem("Move to top level", nullptr, false, info.parent != kNoEntity)) {
                m_afterUi = [this, entity] { moveEntity(entity, kNoEntity, -1); };
            }
            ImGui::Separator();
            if (ImGui::MenuItem("Delete", "Del")) {
                m_afterUi = [this, entity] { deleteEntity(entity); };
            }
            ImGui::EndPopup();
        }
    }

    if (open) {
        // By index and by value: "Add child" above may have added one.
        const std::vector<Entity> children = m_scene.info(entity).children;
        for (Entity child : children) {
            drawEntityNode(child);
        }
        ImGui::TreePop();
    }
    ImGui::PopID();
}

void EditorLayer::drawHierarchy() {
    if (ImGui::Begin(kHierarchy, &m_showHierarchy)) {
        if (ImGui::Button("Add Entity")) {
            ImGui::OpenPopup("AddEntity");
        }
        if (ImGui::BeginPopup("AddEntity")) {
            drawAddEntityMenu(kNoEntity);
            ImGui::EndPopup();
        }
        ImGui::SameLine();
        ImGui::TextDisabled("%zu", m_scene.size());
        ImGui::Separator();

        const std::vector<Entity> roots = m_scene.roots();
        for (Entity root : roots) {
            drawEntityNode(root);
        }

        // The empty space below: click to deselect, drop to move to the top level.
        const ImVec2 rest = ImGui::GetContentRegionAvail();
        if (rest.x > 0.0f && rest.y > 0.0f) {
            if (ImGui::InvisibleButton("rest", rest)) {
                select(kNoEntity);
            }
            if (ImGui::BeginDragDropTarget()) {
                if (const ImGuiPayload* payload = ImGui::AcceptDragDropPayload(kEntityPayload)) {
                    uint64_t id = 0;
                    std::memcpy(&id, payload->Data, sizeof(id));
                    if (const Entity dragged = m_scene.find(id); dragged != kNoEntity) {
                        moveEntity(dragged, kNoEntity, -1);
                    }
                }
                ImGui::EndDragDropTarget();
            }
        }
    }
    ImGui::End();
}

// An asset path with a list of the project's images to pick from.
bool EditorLayer::drawTextureField(const char* label, std::string& path) {
    bool changed = false;
    if (ImGui::BeginCombo(label, path.empty() ? "(none)" : path.c_str())) {
        if (ImGui::IsWindowAppearing()) {
            m_assetList = findAssets(isImage);
        }
        if (ImGui::Selectable("(none)", path.empty()) && !path.empty()) {
            path.clear();
            changed = true;
        }
        for (const std::string& image : m_assetList) {
            if (ImGui::Selectable(image.c_str(), image == path) && image != path) {
                path = image;
                changed = true;
            }
        }
        ImGui::EndCombo();
    }
    return changed;
}

// Every component of the entity, field by field, from the reflection table.
bool EditorLayer::drawComponents(Entity entity) {
    entt::registry& registry = m_scene.registry();
    bool anyChanged = false;
    for (const ComponentInfo& type : componentRegistry()) {
        void* component = type.get(registry, entity);
        if (component == nullptr) {
            continue;
        }
        ImGui::PushID(type.key);
        bool keep = true;
        if (ImGui::CollapsingHeader(type.label, type.removable ? &keep : nullptr, ImGuiTreeNodeFlags_DefaultOpen)) {
            for (const FieldInfo& field : type.fields) {
                if (field.visible != nullptr && !field.visible(component)) {
                    continue;
                }
                const bool limited = field.min < field.max;
                const ImGuiSliderFlags clamp = limited ? ImGuiSliderFlags_AlwaysClamp : ImGuiSliderFlags_None;
                void* value = field.get != nullptr ? field.get(component) : nullptr;
                auto* f = static_cast<float*>(value);
                bool changed = false;
                switch (field.type) {
                    case FieldType::Bool: changed = ImGui::Checkbox(field.label, static_cast<bool*>(value)); break;
                    case FieldType::Int:
                        changed = ImGui::DragInt(field.label, static_cast<int*>(value), field.speed,
                                                 static_cast<int>(field.min), static_cast<int>(field.max), "%d", clamp);
                        break;
                    case FieldType::Float:
                    case FieldType::Vec2:
                    case FieldType::Vec3: {
                        const int n = field.type == FieldType::Float ? 1 : field.type == FieldType::Vec2 ? 2 : 3;
                        changed = ImGui::DragScalarN(field.label, ImGuiDataType_Float, f, n, field.speed,
                                                     limited ? &field.min : nullptr, limited ? &field.max : nullptr,
                                                     field.format, clamp);
                        break;
                    }
                    case FieldType::Color3: changed = ImGui::ColorEdit3(field.label, f); break;
                    case FieldType::Color4: changed = ImGui::ColorEdit4(field.label, f); break;
                    case FieldType::Texture:
                        changed = drawTextureField(field.label, *static_cast<std::string*>(value));
                        break;
                    case FieldType::Enum: {
                        int current = field.getEnum(component);
                        if (ImGui::Combo(field.label, &current, field.options.data(),
                                         static_cast<int>(field.options.size())) &&
                            current != field.getEnum(component)) {
                            field.setEnum(component, current);
                            changed = true;
                        }
                        break;
                    }
                }
                if (field.tooltip != nullptr) {
                    ImGui::SetItemTooltip("%s", field.tooltip);
                }
                if (changed && field.changed != nullptr) {
                    field.changed(component);
                }
                anyChanged |= changed;
            }
        }
        if (!keep) {
            type.remove(registry, entity);
            anyChanged = true;
        }
        ImGui::PopID();
    }
    return anyChanged;
}

void EditorLayer::drawInspector() {
    if (!ImGui::Begin(kInspector, &m_showInspector)) {
        ImGui::End();
        return;
    }

    if (const Entity entity = selected(); entity != kNoEntity) {
        const uint64_t id = m_scene.info(entity).id;
        const std::string before = entityToJson(m_scene, entity, false);
        const std::string name = m_scene.info(entity).name;
        ImGui::PushID(reinterpret_cast<void*>(static_cast<uintptr_t>(id)));

        // Refill the text box when the name changed some other way (undo,
        // another selection), but not while it's being typed in.
        if (m_nameBufferEntity != id || (name != m_nameBuffer && !m_edit.open)) {
            copyText(m_nameBuffer, name);
            m_nameBufferEntity = id;
        }
        bool changed = false;
        if (ImGui::InputText("Name", m_nameBuffer, sizeof(m_nameBuffer))) {
            m_scene.info(entity).name = m_nameBuffer;
            changed = true;
        }
        ImGui::Spacing();
        changed |= drawComponents(entity);

        ImGui::Spacing();
        if (ImGui::Button("Add Component")) {
            ImGui::OpenPopup("AddComponent");
        }
        if (ImGui::BeginPopup("AddComponent")) {
            bool any = false;
            for (const ComponentInfo& type : componentRegistry()) {
                if (type.get(m_scene.registry(), entity) == nullptr) {
                    any = true;
                    if (ImGui::MenuItem(type.label)) {
                        type.add(m_scene.registry(), entity);
                        changed = true;
                    }
                }
            }
            if (!any) {
                ImGui::TextDisabled("It has every component there is");
            }
            ImGui::EndPopup();
        }
        ImGui::PopID();
        trackEdit(changed, id, before, m_scene.environment, "Edit " + name);
    } else {
        ImGui::TextDisabled("Select an entity: click it in the Viewport\nor in the Scene Hierarchy.");
    }

    ImGui::Spacing();
    ImGui::SeparatorText("Environment");
    const SceneEnvironment environmentBefore = m_scene.environment;
    bool environmentChanged = ImGui::SliderFloat("Ambient", &m_scene.environment.ambient, 0.0f, 1.0f, "%.3f",
                                                 ImGuiSliderFlags_AlwaysClamp);
    environmentChanged |= ImGui::ColorEdit3("Clear color", &m_scene.environment.clearColor.x);
    trackEdit(environmentChanged, 0, {}, environmentBefore, "Edit environment");

    // The editor camera is yours, not the scene's: not undoable, and its
    // speed is remembered in your preferences.
    ImGui::SeparatorText("Editor camera");
    ImGui::SliderFloat("Field of view", &m_camera.fovY, 20.0f, 110.0f, "%.0f deg");
    if (ImGui::SliderFloat("Fly speed", &m_camera.moveSpeed, 0.5f, 30.0f, "%.1f u/s")) {
        m_prefs.flySpeed = m_camera.moveSpeed;
        m_prefsDirty = true;
    }
    ImGui::Text("Position  %.2f, %.2f, %.2f", m_camera.position.x, m_camera.position.y, m_camera.position.z);

    ImGui::End();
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
            m_camera.moveSpeed = m_prefs.flySpeed;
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
        changed |= ImGui::Checkbox("Show light and camera icons", &m_prefs.showLightIcons);
        changed |= ImGui::SliderInt("Undo steps kept", &m_prefs.undoLimit, 10, 1000);

        if (changed) {
            applyPreferences();
            m_prefsDirty = true;
        }
        ImGui::Spacing();
        ImGui::TextDisabled("Saved automatically to\n%s", m_prefsPath.string().c_str());
        if (ImGui::Button("Restore defaults")) {
            m_prefs = Preferences{};
            m_camera.moveSpeed = m_prefs.flySpeed;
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
        static constexpr const char* kGames[] = {"scene", "gem-arena", "sprite-stress"};
        if (ImGui::BeginCombo("Runtime game", m_project.game.c_str())) {
            for (const char* game : kGames) {
                if (ImGui::Selectable(game, m_project.game == game)) {
                    m_project.game = game;
                }
            }
            ImGui::EndCombo();
        }
        ImGui::SetItemTooltip("What AdventureRuntime plays: the startup scene, or a built-in game\n"
                              "(until projects carry their own scripts, milestone 8).");

        if (ImGui::BeginCombo("Startup scene", m_project.scene.empty() ? "(none)" : m_project.scene.c_str())) {
            if (ImGui::IsWindowAppearing()) {
                m_assetList = findAssets(isScene);
            }
            for (const std::string& scene : m_assetList) {
                if (ImGui::Selectable(scene.c_str(), scene == m_project.scene)) {
                    m_project.scene = scene;
                }
            }
            ImGui::EndCombo();
        }
        ImGui::SetItemTooltip("Opened when the editor starts, and what the runtime plays.");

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
            } else {
                log::error("Could not save {}", (m_projectDir / ProjectSettings::kFileName).string());
            }
        }
        ImGui::SameLine();
        if (ImGui::Button("Revert")) {
            std::string error;
            m_project = ProjectSettings{};
            m_project.load(m_projectDir, error);
            copyText(m_projectNameBuffer, m_project.name);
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
        ImGui::Text("Entities: %zu", m_scene.size());
        ImGui::Text("Draw calls: %zu", m_renderer.drawCalls());
        ImGui::Text("Textures: %zu", m_renderer.textureCount());
        ImGui::Text("Undo steps: %zu", m_undo.commands().size());
        ImGui::Text("Viewport: %u x %u", m_viewportTarget->extent.width, m_viewportTarget->extent.height);
        ImGui::Text("Window: %u x %u", frame.swapchainExtent.width, frame.swapchainExtent.height);
    }
    ImGui::End();
}

}  // namespace ae::editor
