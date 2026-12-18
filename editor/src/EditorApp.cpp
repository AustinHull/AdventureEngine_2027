#include "EditorApp.h"

#include <adventure/core/Log.h>
#include <adventure/core/Paths.h>
#include <adventure/render/Screenshot.h>
#include <adventure/render/VkUtils.h>

#include <SDL3/SDL.h>
#include <imgui.h>
#include <imgui_internal.h>  // DockBuilder API for the default layout

#include <algorithm>
#include <cmath>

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

    if (!m_viewportTarget.create(vulkan(), m_requestedViewportExtent)) {
        return false;
    }
    // Put it in the layout ImGui samples from before registering it.
    vulkan().immediateSubmit(
        [&](VkCommandBuffer cmd) { m_viewportTarget.transition(cmd, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL); });
    m_viewportTexture = m_imgui.addTexture(m_viewportTarget.view);

    if (!m_triangle.init(vulkan(), RenderTarget::kFormat)) {
        return false;
    }

    m_contentBrowser.setRoot(m_projectDir / "assets");
    window()->setTitle("AdventureEditor | " + m_projectDir.filename().string());
    log::info("Project: {}", m_projectDir.string());
    log::info("Drag files onto the window to import them into assets/");
    return true;
}

void EditorApp::onShutdown() {
    m_imgui.removeTexture(m_viewportTexture);
    m_triangle.destroy();
    m_viewportTarget.destroy();
    m_imgui.shutdown();
}

void EditorApp::onEvent(const SDL_Event& event) {
    m_imgui.processEvent(event);

    if (event.type == SDL_EVENT_DROP_FILE && event.drop.data != nullptr) {
        m_contentBrowser.importFile(std::filesystem::path(reinterpret_cast<const char8_t*>(event.drop.data)));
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
    if (want.width == m_viewportTarget.extent.width && want.height == m_viewportTarget.extent.height) {
        return;
    }

    // The old image may still be in use by frames in flight.
    vkDeviceWaitIdle(vulkan().device);
    m_imgui.removeTexture(m_viewportTexture);
    m_viewportTarget.create(vulkan(), want);
    vulkan().immediateSubmit(
        [&](VkCommandBuffer cmd) { m_viewportTarget.transition(cmd, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL); });
    m_viewportTexture = m_imgui.addTexture(m_viewportTarget.view);
}

void EditorApp::onUpdate(const FrameContext& frame) {
    // Resize before building UI so this frame's ImGui::Image uses the new texture.
    resizeViewportIfNeeded();

    if (m_playState == PlayState::Playing) {
        m_params.rotation += m_spinSpeed * frame.deltaTime;
    } else if (m_playState == PlayState::Editing) {
        m_params.rotation = m_editRotation;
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
    m_triangle.record(cmd, m_viewportTarget, m_params);
    m_viewportTarget.transition(cmd, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);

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
            saveRenderTargetPng(vulkan(), m_viewportTarget, m_projectDir / "viewport.png");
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
        ImGui::MenuItem("ImGui Demo", nullptr, &m_showDemo);
        if (ImGui::MenuItem("Reset Layout")) {
            m_resetLayout = true;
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
        if (editing) log::info("Entering play mode");
        m_playState = PlayState::Playing;
    }
    ImGui::EndDisabled();

    ImGui::BeginDisabled(m_playState != PlayState::Playing);
    if (ImGui::Button(" Pause ")) {
        m_playState = PlayState::Paused;
    }
    ImGui::EndDisabled();

    ImGui::BeginDisabled(editing);
    if (ImGui::Button(" Stop ")) {
        // Play mode never changes the edited scene: stopping restores it.
        m_playState = PlayState::Editing;
        log::info("Exited play mode; scene restored");
    }
    ImGui::EndDisabled();
}

void EditorApp::drawViewport() {
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
    if (ImGui::Begin(kViewport)) {
        const ImVec2 avail = ImGui::GetContentRegionAvail();
        m_requestedViewportExtent = {static_cast<uint32_t>(std::max(1.0f, avail.x)),
                                     static_cast<uint32_t>(std::max(1.0f, avail.y))};
        if (m_viewportTexture != VK_NULL_HANDLE) {
            ImGui::Image(static_cast<ImTextureID>(reinterpret_cast<uintptr_t>(m_viewportTexture)), avail);
        }

        if (m_playState != PlayState::Editing) {
            ImGui::SetCursorPos(ImVec2(10, 10));
            ImGui::TextColored(ImVec4(0.4f, 1.0f, 0.5f, 1.0f),
                               m_playState == PlayState::Playing ? "PLAYING" : "PAUSED");
        }
    }
    ImGui::End();
    ImGui::PopStyleVar();
}

void EditorApp::drawHierarchy() {
    if (ImGui::Begin(kHierarchy, &m_showHierarchy)) {
        if (ImGui::TreeNodeEx("Scene", ImGuiTreeNodeFlags_DefaultOpen)) {
            ImGui::TreeNodeEx("Main Camera", ImGuiTreeNodeFlags_Leaf | ImGuiTreeNodeFlags_NoTreePushOnOpen);
            ImGui::TreeNodeEx("Triangle", ImGuiTreeNodeFlags_Leaf | ImGuiTreeNodeFlags_NoTreePushOnOpen |
                                              ImGuiTreeNodeFlags_Selected);
            ImGui::TreePop();
        }
        ImGui::Spacing();
        ImGui::TextDisabled("Entities come from the ECS (milestone 6).");
    }
    ImGui::End();
}

void EditorApp::drawInspector() {
    if (ImGui::Begin(kInspector, &m_showInspector)) {
        ImGui::SeparatorText("Triangle");
        ImGui::ColorEdit3("Tint", &m_params.tint.x);
        if (m_playState == PlayState::Editing) {
            float degrees = m_editRotation * 57.2957795f;
            if (ImGui::SliderFloat("Rotation", &degrees, -180.0f, 180.0f, "%.0f deg")) {
                m_editRotation = degrees / 57.2957795f;
            }
        } else {
            ImGui::BeginDisabled();
            float degrees = std::remainder(m_params.rotation, 6.2831853f) * 57.2957795f;
            ImGui::SliderFloat("Rotation", &degrees, -180.0f, 180.0f, "%.0f deg");
            ImGui::EndDisabled();
        }
        ImGui::DragFloat("Spin speed", &m_spinSpeed, 0.01f, -10.0f, 10.0f, "%.2f rad/s");

        ImGui::SeparatorText("Environment");
        ImGui::ColorEdit3("Clear color", &m_params.clearColor.x);
    }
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
        ImGui::Text("Viewport: %u x %u", m_viewportTarget.extent.width, m_viewportTarget.extent.height);
        ImGui::Text("Window: %u x %u", frame.swapchainExtent.width, frame.swapchainExtent.height);
    }
    ImGui::End();
}

}  // namespace ae::editor
