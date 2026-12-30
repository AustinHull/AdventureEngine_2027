// Assets in the editor: the asset Inspector, asset fields on components,
// putting assets in the scene, renaming and deleting.

#include "EditorLayer.h"

#include <adventure/assets/AudioClip.h>
#include <adventure/core/Log.h>
#include <adventure/scene/ComponentRegistry.h>
#include <adventure/scene/SceneSerializer.h>

#include <algorithm>
#include <cstring>
#include <utility>

namespace ae::editor {

// A list of the project's assets of one kind. Also takes one dropped on it.
bool EditorLayer::drawAssetField(const char* label, AssetRef& ref, AssetType type) {
    const AssetRef before = ref;
    const Asset* current = m_assets.find(ref);
    const std::string shown = ref.empty() ? "(none)" : current != nullptr ? current->path : ref.path + "  (missing)";
    const float line = ImGui::GetTextLineHeight() * 1.6f;

    if (ImGui::BeginCombo(label, shown.c_str(), ImGuiComboFlags_HeightLarge)) {
        if (ImGui::Selectable("(none)", ref.empty())) {
            ref = {};
        }
        for (const Asset* asset : m_assets.list(type)) {
            ImGui::PushID(reinterpret_cast<void*>(static_cast<uintptr_t>(asset->id)));
            const ImVec2 at = ImGui::GetCursorScreenPos();
            if (ImGui::Selectable("##asset", asset == current, 0, ImVec2(0, line))) {
                ref = AssetRef(asset->id, asset->path);
            }
            if (ImGui::IsItemVisible()) {
                ImDrawList* draw = ImGui::GetWindowDrawList();
                if (const ImTextureID picture = m_thumbnails.get(asset->id); picture != 0) {
                    draw->AddImage(picture, at, ImVec2(at.x + line, at.y + line));
                }
                draw->AddText(ImVec2(at.x + line + 6, at.y + line * 0.2f), ImGui::GetColorU32(ImGuiCol_Text), asset->path.c_str());
            }
            ImGui::PopID();
        }
        ImGui::EndCombo();
    }
    if (ImGui::BeginDragDropTarget()) {
        const ImGuiPayload* dragged = ImGui::GetDragDropPayload();
        uint64_t id = 0;
        if (dragged != nullptr && dragged->IsDataType(kAssetPayload)) {
            std::memcpy(&id, dragged->Data, sizeof(id));
        }
        const Asset* asset = m_assets.find(id);
        if (asset != nullptr && asset->type == type && ImGui::AcceptDragDropPayload(kAssetPayload) != nullptr) {
            ref = AssetRef(asset->id, asset->path);
        }
        ImGui::EndDragDropTarget();
    }
    return ref != before;
}

int EditorLayer::countUses(uint64_t asset) const {
    int uses = 0;
    auto& registry = const_cast<entt::registry&>(m_scene.registry());  // the table wants it; nothing is changed
    m_scene.forEach([&](Entity entity) {
        bool used = false;
        for (const ComponentInfo& type : componentRegistry()) {
            void* component = type.get(registry, entity);
            for (const FieldInfo& field : type.fields) {
                used |= component != nullptr && field.type == FieldType::Asset &&
                        static_cast<const AssetRef*>(field.get(component))->id == asset;
            }
        }
        uses += used ? 1 : 0;
    });
    return uses;
}

void EditorLayer::drawAssetInspector() {
    const Asset* asset = m_assets.find(m_selectedAsset);
    if (m_settingsAsset != asset->id) {
        m_settingsAsset = asset->id;
        m_settings = asset->settings;
    }
    if (const Entity entity = selected(); entity != kNoEntity) {
        if (ImGui::SmallButton(("< Back to " + m_scene.info(entity).name).c_str())) {
            m_selectedAsset = 0;
            return;
        }
    }
    ImGui::SeparatorText(assetTypeName(asset->type));
    ImGui::TextWrapped("%s", asset->path.c_str());
    if (const ImTextureID picture = m_thumbnails.get(asset->id); picture != 0) {
        ImGui::Image(picture, ImVec2(kThumbnailSize * 1.5f, kThumbnailSize * 1.5f));
    }
    switch (asset->state) {
        case Asset::State::Idle:
        case Asset::State::Importing: ImGui::TextDisabled("Importing..."); break;
        case Asset::State::Failed:
            ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(1.0f, 0.45f, 0.45f, 1.0f));
            ImGui::TextWrapped("Could not be imported: %s%s", asset->error.c_str(),
                               asset->artifact.empty() ? "" : "\nStill using the last version that worked.");
            ImGui::PopStyleColor();
            break;
        case Asset::State::Ready: {
            std::error_code ec;
            const auto from = std::filesystem::file_size(m_assets.assetsDir() / asset->path, ec);
            const auto to = std::filesystem::file_size(asset->artifact, ec);
            if (!ec) {
                ImGui::Text("%.1f KB, imported to %.1f KB", static_cast<double>(from) / 1024.0, static_cast<double>(to) / 1024.0);
            }
            break;
        }
    }
    if (asset->type != AssetType::Audio) {  // no component plays sounds yet
        const int uses = countUses(asset->id);
        ImGui::TextDisabled("Used by %d %s in this scene", uses, uses == 1 ? "entity" : "entities");
    }
    ImGui::Spacing();

    const bool raw = asset->path.ends_with(".ktx2");
    if (asset->type == AssetType::Texture && !raw) {
        ImGui::Checkbox("Compress", &m_settings.compress);
        ImGui::SetItemTooltip("About a quarter of the video memory, with a slight loss.\nTurn it off for pixel art and icons.");
        ImGui::Checkbox("Mipmaps", &m_settings.mipmaps);
        ImGui::SetItemTooltip("Smaller copies for when it's far away, so it doesn't shimmer.");
        ImGui::Checkbox("Color", &m_settings.color);
        ImGui::SetItemTooltip("Turn it off for images that hold data, such as masks.");
        int limit = m_settings.maxSize == 0 ? 0 : 1;
        static constexpr int kSizes[] = {0, 4096, 2048, 1024, 512, 256, 128, 64};
        while (limit > 0 && limit < 7 && kSizes[limit] > m_settings.maxSize) {
            ++limit;
        }
        if (ImGui::Combo("Largest side", &limit, "As it is\0" "4096\0" "2048\0" "1024\0" "512\0" "256\0" "128\0" "64\0")) {
            m_settings.maxSize = kSizes[limit];
        }
    } else if (asset->type == AssetType::Model) {
        ImGui::DragFloat("Scale", &m_settings.scale, 0.01f, 0.0001f, 10000.0f, "%.4g", ImGuiSliderFlags_AlwaysClamp | ImGuiSliderFlags_Logarithmic);
        ImGui::SetItemTooltip("For models made in other units: 0.01 turns centimeters into meters.");
    } else if (asset->type == AssetType::Audio && !asset->artifact.empty()) {
        if (m_audio.playing(asset->id)) {
            if (ImGui::Button("Stop")) {
                m_audio.stop();
            }
        } else if (ImGui::Button("Play")) {
            std::string error;
            if (!m_audio.play(asset->id, asset->artifact, error)) {
                log::warn("Can't play {}: {}", asset->path, error);
            }
        }
    }
    if (raw) {
        ImGui::TextDisabled("KTX2 files are used as they are.");
    }
    if (m_settings != asset->settings) {
        if (ImGui::Button("Apply")) {
            m_assets.setSettings(asset->id, m_settings);
        }
        ImGui::SameLine();
        if (ImGui::Button("Revert")) {
            m_settings = asset->settings;
        }
    }
}

void EditorLayer::openAsset(uint64_t id, const std::filesystem::path& path) {
    const Asset* asset = m_assets.find(id);
    if (asset == nullptr) {
        if (path.filename().string().ends_with(kSceneExtension)) {
            confirmUnsaved([this, path] { openScene(path); });
        } else {
            log::info("No editor for {} yet", path.filename().string());
        }
        return;
    }
    if (asset->type == AssetType::Audio) {
        std::string error;
        const Asset* ready = m_assets.request(id);
        if (ready != nullptr && !m_audio.play(id, ready->artifact, error)) {
            log::warn("Can't play {}: {}", asset->path, error);
        }
        return;
    }
    if (asset->type == AssetType::Model) {
        addAssetToScene(id, m_camera.position + m_camera.forward() * 5.0f);
        return;
    }
    const Entity entity = selected();
    auto* mesh = entity == kNoEntity ? nullptr : m_scene.registry().try_get<MeshRendererComponent>(entity);
    auto* sprite = entity == kNoEntity ? nullptr : m_scene.registry().try_get<SpriteRendererComponent>(entity);
    if (mesh == nullptr && sprite == nullptr) {
        log::warn("Select something with a Mesh or Sprite Renderer first, then double-click the texture");
        return;
    }
    const EntityInfo& info = m_scene.info(entity);
    const std::string before = entityToJson(m_scene, entity, false);
    (sprite != nullptr ? sprite->texture : mesh->texture) = AssetRef(id, asset->path);
    recordEntityEdit(info.id, before, "Apply " + path.filename().string() + " to " + info.name);
    log::info("Applied {} to {}", path.filename().string(), info.name);
}

void EditorLayer::addAssetToScene(uint64_t id, const glm::vec3& position) {
    const Asset* asset = m_assets.find(id);
    if (asset == nullptr || asset->type == AssetType::Audio) {
        return;
    }
    const std::string name = std::filesystem::path(asset->path).stem().string();
    const Entity entity = m_scene.create(name);
    m_scene.transform(entity).position = position;
    if (asset->type == AssetType::Model) {
        auto& mesh = m_scene.registry().emplace<MeshRendererComponent>(entity);
        mesh.mesh = MeshShape::Model;
        mesh.model = AssetRef(id, asset->path);
    } else {
        auto& sprite = m_scene.registry().emplace<SpriteRendererComponent>(entity);
        sprite.texture = AssetRef(id, asset->path);
        sprite.pixelArt = !asset->settings.compress;
        m_scene.transform(entity).position.y += 0.5f;  // standing on that point, not half in the ground
    }
    recordCreated(entity, "Add " + name);
}

void EditorLayer::drawAssetDialogs() {
    const Asset* asset = m_assets.find(m_dialogAsset);
    constexpr ImGuiWindowFlags kFlags = ImGuiWindowFlags_AlwaysAutoResize;

    if (std::exchange(m_openRenameDialog, false) && asset != nullptr) {
        const std::string stem = std::filesystem::path(asset->path).stem().string();
        const size_t n = std::min(stem.size(), sizeof(m_renameBuffer) - 1);
        std::memcpy(m_renameBuffer, stem.data(), n);
        m_renameBuffer[n] = '\0';
        m_dialogError.clear();
        ImGui::OpenPopup("Rename asset");
    }
    if (ImGui::BeginPopupModal("Rename asset", nullptr, kFlags)) {
        if (asset == nullptr) {
            ImGui::CloseCurrentPopup();
        } else {
            if (ImGui::IsWindowAppearing()) {
                ImGui::SetKeyboardFocusHere();
            }
            const std::filesystem::path old = asset->path;
            const bool enter = ImGui::InputText(old.extension().string().c_str(), m_renameBuffer, sizeof(m_renameBuffer),
                                                ImGuiInputTextFlags_EnterReturnsTrue);
            const std::string name = m_renameBuffer;
            const bool valid = !name.empty() && name[0] != '.' && name.find_first_of("/\\:*?\"<>|") == std::string::npos;
            ImGui::TextDisabled("Scenes that use it keep working.");
            if (!m_dialogError.empty()) {
                ImGui::TextColored(ImVec4(1.0f, 0.45f, 0.45f, 1.0f), "%s", m_dialogError.c_str());
            }
            ImGui::BeginDisabled(!valid);
            if (ImGui::Button("Rename") || (enter && valid)) {
                if (m_assets.move(asset->id, (old.parent_path() / (name + old.extension().string())).generic_string(), m_dialogError)) {
                    updateAssetRefs(m_scene, m_assets);
                    m_contentBrowser.markDirty();
                    ImGui::CloseCurrentPopup();
                }
            }
            ImGui::EndDisabled();
            ImGui::SameLine();
            if (ImGui::Button("Cancel") || ImGui::IsKeyPressed(ImGuiKey_Escape, false)) {
                ImGui::CloseCurrentPopup();
            }
        }
        ImGui::EndPopup();
    }

    if (std::exchange(m_openDeleteDialog, false) && asset != nullptr) {
        m_dialogError.clear();
        ImGui::OpenPopup("Delete asset");
    }
    if (ImGui::BeginPopupModal("Delete asset", nullptr, kFlags)) {
        if (asset == nullptr) {
            ImGui::CloseCurrentPopup();
        } else {
            ImGui::Text("Delete %s?", asset->path.c_str());
            if (const int uses = countUses(asset->id); uses > 0) {
                ImGui::TextColored(ImVec4(1.0f, 0.75f, 0.3f, 1.0f), "%d %s in this scene %s it.", uses,
                                   uses == 1 ? "entity" : "entities", uses == 1 ? "uses" : "use");
            }
            ImGui::TextDisabled("The file is deleted from disk. This can't be undone,\nand other scenes may use it too.");
            if (!m_dialogError.empty()) {
                ImGui::TextColored(ImVec4(1.0f, 0.45f, 0.45f, 1.0f), "%s", m_dialogError.c_str());
            }
            if (ImGui::Button("Delete")) {
                m_audio.stop();
                if (m_assets.remove(asset->id, m_dialogError)) {
                    m_contentBrowser.markDirty();
                    ImGui::CloseCurrentPopup();
                }
            }
            ImGui::SameLine();
            if (ImGui::Button("Cancel") || ImGui::IsKeyPressed(ImGuiKey_Escape, false)) {
                ImGui::CloseCurrentPopup();
            }
        }
        ImGui::EndPopup();
    }
}

}  // namespace ae::editor
