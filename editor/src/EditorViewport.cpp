// The Viewport panel: camera controls, gizmos, click-to-select, icons.

#include "EditorLayer.h"

#include <adventure/scene/SceneSerializer.h>

#include <SDL3/SDL.h>
#include <glm/common.hpp>
#include <glm/geometric.hpp>
#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/type_ptr.hpp>
#include <glm/trigonometric.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>

namespace ae::editor {
namespace {

constexpr ImU32 kShadow = IM_COL32(0, 0, 0, 160);
constexpr ImU32 kSelection = IM_COL32(255, 160, 40, 255);

// Projects world points to pixels of the Viewport image, with the same
// matrices the scene is rendered with, so overlays line up with the picture.
struct Projector {
    glm::mat4 viewProjection;
    float nearPlane;
    ImVec2 min;
    ImVec2 size;

    // False if the point is behind the camera. (The projection already flips
    // Y for Vulkan, so NDC +Y is down, like screen pixels.)
    bool toScreen(const glm::vec3& world, ImVec2& out) const {
        const glm::vec4 clip = viewProjection * glm::vec4(world, 1.0f);
        if (clip.w <= nearPlane) {
            return false;
        }
        const glm::vec2 ndc = glm::vec2(clip) / clip.w;
        out = ImVec2(min.x + (ndc.x * 0.5f + 0.5f) * size.x, min.y + (ndc.y * 0.5f + 0.5f) * size.y);
        return true;
    }
    // A 3D line, skipped if either end is behind the camera.
    void line(ImDrawList* draw, const glm::vec3& a, const glm::vec3& b, ImU32 color, float thickness = 1.5f) const {
        ImVec2 pa;
        ImVec2 pb;
        if (toScreen(a, pa) && toScreen(b, pb)) {
            draw->AddLine(pa, pb, color, thickness);
        }
    }
};

Projector makeProjector(const FlyCamera& camera, const ImVec2& min, const ImVec2& size) {
    return Projector{camera.projection(size.x / size.y) * camera.view(), camera.nearPlane, min, size};
}

// Where the mouse points on the ground (y = 0), or a few units ahead if it
// points at the sky or somewhere far away.
glm::vec3 pointUnderMouse(const FlyCamera& camera, const ImVec2& min, const ImVec2& size) {
    const ImVec2 mouse = ImGui::GetMousePos();
    const glm::vec4 ndc((mouse.x - min.x) / size.x * 2.0f - 1.0f, (mouse.y - min.y) / size.y * 2.0f - 1.0f, 0.5f, 1.0f);
    const glm::vec4 world = glm::inverse(camera.projection(size.x / size.y) * camera.view()) * ndc;
    const glm::vec3 ray = glm::normalize(glm::vec3(world) / world.w - camera.position);
    const float distance = ray.y < -1e-4f ? -camera.position.y / ray.y : -1.0f;
    return camera.position + ray * (distance > 0.0f && distance < 60.0f ? distance : 6.0f);
}

const char* operationName(ImGuizmo::OPERATION op) {
    return op == ImGuizmo::ROTATE ? "Rotate" : op == ImGuizmo::SCALE ? "Scale" : "Move";
}

}  // namespace

// ---------------------------------------------------------------------------
// Flying (right mouse)
// ---------------------------------------------------------------------------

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

void EditorLayer::updateCamera(float dt) {
    // Keyboard and mouse fly the camera only while the right button is held,
    // so typing in panels never moves it. A gamepad flies it whenever the
    // Viewport panel has focus.
    const FlyCameraSources sources{
        .keyboard = m_cameraLooking,
        .mouse = m_cameraLooking,
        .gamepad = m_cameraLooking || m_viewportFocused,
    };
    FlyCameraInput input = readFlyCameraInput(app().input(), sources);
    if (m_prefs.invertY) {
        input.lookDelta.y = -input.lookDelta.y;
        input.lookRate.y = -input.lookRate.y;
    }
    m_camera.update(dt, input);
    m_speedMessageTimer = std::max(0.0f, m_speedMessageTimer - dt);
}

// ---------------------------------------------------------------------------
// Orbit, pan, zoom, focus
// ---------------------------------------------------------------------------

// What orbiting circles around: the selection, or a point ahead of the camera.
glm::vec3 EditorLayer::orbitPivot() const {
    const Entity entity = selected();
    return entity != kNoEntity ? glm::vec3(m_scene.worldMatrix(entity)[3])
                               : m_camera.position + m_camera.forward() * 8.0f;
}

void EditorLayer::focusSelection() {
    const Entity entity = selected();
    if (entity == kNoEntity) {
        return;
    }
    const glm::mat4 world = m_scene.worldMatrix(entity);
    const SceneRenderer::Box box = m_renderer.localBounds(m_scene, entity);
    const glm::vec3 center(world * glm::vec4((box.min + box.max) * 0.5f, 1.0f));
    const glm::vec3 half = (box.max - box.min) * 0.5f;
    // The sphere around its box: half the diagonal. Lights, cameras and empty
    // entities have no size, so give them some.
    float radius = 1.5f;
    if (!box.empty()) {
        radius = std::max(0.25f, glm::length(glm::vec3(glm::length(glm::vec3(world[0])) * half.x,
                                                       glm::length(glm::vec3(world[1])) * half.y,
                                                       glm::length(glm::vec3(world[2])) * half.z)));
    }
    m_camera.lookAt(center);
    m_camera.frame(center, radius * 1.2f);
}

void EditorLayer::handleViewportMouse(const ImVec2& imageMin, const ImVec2& imageSize) {
    ImGuiIO& io = ImGui::GetIO();
    FlyCamera& camera = m_camera;
    const bool overGizmo = ImGuizmo::IsOver() || ImGuizmo::IsUsing();

    if (m_viewportHovered && !m_cameraLooking) {
        if (ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
            if (io.KeyAlt) {
                m_orbiting = true;
            } else if (!overGizmo && !m_iconHovered) {
                // Ask the picking pass what's under the mouse. Image pixels
                // map to render-target pixels (they're the same size, but
                // don't rely on it).
                const glm::vec2 rel((io.MousePos.x - imageMin.x) / imageSize.x,
                                    (io.MousePos.y - imageMin.y) / imageSize.y);
                const VkExtent2D extent = m_viewportTarget->extent;
                m_pickPixel = {std::clamp(static_cast<int>(rel.x * static_cast<float>(extent.width)), 0,
                                          static_cast<int>(extent.width) - 1),
                               std::clamp(static_cast<int>(rel.y * static_cast<float>(extent.height)), 0,
                                          static_cast<int>(extent.height) - 1)};
                m_pickRequested = true;
            }
        }
        // Middle drag pans; Shift + middle drag orbits. (Alt + left drag
        // orbits too, as in Unity, but many Linux desktops use Alt + drag to
        // move windows, so it may never reach the editor there.)
        if (ImGui::IsMouseClicked(ImGuiMouseButton_Middle)) {
            if (io.KeyShift) {
                m_orbiting = true;
            } else {
                m_panning = true;
            }
        }
    }

    const glm::vec3 pivot = orbitPivot();
    if (m_orbiting) {
        if (!ImGui::IsMouseDown(ImGuiMouseButton_Left) && !ImGui::IsMouseDown(ImGuiMouseButton_Middle)) {
            m_orbiting = false;
        } else {
            const float s = m_prefs.orbitSensitivity;
            camera.orbit(pivot, io.MouseDelta.x * s, (m_prefs.invertY ? io.MouseDelta.y : -io.MouseDelta.y) * s);
        }
    }
    if (m_panning) {
        if (!ImGui::IsMouseDown(ImGuiMouseButton_Middle)) {
            m_panning = false;
        } else {
            // Scale so the point at the pivot's distance follows the cursor.
            const float distance = std::max(0.5f, glm::length(pivot - camera.position));
            const float worldPerPixel = 2.0f * distance * std::tan(glm::radians(camera.fovY) * 0.5f) / imageSize.y;
            camera.pan(-io.MouseDelta.x * worldPerPixel, io.MouseDelta.y * worldPerPixel);
        }
    }

    // The wheel zooms (moves the camera forward/back), or while flying
    // changes the fly speed, like most editors.
    const float wheel = app().input().mouseWheel();
    if (wheel != 0.0f && (m_viewportHovered || m_cameraLooking)) {
        if (m_cameraLooking) {
            camera.moveSpeed = std::clamp(camera.moveSpeed * std::pow(1.2f, wheel), 0.1f, 200.0f);
            m_prefs.flySpeed = camera.moveSpeed;
            m_prefsDirty = true;
            m_speedMessageTimer = 1.5f;
        } else {
            const float distance = glm::length(pivot - camera.position);
            camera.dolly(wheel * std::max(0.25f, distance * 0.15f));
        }
    }
}

// ---------------------------------------------------------------------------
// The panel
// ---------------------------------------------------------------------------

void EditorLayer::drawViewport() {
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
    if (ImGui::Begin("Viewport")) {
        const ImVec2 origin = ImGui::GetCursorPos();  // top-left of the content area, below the tab bar
        const ImVec2 avail = ImGui::GetContentRegionAvail();
        m_requestedViewportExtent = {static_cast<uint32_t>(std::max(1.0f, avail.x)),
                                     static_cast<uint32_t>(std::max(1.0f, avail.y))};
        if (m_viewportTexture != VK_NULL_HANDLE && avail.x >= 1.0f && avail.y >= 1.0f) {
            ImGui::Image(static_cast<ImTextureID>(reinterpret_cast<uintptr_t>(m_viewportTexture)), avail);
            m_viewportHovered = ImGui::IsItemHovered();
            m_viewportFocused = ImGui::IsWindowFocused();
            const ImVec2 imageMin = ImGui::GetItemRectMin();
            const ImVec2 imageSize = ImGui::GetItemRectSize();
            if (ImGui::BeginDragDropTarget()) {
                if (const ImGuiPayload* payload = ImGui::AcceptDragDropPayload(kAssetPayload)) {
                    uint64_t id = 0;
                    std::memcpy(&id, payload->Data, sizeof(id));
                    addAssetToScene(id, pointUnderMouse(m_camera, imageMin, imageSize));
                }
                ImGui::EndDragDropTarget();
            }

            drawSelectionBox(imageMin, imageSize);
            m_iconHovered = false;
            if (m_prefs.showLightIcons) {
                drawIcons(imageMin, imageSize);
            }
            drawGizmo(imageMin, imageSize);
            handleViewportMouse(imageMin, imageSize);
        }
        drawViewportToolbar(origin);
    } else {
        m_viewportHovered = false;
        m_viewportFocused = false;
    }
    ImGui::End();
    ImGui::PopStyleVar();
}

void EditorLayer::drawViewportToolbar(const ImVec2& origin) {
    // Gizmo mode buttons, top-left. Highlighted = active.
    ImGui::SetCursorPos(ImVec2(origin.x + 8, origin.y + 6));
    auto modeButton = [&](const char* label, ImGuizmo::OPERATION op, const char* tip) {
        const bool active = m_gizmoOp == op;
        if (active) {
            ImGui::PushStyleColor(ImGuiCol_Button, ImGui::GetStyleColorVec4(ImGuiCol_ButtonActive));
        }
        if (ImGui::SmallButton(label)) {
            m_gizmoOp = op;
        }
        if (active) {
            ImGui::PopStyleColor();
        }
        ImGui::SetItemTooltip("%s", tip);
        ImGui::SameLine();
    };
    modeButton("Move", ImGuizmo::TRANSLATE, "Move (W)");
    modeButton("Rotate", ImGuizmo::ROTATE, "Rotate (E)");
    modeButton("Scale", ImGuizmo::SCALE, "Scale (R)");
    if (ImGui::SmallButton(m_gizmoMode == ImGuizmo::WORLD ? "World" : "Local")) {
        m_gizmoMode = m_gizmoMode == ImGuizmo::WORLD ? ImGuizmo::LOCAL : ImGuizmo::WORLD;
    }
    ImGui::SetItemTooltip("Gizmo axes: the world's, or the object's own");
    ImGui::SameLine();
    if (ImGui::Checkbox("Snap", &m_prefs.snap)) {
        m_prefsDirty = true;
    }
    ImGui::SetItemTooltip("Move in %.2g steps, rotate in %.3g degree steps, scale in %.2g steps.\n"
                          "Hold Ctrl to flip snapping while dragging. Steps are in Edit > Preferences.",
                          m_prefs.translateSnap, m_prefs.rotateSnap, m_prefs.scaleSnap);
    if (m_playState != PlayState::Editing) {
        ImGui::SameLine(0.0f, 16.0f);
        ImGui::TextColored(ImVec4(0.4f, 1.0f, 0.5f, 1.0f), m_playState == PlayState::Playing ? "PLAYING" : "PAUSED");
    }
    // Controls reminder along the bottom edge.
    if (!m_cameraLooking) {
        const char* hint = "Click: select   Right drag: fly   Shift+middle or Alt+left drag: orbit   "
                           "Middle drag: pan   Wheel: zoom   F: focus";
        const ImVec2 windowSize = ImGui::GetWindowSize();
        const ImVec2 pos(origin.x + 8, windowSize.y - ImGui::GetTextLineHeight() - 6);
        // A dark strip behind the text keeps it readable over a bright scene.
        const ImVec2 screenPos(ImGui::GetWindowPos().x + pos.x, ImGui::GetWindowPos().y + pos.y);
        const ImVec2 textSize = ImGui::CalcTextSize(hint);
        ImGui::GetWindowDrawList()->AddRectFilled(ImVec2(screenPos.x - 4, screenPos.y - 2),
                                                  ImVec2(screenPos.x + textSize.x + 4, screenPos.y + textSize.y + 2),
                                                  IM_COL32(0, 0, 0, 140), 3.0f);
        ImGui::SetCursorPos(pos);
        ImGui::TextUnformatted(hint);
    }
    if (m_speedMessageTimer > 0.0f) {
        ImGui::SetCursorPos(ImVec2(origin.x + 8, origin.y + 32));
        ImGui::Text("Fly speed %.1f", m_camera.moveSpeed);
    }
}

// The selected entity's box, so you can see what's selected.
void EditorLayer::drawSelectionBox(const ImVec2& imageMin, const ImVec2& imageSize) {
    const Entity entity = selected();
    if (entity == kNoEntity) {
        return;
    }
    const SceneRenderer::Box box = m_renderer.localBounds(m_scene, entity);
    if (box.empty()) {
        return;  // draws nothing itself; its icon or gizmo marks it
    }
    const Projector proj = makeProjector(m_camera, imageMin, imageSize);
    const glm::mat4 model = m_scene.worldMatrix(entity);
    std::array<glm::vec3, 8> c;
    for (int i = 0; i < 8; ++i) {
        const glm::vec3 local((i & 1) ? box.max.x : box.min.x, (i & 2) ? box.max.y : box.min.y,
                              (i & 4) ? box.max.z : box.min.z);
        c[static_cast<size_t>(i)] = glm::vec3(model * glm::vec4(local, 1.0f));
    }
    ImDrawList* draw = ImGui::GetWindowDrawList();
    draw->PushClipRect(imageMin, ImVec2(imageMin.x + imageSize.x, imageMin.y + imageSize.y), true);
    // The 12 edges: pairs of corners that differ in exactly one bit.
    for (int a = 0; a < 8; ++a) {
        for (int bit : {1, 2, 4}) {
            const int b = a | bit;
            if (b != a) {
                proj.line(draw, c[static_cast<size_t>(a)], c[static_cast<size_t>(b)], kSelection, 1.5f);
            }
        }
    }
    draw->PopClipRect();
}

// ---------------------------------------------------------------------------
// Gizmos
// ---------------------------------------------------------------------------

// ImGuizmo draws handles for the selection and turns drags into a new world
// matrix. We turn that back into the entity's local position, rotation or
// scale (only the part the current mode changes, so moving never adds
// rounding noise to the rotation) and record one undo step per drag.
void EditorLayer::drawGizmo(const ImVec2& imageMin, const ImVec2& imageSize) {
    const Entity entity = selected();
    if (entity == kNoEntity || m_playState == PlayState::Playing) {
        m_gizmoWasUsing = false;
        return;
    }
    ImGuizmo::SetOrthographic(false);
    ImGuizmo::SetDrawlist();
    ImGuizmo::SetRect(imageMin.x, imageMin.y, imageSize.x, imageSize.y);
    ImGuizmo::Enable(!m_cameraLooking && !m_orbiting && !m_panning);

    // ImGuizmo expects OpenGL's clip space (+Y up), so give it the projection
    // without the Vulkan Y flip that FlyCamera::projection() adds.
    const glm::mat4 view = m_camera.view();
    const glm::mat4 projection =
        glm::perspective(glm::radians(m_camera.fovY), imageSize.x / imageSize.y, m_camera.nearPlane, m_camera.farPlane);

    // Snapping is on when the preference says so, or flipped while Ctrl is held.
    const bool snapping = m_prefs.snap != ImGui::GetIO().KeyCtrl;
    const float step = m_gizmoOp == ImGuizmo::ROTATE  ? m_prefs.rotateSnap
                       : m_gizmoOp == ImGuizmo::SCALE ? m_prefs.scaleSnap
                                                      : m_prefs.translateSnap;
    const float snap[3] = {step, step, step};

    TransformComponent& t = m_scene.transform(entity);
    const glm::mat4 parent = m_scene.parentMatrix(entity);
    const glm::mat4 world = parent * t.matrix();
    glm::mat4 matrix = world;
    const std::string before = m_gizmoWasUsing ? std::string() : entityToJson(m_scene, entity, false);
    const bool changed =
        ImGuizmo::Manipulate(glm::value_ptr(view), glm::value_ptr(projection), m_gizmoOp, m_gizmoMode,
                             glm::value_ptr(matrix), nullptr, snapping ? snap : nullptr);
    const bool dragging = ImGuizmo::IsUsing();
    if (dragging && !m_gizmoWasUsing) {
        m_gizmoBefore = before;
    }
    if (changed) {
        if (m_gizmoOp == ImGuizmo::TRANSLATE) {
            t.position = glm::vec3(glm::inverse(parent) * matrix[3]);
        } else if (m_gizmoOp == ImGuizmo::ROTATE) {
            t.rotation = TransformComponent::fromMatrix(glm::inverse(parent) * matrix).rotation;
        } else {
            // How much each axis grew or shrank, applied to the local scale.
            for (int i = 0; i < 3; ++i) {
                const float was = glm::length(glm::vec3(world[i]));
                const float now = glm::length(glm::vec3(matrix[i]));
                if (was > 1e-6f) {
                    const float scaled = t.scale[i] * now / was;
                    t.scale[i] = std::copysign(std::clamp(std::abs(scaled), 0.001f, 100000.0f), t.scale[i]);
                }
            }
        }
    }
    if (!dragging && m_gizmoWasUsing) {
        const EntityInfo& info = m_scene.info(entity);
        recordEntityEdit(info.id, m_gizmoBefore, std::string(operationName(m_gizmoOp)) + " " + info.name);
    }
    m_gizmoWasUsing = dragging;
}

// ---------------------------------------------------------------------------
// Picking
// ---------------------------------------------------------------------------

void EditorLayer::processPickResult(const FrameContext& frame) {
    // The pick was recorded in frame m_pickFrame using slot m_pickSlot. When
    // that slot comes round again, the Application has waited on its fence,
    // so the GPU has finished and the result is in the readback buffer.
    if (!m_pickWaiting || frame.frameIndex != m_pickSlot || frame.frameNumber <= m_pickFrame) {
        return;
    }
    m_pickWaiting = false;
    const Entity entity = SceneRenderer::entityFromPickId(m_picking.result(m_pickSlot));
    // Empty space and static scenery select nothing. (The entity may also have
    // been deleted in the two frames since the click.)
    select(m_scene.valid(entity) ? entity : kNoEntity);
}

// ---------------------------------------------------------------------------
// Icons for lights and cameras
// ---------------------------------------------------------------------------

// Draws every light as an icon over the viewport image: a sun for directional
// lights, a bulb for point lights and a bulb with a cone for spot lights.
// Cameras get a little film camera. It's
// a 2D overlay: 3D points are projected to pixels with the same matrices the
// scene was rendered with, so the icons stay put as the camera moves. Icons
// are always drawn on top (not hidden behind objects), like editor icons in
// most engines, so every light can be found from anywhere.
//
// The selected light also shows its reach in the world (lightReachOutline),
// and the selected camera what it can see.
void EditorLayer::drawIcons(const ImVec2& imageMin, const ImVec2& imageSize) {
    const Projector proj = makeProjector(m_camera, imageMin, imageSize);
    ImDrawList* draw = ImGui::GetWindowDrawList();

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
        draw->AddLine(start, to, kShadow, 4.0f);
        draw->AddLine(start, to, color, 2.0f);
        draw->AddTriangleFilled(to, left, right, color);
    };

    draw->PushClipRect(imageMin, ImVec2(imageMin.x + imageSize.x, imageMin.y + imageSize.y), true);

    const ImVec2 mouse = ImGui::GetIO().MousePos;
    const bool canPoint = m_viewportHovered && !m_cameraLooking && !ImGuizmo::IsUsing();
    Entity hovered = kNoEntity;
    float hoveredDist2 = 18.0f * 18.0f;

    const auto pointAt = [&](Entity entity, const ImVec2& center) {
        const float mx = mouse.x - center.x;
        const float my = mouse.y - center.y;
        if (canPoint && !m_scene.info(entity).isStatic && mx * mx + my * my <= hoveredDist2) {
            hovered = entity;
            hoveredDist2 = mx * mx + my * my;
        }
    };

    for (const auto [entity, component] : m_scene.registry().view<const LightComponent>().each()) {
        const Light light = component.toLight(m_scene.worldMatrix(entity));
        ImVec2 center;
        if (!proj.toScreen(light.position, center)) {
            continue;
        }
        const bool isSelected = entity == selected();
        const glm::vec3 c = glm::clamp(light.color, 0.0f, 1.0f);
        const ImU32 fill = light.enabled ? ImGui::ColorConvertFloat4ToU32(ImVec4(c.r, c.g, c.b, 1.0f))
                                         : IM_COL32(90, 90, 90, 255);
        const ImU32 ink = !light.enabled ? IM_COL32(150, 150, 150, 255)
                          : isSelected   ? IM_COL32(255, 255, 255, 255)
                                         : IM_COL32(255, 200, 40, 255);
        const ImU32 shape = light.enabled ? IM_COL32(255, 200, 40, 170) : IM_COL32(150, 150, 150, 120);
        const glm::vec3 dir = light.unitDirection();

        // The selected light's reach: exactly where the shader's light falls to zero.
        if (isSelected) {
            for (const Polyline& line : lightReachOutline(light, m_camera.position)) {
                for (size_t p = 1; p < line.size(); ++p) {
                    proj.line(draw, line[p - 1], line[p], shape);
                }
            }
        }
        // Directional and spot lights point somewhere: show it with an arrow.
        if (light.type != LightType::Point) {
            ImVec2 tip;
            if (proj.toScreen(light.position + dir * 2.0f, tip)) {
                arrow2d(center, tip, ink);
            }
        }

        constexpr float kRadius = 8.0f;
        if (light.type == LightType::Directional) {
            for (int r = 0; r < 8; ++r) {  // sun: a disc with eight rays
                const float a = static_cast<float>(r) * (3.14159265f / 4.0f);
                const ImVec2 d(std::cos(a), std::sin(a));
                const ImVec2 p0(center.x + d.x * (kRadius + 3.0f), center.y + d.y * (kRadius + 3.0f));
                const ImVec2 p1(center.x + d.x * (kRadius + 8.0f), center.y + d.y * (kRadius + 8.0f));
                draw->AddLine(p0, p1, kShadow, 4.0f);
                draw->AddLine(p0, p1, ink, 2.0f);
            }
        } else {  // bulb: a disc with a soft glow ring around it
            draw->AddCircle(center, kRadius + 6.0f, kShadow, 0, 4.0f);
            draw->AddCircle(center, kRadius + 6.0f, ink, 0, 1.5f);
        }
        draw->AddCircleFilled(center, kRadius + 1.5f, kShadow);
        draw->AddCircleFilled(center, kRadius, fill);
        draw->AddCircle(center, kRadius, ink, 0, 2.0f);
        if (light.type == LightType::Spot) {  // a cone mark tells spot from point at a glance
            draw->AddTriangleFilled(ImVec2(center.x, center.y - 4.0f), ImVec2(center.x - 4.5f, center.y + 4.0f),
                                    ImVec2(center.x + 4.5f, center.y + 4.0f), ink);
        }

        pointAt(entity, center);
    }

    for (const auto [entity, component] : m_scene.registry().view<const CameraComponent>().each()) {
        const glm::mat4 world = m_scene.worldMatrix(entity);
        const bool isSelected = entity == selected();
        const ImU32 ink = isSelected ? IM_COL32(255, 255, 255, 255) : IM_COL32(120, 190, 255, 255);
        if (isSelected) {
            // Its view, up to 3 units out: a pyramid, or a box if orthographic.
            const glm::vec3 eye(world[3]);
            const glm::vec3 right = glm::normalize(glm::vec3(world[0]));
            const glm::vec3 up = glm::normalize(glm::vec3(world[1]));
            const glm::vec3 forward = -glm::normalize(glm::vec3(world[2]));
            const float distance = std::min(3.0f, component.farPlane);
            const bool ortho = component.projection == CameraProjection::Orthographic;
            const float h = ortho ? component.orthoHeight * 0.5f
                                  : distance * std::tan(glm::radians(std::clamp(component.fovY, 1.0f, 179.0f)) * 0.5f);
            const float w = h * static_cast<float>(m_project.windowWidth) / static_cast<float>(m_project.windowHeight);
            const std::array<glm::vec3, 4> corner{-right * w + up * h, right * w + up * h, right * w - up * h,
                                                  -right * w - up * h};
            for (size_t i = 0; i < 4; ++i) {
                const glm::vec3 start = ortho ? eye + corner[i] : eye;
                const glm::vec3 end = eye + forward * distance + corner[i];
                proj.line(draw, start, end, IM_COL32(120, 190, 255, 200));
                proj.line(draw, end, eye + forward * distance + corner[(i + 1) % 4], IM_COL32(120, 190, 255, 200));
            }
        }
        ImVec2 center;
        if (!proj.toScreen(glm::vec3(world[3]), center)) {
            continue;
        }
        // A body with a lens on the right.
        const ImVec2 a(center.x - 9.0f, center.y - 6.0f);
        const ImVec2 c(center.x + 4.0f, center.y + 6.0f);
        draw->AddRectFilled(ImVec2(a.x - 2, a.y - 2), ImVec2(c.x + 2, c.y + 2), kShadow, 3.0f);
        draw->AddRectFilled(a, c, ink, 2.0f);
        draw->AddTriangleFilled(ImVec2(c.x + 1, center.y), ImVec2(c.x + 8, center.y - 5), ImVec2(c.x + 8, center.y + 5),
                                ink);
        pointAt(entity, center);
    }
    draw->PopClipRect();

    if (hovered == kNoEntity) {
        return;
    }
    m_iconHovered = true;
    // Click an icon to select it; hover to see exactly where it is.
    if (ImGui::IsMouseClicked(ImGuiMouseButton_Left) && !ImGui::GetIO().KeyAlt) {
        select(hovered);
    }
    ImGui::BeginTooltip();
    const glm::mat4 world = m_scene.worldMatrix(hovered);
    const glm::vec3 position(world[3]);
    const char* name = m_scene.info(hovered).name.c_str();
    if (const auto* component = m_scene.registry().try_get<LightComponent>(hovered)) {
        const Light light = component->toLight(world);
        ImGui::Text("%s  (%s light%s)", name, lightTypeName(light.type), light.enabled ? "" : ", off");
        ImGui::Text("%s %.2f, %.2f, %.2f", light.type == LightType::Directional ? "Icon at " : "Position", position.x,
                    position.y, position.z);
        if (light.type != LightType::Point) {
            const glm::vec3 dir = light.unitDirection();
            ImGui::Text("Direction %.2f, %.2f, %.2f", dir.x, dir.y, dir.z);
        }
        if (light.type == LightType::Directional) {
            ImGui::TextDisabled("Lights the whole scene from its direction;\nthe icon's position doesn't change the lighting.");
        } else {
            ImGui::Text("Range     %.1f", light.range);
        }
    } else {
        ImGui::Text("%s  (camera)", name);
        ImGui::Text("Position %.2f, %.2f, %.2f", position.x, position.y, position.z);
    }
    ImGui::TextDisabled("Click to select");
    ImGui::EndTooltip();
}

}  // namespace ae::editor
