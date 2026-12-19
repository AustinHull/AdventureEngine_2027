#include "EditorLayer.h"

#include <adventure/core/Log.h>
#include <adventure/core/Paths.h>
#include <adventure/core/Profile.h>
#include <adventure/render/Screenshot.h>
#include <adventure/render/VkUtils.h>

#include <SDL3/SDL.h>
#include <imgui.h>
#include <imgui_internal.h>  // DockBuilder API for the default layout

#include <glm/common.hpp>
#include <glm/geometric.hpp>
#include <glm/mat4x4.hpp>
#include <glm/trigonometric.hpp>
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

EditorLayer::EditorLayer(std::filesystem::path projectDir) : Layer("Editor"), m_projectDir(std::move(projectDir)) {}

bool EditorLayer::onAttach() {
    if (app().headless() || app().window() == nullptr) {
        log::error("The editor needs a window; it cannot run headless.");
        return false;
    }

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

    if (!m_meshPass.init(app().vulkan()) || !m_scene.init(app().vulkan(), m_meshPass, m_projectDir)) {
        return false;
    }

    m_contentBrowser.setRoot(m_projectDir / "assets");
    m_contentBrowser.onOpenFile = [this](const std::filesystem::path& path) { openAsset(path); };
    m_shaderRebuilder.init();

    app().window()->setTitle("AdventureEditor | " + m_projectDir.filename().string());
    log::info("Project: {}", m_projectDir.string());
    log::info("Viewport: hold right mouse to fly (WASD, Q/E, Shift). Drag files onto the window to import them.");
    return true;
}

void EditorLayer::onDetach() {
    m_imgui.removeTexture(m_viewportTexture);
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

// While flying, the cursor must stay put and the UI must ignore the mouse.
// In relative mode SDL hides the cursor and reports raw movement, but it
// still moves a hidden "virtual" cursor by the same amount, passes that
// position to ImGui (which then highlights whatever panel it crosses), and
// on exit leaves the real cursor wherever the virtual one ended up. On some
// systems (X11) the hidden system cursor really moves too, and reappears if
// it leaves the window. So: switch ImGui's mouse handling off, pin the
// system cursor to a 2x2 pixel box where it was (raw movement still arrives,
// it just can't move the cursor), and put everything back when flying ends.
void EditorLayer::startCameraLook(float x, float y) {
    m_cameraLooking = true;
    m_lookStartCursor = {x, y};
    ImGui::GetIO().ConfigFlags |= ImGuiConfigFlags_NoMouse | ImGuiConfigFlags_NoMouseCursorChange;
    SDL_Window* window = app().window()->handle();
    const SDL_Rect pin{static_cast<int>(x) - 1, static_cast<int>(y) - 1, 2, 2};
    SDL_SetWindowMouseRect(window, &pin);
    SDL_SetWindowRelativeMouseMode(window, true);
}

void EditorLayer::stopCameraLook() {
    m_cameraLooking = false;
    SDL_Window* window = app().window()->handle();
    SDL_SetWindowRelativeMouseMode(window, false);
    SDL_SetWindowMouseRect(window, nullptr);
    SDL_WarpMouseInWindow(window, m_lookStartCursor.x, m_lookStartCursor.y);
    ImGuiIO& io = ImGui::GetIO();
    io.ConfigFlags &= ~(ImGuiConfigFlags_NoMouse | ImGuiConfigFlags_NoMouseCursorChange);
    io.AddMousePosEvent(m_lookStartCursor.x, m_lookStartCursor.y);  // so ImGui doesn't use the drifted position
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

void EditorLayer::updateCamera(float dt) {
    // Keyboard and mouse fly the camera only while the right button is held,
    // so typing in panels never moves it. A gamepad flies it whenever the
    // Viewport panel has focus.
    const FlyCameraSources sources{
        .keyboard = m_cameraLooking,
        .mouse = m_cameraLooking,
        .gamepad = m_cameraLooking || m_viewportFocused,
    };
    m_scene.camera.update(dt, readFlyCameraInput(app().input(), sources));
}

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
        obj.texture = texture;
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
    // Resize before building UI so this frame's ImGui::Image uses the new texture.
    resizeViewportIfNeeded();
    m_shaderRebuilder.poll();
    m_meshPass.reloadShadersIfChanged(app().deferredDeletes());

    updateCamera(frame.deltaTime);

    const float fps = frame.deltaTime > 0.0f ? 1.0f / frame.deltaTime : 0.0f;
    m_fpsSmoothed = m_fpsSmoothed == 0.0f ? fps : m_fpsSmoothed * 0.95f + fps * 0.05f;

    m_imgui.beginFrame();
    buildUi(frame);
    m_imgui.endFrame();
}

void EditorLayer::onRender(FrameContext& frame) {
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

void EditorLayer::buildUi(const FrameContext& frame) {
    AE_PROFILE_FUNCTION();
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
    if (m_showDemo) ImGui::ShowDemoWindow(&m_showDemo);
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
        if (ImGui::MenuItem("Exit", "Alt+F4")) {
            app().requestQuit();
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
        ImGui::MenuItem("Light Icons", nullptr, &m_showLightIcons);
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

void EditorLayer::drawViewport() {
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
    if (ImGui::Begin(kViewport)) {
        const ImVec2 origin = ImGui::GetCursorPos();  // top-left of the content area, below the tab bar
        const ImVec2 avail = ImGui::GetContentRegionAvail();
        m_requestedViewportExtent = {static_cast<uint32_t>(std::max(1.0f, avail.x)),
                                     static_cast<uint32_t>(std::max(1.0f, avail.y))};
        if (m_viewportTexture != VK_NULL_HANDLE) {
            ImGui::Image(static_cast<ImTextureID>(reinterpret_cast<uintptr_t>(m_viewportTexture)), avail);
            m_viewportHovered = ImGui::IsItemHovered();
            m_viewportFocused = ImGui::IsWindowFocused();
            if (m_showLightIcons) {
                drawLightIcons(ImGui::GetItemRectMin(), ImGui::GetItemRectSize());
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
        m_viewportFocused = false;
    }
    ImGui::End();
    ImGui::PopStyleVar();
}

// Draws every light as an icon over the viewport image: a sun for directional
// lights, a bulb for point lights and a bulb with a cone for spot lights. It's
// a 2D overlay: 3D points are projected to pixels with the same matrices the
// scene was rendered with, so the icons stay put as the camera moves. Icons
// are always drawn on top (not hidden behind objects), like editor icons in
// most engines, so every light can be found from anywhere.
//
// The selected light also shows its shape in the world: a point light's range
// as three circles, a spot light's cone out to its range.
void EditorLayer::drawLightIcons(const ImVec2& imageMin, const ImVec2& imageSize) {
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

    ImDrawList* draw = ImGui::GetWindowDrawList();
    const ImU32 shadow = IM_COL32(0, 0, 0, 160);

    // A 3D line, skipped if either end is behind the camera.
    auto line3d = [&](const glm::vec3& a, const glm::vec3& b, ImU32 color) {
        ImVec2 pa;
        ImVec2 pb;
        if (toScreen(a, pa) && toScreen(b, pb)) {
            draw->AddLine(pa, pb, color, 1.5f);
        }
    };
    // A 2D arrow from `from` toward `to`, starting a little outside the icon.
    auto arrow2d = [&](const ImVec2& from, const ImVec2& to, ImU32 color) {
        const ImVec2 d(to.x - from.x, to.y - from.y);
        const float pixels = std::sqrt(d.x * d.x + d.y * d.y);
        if (pixels < 20.0f) {
            return;  // pointing almost straight at or away from the camera
        }
        const ImVec2 u(d.x / pixels, d.y / pixels);
        const ImVec2 start(from.x + u.x * 16.0f, from.y + u.y * 16.0f);
        const ImVec2 left(to.x - u.x * 10.0f - u.y * 6.0f, to.y - u.y * 10.0f + u.x * 6.0f);
        const ImVec2 right(to.x - u.x * 10.0f + u.y * 6.0f, to.y - u.y * 10.0f - u.x * 6.0f);
        draw->AddLine(start, to, shadow, 4.0f);
        draw->AddLine(start, to, color, 2.0f);
        draw->AddTriangleFilled(to, left, right, color);
    };

    draw->PushClipRect(imageMin, ImVec2(imageMin.x + imageSize.x, imageMin.y + imageSize.y), true);

    const ImVec2 mouse = ImGui::GetIO().MousePos;
    const bool canPoint = m_viewportHovered && !m_cameraLooking;
    int hovered = -1;
    float hoveredDist2 = 18.0f * 18.0f;

    for (int i = 0; i < static_cast<int>(m_scene.lights.size()); ++i) {
        const Light& light = m_scene.lights[static_cast<size_t>(i)];
        ImVec2 center;
        if (!toScreen(light.position, center)) {
            continue;
        }
        const bool selected = i == m_selectedLight;
        const glm::vec3 c = glm::clamp(light.color, 0.0f, 1.0f);
        const ImU32 fill = light.enabled ? ImGui::ColorConvertFloat4ToU32(ImVec4(c.r, c.g, c.b, 1.0f))
                                         : IM_COL32(90, 90, 90, 255);
        const ImU32 ink = !light.enabled ? IM_COL32(150, 150, 150, 255)
                          : selected     ? IM_COL32(255, 255, 255, 255)
                                         : IM_COL32(255, 200, 40, 255);
        const ImU32 shape = light.enabled ? IM_COL32(255, 200, 40, 170) : IM_COL32(150, 150, 150, 120);

        const float len = glm::length(light.direction);
        const glm::vec3 dir = len > 1e-4f ? light.direction / len : glm::vec3(0, -1, 0);

        // The selected light's reach: exactly where the shader's light falls
        // to zero (see lightReachOutline).
        if (selected) {
            for (const Polyline& line : lightReachOutline(light, camera.position)) {
                for (size_t p = 1; p < line.size(); ++p) {
                    line3d(line[p - 1], line[p], shape);
                }
            }
        }

        // Directional and spot lights point somewhere: show it with an arrow.
        if (light.type != LightType::Point) {
            ImVec2 tip;
            if (toScreen(light.position + dir * 2.0f, tip)) {
                arrow2d(center, tip, ink);
            }
        }

        constexpr float kRadius = 8.0f;
        if (light.type == LightType::Directional) {
            // Sun: a disc with eight rays.
            for (int r = 0; r < 8; ++r) {
                const float a = static_cast<float>(r) * (3.14159265f / 4.0f);
                const ImVec2 d(std::cos(a), std::sin(a));
                const ImVec2 p0(center.x + d.x * (kRadius + 3.0f), center.y + d.y * (kRadius + 3.0f));
                const ImVec2 p1(center.x + d.x * (kRadius + 8.0f), center.y + d.y * (kRadius + 8.0f));
                draw->AddLine(p0, p1, shadow, 4.0f);
                draw->AddLine(p0, p1, ink, 2.0f);
            }
        } else {
            // Bulb: a disc with a soft glow ring around it.
            draw->AddCircle(center, kRadius + 6.0f, shadow, 0, 4.0f);
            draw->AddCircle(center, kRadius + 6.0f, ink, 0, 1.5f);
        }
        draw->AddCircleFilled(center, kRadius + 1.5f, shadow);
        draw->AddCircleFilled(center, kRadius, fill);
        draw->AddCircle(center, kRadius, ink, 0, 2.0f);
        if (light.type == LightType::Spot) {
            // A small cone mark inside the bulb tells spot from point at a glance.
            draw->AddTriangleFilled(ImVec2(center.x, center.y - 4.0f), ImVec2(center.x - 4.5f, center.y + 4.0f),
                                    ImVec2(center.x + 4.5f, center.y + 4.0f), ink);
        }

        const float mx = mouse.x - center.x;
        const float my = mouse.y - center.y;
        if (canPoint && mx * mx + my * my <= hoveredDist2) {
            hovered = i;
            hoveredDist2 = mx * mx + my * my;
        }
    }
    draw->PopClipRect();

    if (hovered < 0) {
        return;
    }
    // Click an icon to select that light; hover to see exactly where it is.
    if (ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
        m_selectedLight = hovered;
        m_selected = -1;
    }
    const Light& light = m_scene.lights[static_cast<size_t>(hovered)];
    ImGui::BeginTooltip();
    ImGui::Text("%s  (%s light%s)", light.name.c_str(), lightTypeName(light.type), light.enabled ? "" : ", off");
    ImGui::Text("%s %.2f, %.2f, %.2f", light.type == LightType::Directional ? "Icon at " : "Position", light.position.x,
                light.position.y, light.position.z);
    if (light.type != LightType::Point) {
        ImGui::Text("Direction %.2f, %.2f, %.2f", light.direction.x, light.direction.y, light.direction.z);
    }
    if (light.type == LightType::Directional) {
        ImGui::TextDisabled("Lights the whole scene from its direction;\nthe icon's position doesn't change the lighting.");
    } else {
        ImGui::Text("Range     %.1f", light.range);
    }
    ImGui::TextDisabled("Click to select");
    ImGui::EndTooltip();
}

void EditorLayer::drawHierarchy() {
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
                    m_selectedLight = -1;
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
                    m_selectedLight = i;
                    m_selected = -1;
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
                    const glm::vec3 where = m_scene.camera.position + m_scene.camera.forward() * 4.0f;
                    m_scene.lights.push_back(Light::make(type, where));
                    m_selectedLight = static_cast<int>(m_scene.lights.size()) - 1;
                    m_selected = -1;
                }
            }
            ImGui::EndPopup();
        }
        ImGui::Spacing();
        ImGui::TextDisabled("Full entities and scene files: milestone 6.");
    }
    ImGui::End();
}

void EditorLayer::drawInspector() {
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
    } else if (m_selectedLight >= 0 && m_selectedLight < static_cast<int>(m_scene.lights.size())) {
        drawLightInspector(m_scene.lights[static_cast<size_t>(m_selectedLight)]);
    } else {
        ImGui::TextDisabled("Select an object or light in the Scene Hierarchy,\nor click a light's icon in the Viewport.");
    }

    ImGui::SeparatorText("Environment");
    ImGui::SliderFloat("Ambient", &m_scene.ambient, 0.0f, 1.0f);
    ImGui::ColorEdit3("Clear color", &m_scene.clearColor.x);

    ImGui::SeparatorText("Camera");
    ImGui::SliderFloat("Field of view", &m_scene.camera.fovY, 20.0f, 110.0f, "%.0f deg");
    ImGui::SliderFloat("Fly speed", &m_scene.camera.moveSpeed, 0.5f, 30.0f, "%.1f u/s");
    ImGui::Text("Position  %.2f, %.2f, %.2f", m_scene.camera.position.x, m_scene.camera.position.y,
                m_scene.camera.position.z);

    ImGui::End();
}

void EditorLayer::drawLightInspector(Light& light) {
    ImGui::SeparatorText(light.name.c_str());
    ImGui::Checkbox("Enabled", &light.enabled);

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
    ImGui::DragFloat("Intensity", &light.intensity, 0.05f, 0.0f, 100.0f, "%.2f");

    if (light.type == LightType::Directional) {
        ImGui::DragFloat3("Icon position", &light.position.x, 0.05f);
        ImGui::SetItemTooltip("Where the Viewport shows the light. A directional light has no real position,\n"
                              "so moving this doesn't change the lighting.");
    } else {
        ImGui::DragFloat3("Position", &light.position.x, 0.05f);
    }
    if (light.type != LightType::Point) {
        ImGui::DragFloat3("Direction", &light.direction.x, 0.01f, -1.0f, 1.0f);
        ImGui::SetItemTooltip("The way the light travels. Only its direction matters, not its length.");
    }
    if (light.type != LightType::Directional) {
        ImGui::DragFloat("Range", &light.range, 0.05f, 0.1f, 200.0f, "%.1f");
        ImGui::SetItemTooltip("The light fades to nothing at this distance.");
    }
    if (light.type == LightType::Spot) {
        ImGui::DragFloat("Inner angle", &light.innerConeDegrees, 0.2f, 0.0f, 89.0f, "%.1f deg");
        ImGui::SetItemTooltip("Full brightness inside this angle from the center of the cone.");
        ImGui::DragFloat("Outer angle", &light.outerConeDegrees, 0.2f, 1.0f, 89.0f, "%.1f deg");
        ImGui::SetItemTooltip("The light fades out between the inner and outer angles.");
        light.innerConeDegrees = std::min(light.innerConeDegrees, light.outerConeDegrees);
    }

    ImGui::Spacing();
    if (ImGui::Button("Delete Light")) {
        m_scene.lights.erase(m_scene.lights.begin() + m_selectedLight);
        m_selectedLight = -1;
    }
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
        ImGui::Text("Viewport: %u x %u", m_viewportTarget->extent.width, m_viewportTarget->extent.height);
        ImGui::Text("Window: %u x %u", frame.swapchainExtent.width, frame.swapchainExtent.height);
    }
    ImGui::End();
}

}  // namespace ae::editor
