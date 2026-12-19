#include "EditorApp.h"

#include <adventure/core/Log.h>
#include <adventure/core/Paths.h>
#include <adventure/render/Screenshot.h>
#include <adventure/render/VkUtils.h>

#include <SDL3/SDL.h>
#include <imgui.h>
#include <imgui_internal.h>  // DockBuilder API for the default layout

#include <glm/common.hpp>
#include <glm/geometric.hpp>
#include <glm/mat4x4.hpp>
#include <glm/vec2.hpp>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <string>

namespace ae::editor {
namespace {

constexpr const char* kViewport = "Viewport";
constexpr const char* kHierarchy = "Scene Hierarchy";
constexpr const char* kInspector = "Inspector";
constexpr const char* kContent = "Content Browser";
constexpr const char* kConsole = "Console";
constexpr const char* kStats = "Stats";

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

}  // namespace

EditorApp::EditorApp(ApplicationDesc desc, std::filesystem::path projectDir)
    : Application(std::move(desc)), m_projectDir(std::move(projectDir)) {}

bool EditorApp::onInit() {
    if (headless() || window() == nullptr) {
        log::error("The editor needs a window; it cannot run headless.");
        return false;
    }

    const std::string ini = (paths::executableDir() / "editor_layout.ini").string();
    m_resetLayout = !std::filesystem::exists(ini);  // first run: build the default layout
    if (!m_imgui.init(vulkan(), *window(), swapchain(), ini)) {
        return false;
    }

    // ImGui only samples the target after the scene pass has rendered it and moved
    // it to SHADER_READ_ONLY in the same frame, so no initial transition is needed.
    if (!m_viewportTarget->create(vulkan(), m_requestedViewportExtent)) {
        return false;
    }
    m_viewportTexture = m_imgui.addTexture(m_viewportTarget->view);

    if (!m_meshPass.init(vulkan()) || !m_scene.init(vulkan(), m_meshPass, m_projectDir)) {
        return false;
    }

    m_contentBrowser.setRoot(m_projectDir / "assets");
    m_contentBrowser.onOpenFile = [this](const std::filesystem::path& path) { openAsset(path); };
    m_shaderRebuilder.init();

    window()->setTitle("AdventureEditor | " + m_projectDir.filename().string());
    log::info("Project: {}", m_projectDir.string());
    log::info("Viewport: hold right mouse to fly (WASD, Q/E, Shift). Drag files onto the window to import them.");
    return true;
}

void EditorApp::onShutdown() {
    m_imgui.removeTexture(m_viewportTexture);
    m_scene.destroy();
    m_meshPass.destroy();
    m_viewportTarget.reset();
    m_imgui.shutdown();
}

void EditorApp::onEvent(const SDL_Event& event) {
    m_imgui.processEvent(event);

    if (event.type == SDL_EVENT_DROP_FILE && event.drop.data != nullptr) {
        m_contentBrowser.importFile(std::filesystem::path(reinterpret_cast<const char8_t*>(event.drop.data)));
    }

    // Start flying when the right button goes down over the viewport; stop on release.
    if (event.type == SDL_EVENT_MOUSE_BUTTON_DOWN && event.button.button == SDL_BUTTON_RIGHT && m_viewportHovered) {
        m_cameraLooking = true;
        SDL_SetWindowRelativeMouseMode(window()->handle(), true);
    } else if (event.type == SDL_EVENT_MOUSE_BUTTON_UP && event.button.button == SDL_BUTTON_RIGHT && m_cameraLooking) {
        m_cameraLooking = false;
        SDL_SetWindowRelativeMouseMode(window()->handle(), false);
    }
}

void EditorApp::onSwapchainRecreated() {
    m_imgui.onSwapchainRecreated(2);
}

void EditorApp::resizeViewportIfNeeded() {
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
    deferredDeletes().push([this, old, texture = m_viewportTexture] {
        m_imgui.removeTexture(texture);
        old->destroy();
    });

    m_viewportTarget = std::make_unique<RenderTarget>();
    m_viewportTarget->create(vulkan(), want);
    m_viewportTexture = m_imgui.addTexture(m_viewportTarget->view);
}

void EditorApp::updateCamera(float dt) {
    float dx = 0.0f;
    float dy = 0.0f;
    SDL_GetRelativeMouseState(&dx, &dy);  // always read, so motion doesn't pile up
    if (!m_cameraLooking) {
        return;  // WASD only moves the camera while flying, so typing in panels is safe
    }
    FlyCameraInput input = readFlyCameraKeys();
    input.lookDelta = {dx, dy};
    m_scene.camera.update(dt, input);
}

void EditorApp::openAsset(const std::filesystem::path& path) {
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
        obj.texture = texture;
        log::info("Applied {} to {}", path.filename().string(), obj.name);
    }
}

void EditorApp::setPlayState(PlayState next) {
    if (m_playState == PlayState::Editing && next == PlayState::Playing) {
        m_editSnapshot = m_scene.objects;  // play mode never changes the edited scene
        log::info("Entering play mode");
    } else if (next == PlayState::Editing && m_playState != PlayState::Editing) {
        m_scene.objects = m_editSnapshot;
        log::info("Exited play mode; scene restored");
    }
    m_playState = next;
}

void EditorApp::onUpdate(const FrameContext& frame) {
    // Resize before building UI so this frame's ImGui::Image uses the new texture.
    resizeViewportIfNeeded();
    m_shaderRebuilder.poll();
    m_meshPass.reloadShadersIfChanged(deferredDeletes());

    updateCamera(frame.deltaTime);
    if (m_playState == PlayState::Playing) {
        m_scene.update(frame.deltaTime);
    }

    const float fps = frame.deltaTime > 0.0f ? 1.0f / frame.deltaTime : 0.0f;
    m_fpsSmoothed = m_fpsSmoothed == 0.0f ? fps : m_fpsSmoothed * 0.95f + fps * 0.05f;

    m_imgui.beginFrame();
    buildUi(frame);
    m_imgui.endFrame();
}

void EditorApp::onRender(FrameContext& frame) {
    VkCommandBuffer cmd = frame.cmd;

    // 1. Scene -> offscreen target, then make it sampleable for the Viewport panel.
    m_scene.buildDrawList(m_drawList);
    const float aspect =
        static_cast<float>(m_viewportTarget->extent.width) / static_cast<float>(m_viewportTarget->extent.height);
    m_meshPass.record(cmd, frame.frameIndex, *m_viewportTarget, m_scene.view(aspect), m_drawList);
    m_viewportTarget->transition(cmd, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);

    // 2. Editor UI -> swapchain.
    vk::transitionImage(cmd, frame.swapchainImage, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
    m_imgui.render(cmd, frame.swapchainView, frame.swapchainExtent);
    vk::transitionImage(cmd, frame.swapchainImage, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
                        VK_IMAGE_LAYOUT_PRESENT_SRC_KHR);
}

// ---------------------------------------------------------------------------
// UI
// ---------------------------------------------------------------------------

void EditorApp::buildUi(const FrameContext& frame) {
    drawMenuBar();

    const ImGuiID dockspace = ImGui::DockSpaceOverViewport(0, ImGui::GetMainViewport());
    if (m_resetLayout) {
        setupDefaultLayout(dockspace);
        m_resetLayout = false;
    }

    drawViewport();
    if (m_showHierarchy) drawHierarchy();
    if (m_showInspector) drawInspector();
    if (m_showContent) m_contentBrowser.draw(&m_showContent, window()->handle());
    if (m_showConsole) drawConsole();
    if (m_showStats) drawStats(frame);
    if (m_showDemo) ImGui::ShowDemoWindow(&m_showDemo);
}

void EditorApp::setupDefaultLayout(ImGuiID dockspaceId) {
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
    ImGui::DockBuilderDockWindow(kInspector, right);
    ImGui::DockBuilderDockWindow(kContent, bottom);
    ImGui::DockBuilderDockWindow(kConsole, bottom);
    ImGui::DockBuilderFinish(dockspaceId);
}

void EditorApp::drawMenuBar() {
    if (!ImGui::BeginMainMenuBar()) {
        return;
    }
    if (ImGui::BeginMenu("File")) {
        if (ImGui::MenuItem("Import Asset...")) {
            m_contentBrowser.openImportDialog(window()->handle());
        }
        if (ImGui::MenuItem("Save Viewport Screenshot")) {
            vkDeviceWaitIdle(vulkan().device);
            saveRenderTargetPng(vulkan(), *m_viewportTarget, m_projectDir / "viewport.png");
        }
        ImGui::Separator();
        if (ImGui::MenuItem("Exit", "Alt+F4")) {
            requestQuit();
        }
        ImGui::EndMenu();
    }
    if (ImGui::BeginMenu("View")) {
        ImGui::MenuItem(kHierarchy, nullptr, &m_showHierarchy);
        ImGui::MenuItem(kInspector, nullptr, &m_showInspector);
        ImGui::MenuItem(kContent, nullptr, &m_showContent);
        ImGui::MenuItem(kConsole, nullptr, &m_showConsole);
        ImGui::MenuItem(kStats, nullptr, &m_showStats);
        ImGui::Separator();
        ImGui::MenuItem("Light Icon", nullptr, &m_showLightIcon);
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
        if (ImGui::MenuItem("Reset Camera")) {
            m_scene.camera = FlyCamera{};
        }
        ImGui::EndMenu();
    }

    drawToolbar();
    ImGui::EndMainMenuBar();
}

void EditorApp::drawToolbar() {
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

void EditorApp::drawViewport() {
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
    if (ImGui::Begin(kViewport)) {
        const ImVec2 origin = ImGui::GetCursorPos();  // top-left of the content area, below the tab bar
        const ImVec2 avail = ImGui::GetContentRegionAvail();
        m_requestedViewportExtent = {static_cast<uint32_t>(std::max(1.0f, avail.x)),
                                     static_cast<uint32_t>(std::max(1.0f, avail.y))};
        if (m_viewportTexture != VK_NULL_HANDLE) {
            ImGui::Image(static_cast<ImTextureID>(reinterpret_cast<uintptr_t>(m_viewportTexture)), avail);
            m_viewportHovered = ImGui::IsItemHovered();
            if (m_showLightIcon) {
                drawLightIcon(ImGui::GetItemRectMin(), ImGui::GetItemRectSize());
            }
        }

        ImGui::SetCursorPos(ImVec2(origin.x + 10, origin.y + 8));
        if (m_playState != PlayState::Editing) {
            ImGui::TextColored(ImVec4(0.4f, 1.0f, 0.5f, 1.0f),
                               m_playState == PlayState::Playing ? "PLAYING" : "PAUSED");
        } else if (!m_cameraLooking) {
            ImGui::TextDisabled("Hold right mouse to fly");
        }
    } else {
        m_viewportHovered = false;
    }
    ImGui::End();
    ImGui::PopStyleVar();
}

// Draws the directional light as a sun icon at lightIconPosition, with an
// arrow showing the way the light travels. It's a 2D overlay on top of the
// viewport image: we project the 3D points to pixels with the same matrices
// the scene was rendered with, so the icon stays put as the camera moves.
// It is always drawn on top (not hidden behind objects), like editor icons
// in most engines, so the light can be found from anywhere.
void EditorApp::drawLightIcon(const ImVec2& imageMin, const ImVec2& imageSize) {
    if (imageSize.x < 1.0f || imageSize.y < 1.0f) {
        return;
    }
    const FlyCamera& camera = m_scene.camera;
    const glm::mat4 viewProj = camera.projection(imageSize.x / imageSize.y) * camera.view();

    // World position -> viewport pixels. Returns false if the point is behind
    // the camera. (The projection already flips Y for Vulkan, so NDC +Y is
    // down, the same way as screen pixels.)
    auto toScreen = [&](const glm::vec3& world, ImVec2& out) {
        const glm::vec4 clip = viewProj * glm::vec4(world, 1.0f);
        if (clip.w <= camera.nearPlane) {
            return false;
        }
        const glm::vec2 ndc = glm::vec2(clip) / clip.w;
        out = ImVec2(imageMin.x + (ndc.x * 0.5f + 0.5f) * imageSize.x, imageMin.y + (ndc.y * 0.5f + 0.5f) * imageSize.y);
        return true;
    };

    const glm::vec3 origin = m_scene.lightIconPosition;
    ImVec2 center;
    if (!toScreen(origin, center)) {
        return;
    }

    ImDrawList* draw = ImGui::GetWindowDrawList();
    draw->PushClipRect(imageMin, ImVec2(imageMin.x + imageSize.x, imageMin.y + imageSize.y), true);

    const glm::vec3 c = glm::clamp(m_scene.lightColor, 0.0f, 1.0f);
    const ImU32 fill = ImGui::ColorConvertFloat4ToU32(ImVec4(c.r, c.g, c.b, 1.0f));
    const ImU32 ink = IM_COL32(255, 200, 40, 255);
    const ImU32 shadow = IM_COL32(0, 0, 0, 160);

    // Direction arrow: from the icon along lightDirection, 2 world units long.
    const float len = glm::length(m_scene.lightDirection);
    if (len > 1e-4f) {
        ImVec2 tip;
        if (toScreen(origin + m_scene.lightDirection / len * 2.0f, tip)) {
            const ImVec2 d(tip.x - center.x, tip.y - center.y);
            const float pixels = std::sqrt(d.x * d.x + d.y * d.y);
            if (pixels > 20.0f) {  // skip when it points almost straight at or away from the camera
                const ImVec2 u(d.x / pixels, d.y / pixels);
                const ImVec2 start(center.x + u.x * 16.0f, center.y + u.y * 16.0f);
                const ImVec2 left(tip.x - u.x * 10.0f - u.y * 6.0f, tip.y - u.y * 10.0f + u.x * 6.0f);
                const ImVec2 right(tip.x - u.x * 10.0f + u.y * 6.0f, tip.y - u.y * 10.0f - u.x * 6.0f);
                draw->AddLine(start, tip, shadow, 4.0f);
                draw->AddLine(start, tip, ink, 2.0f);
                draw->AddTriangleFilled(tip, left, right, ink);
            }
        }
    }

    // Sun: a disc in the light's color with eight rays.
    constexpr float kRadius = 8.0f;
    for (int i = 0; i < 8; ++i) {
        const float a = static_cast<float>(i) * (3.14159265f / 4.0f);
        const ImVec2 dir(std::cos(a), std::sin(a));
        const ImVec2 p0(center.x + dir.x * (kRadius + 3.0f), center.y + dir.y * (kRadius + 3.0f));
        const ImVec2 p1(center.x + dir.x * (kRadius + 8.0f), center.y + dir.y * (kRadius + 8.0f));
        draw->AddLine(p0, p1, shadow, 4.0f);
        draw->AddLine(p0, p1, ink, 2.0f);
    }
    draw->AddCircleFilled(center, kRadius + 1.5f, shadow);
    draw->AddCircleFilled(center, kRadius, fill);
    draw->AddCircle(center, kRadius, ink, 0, 2.0f);
    draw->PopClipRect();

    // Hovering the icon shows exactly where it is and where it points.
    const ImVec2 mouse = ImGui::GetIO().MousePos;
    const float mx = mouse.x - center.x;
    const float my = mouse.y - center.y;
    if (m_viewportHovered && !m_cameraLooking && mx * mx + my * my <= 18.0f * 18.0f) {
        ImGui::BeginTooltip();
        ImGui::TextUnformatted("Directional light");
        ImGui::Text("Icon at   %.2f, %.2f, %.2f", origin.x, origin.y, origin.z);
        ImGui::Text("Direction %.2f, %.2f, %.2f", m_scene.lightDirection.x, m_scene.lightDirection.y,
                    m_scene.lightDirection.z);
        ImGui::TextDisabled("Lights the whole scene from its direction;\nthe icon's position doesn't change the lighting.");
        ImGui::EndTooltip();
    }
}

void EditorApp::drawHierarchy() {
    if (ImGui::Begin(kHierarchy, &m_showHierarchy)) {
        if (ImGui::TreeNodeEx("Scene", ImGuiTreeNodeFlags_DefaultOpen)) {
            for (int i = 0; i < static_cast<int>(m_scene.objects.size()); ++i) {
                ImGuiTreeNodeFlags flags = ImGuiTreeNodeFlags_Leaf | ImGuiTreeNodeFlags_NoTreePushOnOpen |
                                           ImGuiTreeNodeFlags_SpanAvailWidth;
                if (i == m_selected) {
                    flags |= ImGuiTreeNodeFlags_Selected;
                }
                ImGui::TreeNodeEx(reinterpret_cast<void*>(static_cast<intptr_t>(i)), flags, "%s",
                                  m_scene.objects[static_cast<size_t>(i)].name.c_str());
                if (ImGui::IsItemClicked()) {
                    m_selected = i;
                }
            }
            ImGui::TreePop();
        }
        ImGui::Spacing();
        ImGui::TextDisabled("Full entities and scene files: milestone 6.");
    }
    ImGui::End();
}

void EditorApp::drawInspector() {
    if (!ImGui::Begin(kInspector, &m_showInspector)) {
        ImGui::End();
        return;
    }

    if (m_selected >= 0 && m_selected < static_cast<int>(m_scene.objects.size())) {
        SceneObject& obj = m_scene.objects[static_cast<size_t>(m_selected)];
        ImGui::SeparatorText(obj.name.c_str());
        ImGui::DragFloat3("Position", &obj.position.x, 0.05f);
        ImGui::DragFloat3("Rotation", &obj.rotation.x, 0.5f, -360.0f, 360.0f, "%.1f");
        ImGui::DragFloat("Scale", &obj.scale, 0.01f, 0.01f, 100.0f);
        ImGui::ColorEdit3("Tint", &obj.tint.x);
        ImGui::DragFloat("Spin (play)", &obj.spinSpeed, 0.5f, -720.0f, 720.0f, "%.0f deg/s");

        const auto& textures = m_scene.textures();
        const int current = std::clamp(obj.texture, 0, static_cast<int>(textures.size()) - 1);
        if (ImGui::BeginCombo("Texture", textureLabel(textures[static_cast<size_t>(current)]).c_str())) {
            for (int i = 0; i < static_cast<int>(textures.size()); ++i) {
                if (ImGui::Selectable(textureLabel(textures[static_cast<size_t>(i)]).c_str(), i == current)) {
                    obj.texture = i;
                }
            }
            ImGui::EndCombo();
        }
        ImGui::TextDisabled("Tip: double-click an image in the Content Browser to apply it.");
    } else {
        ImGui::TextDisabled("Select an object in the Scene Hierarchy.");
    }

    ImGui::SeparatorText("Lighting");
    ImGui::DragFloat3("Light direction", &m_scene.lightDirection.x, 0.01f, -1.0f, 1.0f);
    ImGui::DragFloat3("Icon position", &m_scene.lightIconPosition.x, 0.05f);
    ImGui::SetItemTooltip("Where the viewport shows the light. A directional light has no real position,\n"
                          "so moving this doesn't change the lighting.");
    ImGui::ColorEdit3("Light color", &m_scene.lightColor.x);
    ImGui::SliderFloat("Ambient", &m_scene.ambient, 0.0f, 1.0f);
    ImGui::ColorEdit3("Clear color", &m_scene.clearColor.x);

    ImGui::SeparatorText("Camera");
    ImGui::SliderFloat("Field of view", &m_scene.camera.fovY, 20.0f, 110.0f, "%.0f deg");
    ImGui::SliderFloat("Fly speed", &m_scene.camera.moveSpeed, 0.5f, 30.0f, "%.1f u/s");
    ImGui::Text("Position  %.2f, %.2f, %.2f", m_scene.camera.position.x, m_scene.camera.position.y,
                m_scene.camera.position.z);

    ImGui::End();
}

void EditorApp::drawConsole() {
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

void EditorApp::drawStats(const FrameContext& frame) {
    if (ImGui::Begin(kStats, &m_showStats)) {
        ImGui::Text("GPU: %s", vulkan().deviceName.c_str());
        ImGui::Text("FPS: %.0f (%.2f ms)", m_fpsSmoothed, m_fpsSmoothed > 0 ? 1000.0f / m_fpsSmoothed : 0.0f);
        ImGui::Text("Frame: %llu", static_cast<unsigned long long>(frame.frameNumber));
        ImGui::Text("Draw calls: %zu", m_drawList.size());
        ImGui::Text("Textures: %zu", m_scene.textures().size());
        ImGui::Text("Viewport: %u x %u", m_viewportTarget->extent.width, m_viewportTarget->extent.height);
        ImGui::Text("Window: %u x %u", frame.swapchainExtent.width, frame.swapchainExtent.height);
    }
    ImGui::End();
}

}  // namespace ae::editor
