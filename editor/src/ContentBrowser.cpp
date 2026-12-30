#include "ContentBrowser.h"

#include "Thumbnails.h"

#include <adventure/core/Log.h>

#include <SDL3/SDL_dialog.h>
#include <imgui.h>

#include <algorithm>
#include <cctype>
#include <system_error>

namespace fs = std::filesystem;

namespace ae::editor {
namespace {

const char* labelFor(const fs::directory_entry& entry) {
    if (entry.is_directory()) return "Folder";
    const std::string name = entry.path().filename().string();
    std::string ext = entry.path().extension().string();
    std::transform(ext.begin(), ext.end(), ext.begin(), [](unsigned char ch) { return static_cast<char>(std::tolower(ch)); });
    if (name.ends_with(".scene.json")) return "Scene";
    if (ext == ".cs") return "Script";
    if (ext == ".ttf" || ext == ".otf" || ext == ".font") return "Font";
    if (ext == ".atlas") return "Atlas";
    return "File";
}

bool containsIgnoringCase(const std::string& text, const char* part) {
    const auto lower = [](unsigned char c) { return std::tolower(c); };
    const std::string p = part;
    return std::search(text.begin(), text.end(), p.begin(), p.end(),
                       [&](char a, char b) { return lower(static_cast<unsigned char>(a)) == lower(static_cast<unsigned char>(b)); }) != text.end();
}

// The text cut to fit `width`, with ".." where it was cut.
std::string fit(const std::string& text, float width) {
    if (ImGui::CalcTextSize(text.c_str()).x <= width) {
        return text;
    }
    size_t n = text.size();
    while (n > 1 && ImGui::CalcTextSize((text.substr(0, n) + "..").c_str()).x > width) {
        --n;
    }
    return text.substr(0, n) + "..";
}

}  // namespace

void ContentBrowser::init(AssetDatabase& assets, Thumbnails& thumbnails) {
    m_assets = &assets;
    m_thumbnails = &thumbnails;
    std::error_code ec;
    fs::create_directories(assets.assetsDir(), ec);
    m_root = assets.assetsDir();
    m_current = m_root;
    m_dirty = true;
}

void ContentBrowser::refresh() {
    m_entries.clear();
    std::error_code ec;
    if (!fs::exists(m_current, ec)) {
        m_current = m_root;  // the folder we were in was deleted
    }
    for (const auto& entry : fs::directory_iterator(m_current, ec)) {
        const std::string name = entry.path().filename().string();
        // .meta files are part of the asset next to them.
        if (!name.ends_with(".meta") && !name.starts_with(".")) {
            m_entries.push_back(entry);
        }
    }
    std::sort(m_entries.begin(), m_entries.end(), [](const auto& a, const auto& b) {
        if (a.is_directory() != b.is_directory()) {
            return a.is_directory();  // folders first
        }
        return a.path().filename() < b.path().filename();
    });
    m_dirty = false;
}

bool ContentBrowser::importFile(const fs::path& source) {
    std::error_code ec;
    if (!fs::is_regular_file(source, ec)) {
        log::warn("Import skipped (not a file): {}", source.string());
        return false;
    }
    fs::path dest = m_current / source.filename();
    for (int n = 2; fs::exists(dest, ec); ++n) {
        dest = m_current / source.stem();
        dest += " (" + std::to_string(n) + ")";
        dest += source.extension();
    }
    fs::copy_file(source, dest, ec);
    if (ec) {
        log::error("Import failed for {}: {}", source.string(), ec.message());
        return false;
    }
    log::info("Imported {} -> {}", source.filename().string(), fs::relative(dest, m_root.parent_path(), ec).string());
    m_assets->rescan();
    m_dirty = true;
    return true;
}

void ContentBrowser::openImportDialog(SDL_Window* window) {
    auto callback = [](void* userData, const char* const* files, int /*filter*/) {
        auto* self = static_cast<ContentBrowser*>(userData);
        if (files == nullptr) {
            log::error("File dialog failed");
            return;
        }
        std::lock_guard lock(self->m_pendingMutex);
        for (; *files != nullptr; ++files) {
            self->m_pendingImports.emplace_back(reinterpret_cast<const char8_t*>(*files));
        }
    };
    SDL_ShowOpenFileDialog(callback, this, window, nullptr, 0, nullptr, true);
}

void ContentBrowser::drainPendingImports() {
    std::vector<fs::path> pending;
    {
        std::lock_guard lock(m_pendingMutex);
        pending.swap(m_pendingImports);
    }
    for (const auto& file : pending) {
        importFile(file);
    }
}

void ContentBrowser::drawEntry(const fs::directory_entry& entry, float size, uint64_t selected) {
    const std::string name = entry.path().filename().string();
    const bool folder = entry.is_directory();
    const Asset* asset = folder ? nullptr : m_assets->findByPath(entry.path().lexically_relative(m_root).generic_string());
    const uint64_t id = asset != nullptr ? asset->id : 0;

    ImGui::PushID(name.c_str());
    ImGui::BeginGroup();
    const ImVec2 at = ImGui::GetCursorScreenPos();
    const float textHeight = ImGui::GetTextLineHeight();
    if (ImGui::Selectable("##entry", id != 0 && id == selected, ImGuiSelectableFlags_AllowDoubleClick,
                          ImVec2(size, size + textHeight + 6))) {
        if (id != 0 && onSelect) {
            onSelect(id);
        }
        if (ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) {
            if (folder) {
                m_current = entry.path();
                m_dirty = true;
            } else if (onOpen) {
                onOpen(id, entry.path());
            }
        }
    }
    if (id != 0) {
        if (ImGui::BeginDragDropSource()) {
            ImGui::SetDragDropPayload(kAssetPayload, &id, sizeof(id));
            ImGui::TextUnformatted(name.c_str());
            ImGui::EndDragDropSource();
        }
        if (ImGui::BeginPopupContextItem("context")) {
            if (ImGui::MenuItem("Rename...") && onRename) {
                onRename(id);
            }
            if (ImGui::MenuItem("Import again")) {
                m_assets->reimport(id);
            }
            ImGui::Separator();
            if (ImGui::MenuItem("Delete...") && onDelete) {
                onDelete(id);
            }
            ImGui::EndPopup();
        }
    }
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayNormal)) {
        if (asset != nullptr && asset->state == Asset::State::Failed) {
            ImGui::SetTooltip("%s\nCould not be imported: %s", name.c_str(), asset->error.c_str());
        } else {
            const char* action = asset == nullptr                    ? "Double-click to open"
                                 : asset->type == AssetType::Texture ? "Double-click to put it on the selection"
                                 : asset->type == AssetType::Model   ? "Double-click to add it to the scene"
                                                                     : "Double-click to play";
            ImGui::SetTooltip("%s\n%s", name.c_str(), action);
        }
    }

    // The picture and name go on top of the clickable area.
    ImDrawList* draw = ImGui::GetWindowDrawList();
    const ImVec2 corner(at.x + size, at.y + size);
    const ImTextureID picture = id != 0 ? m_thumbnails->get(id) : 0;
    const char* label = asset == nullptr ? labelFor(entry) : assetTypeName(asset->type);
    if (picture != 0) {
        draw->AddImage(picture, ImVec2(at.x + 4, at.y + 4), ImVec2(corner.x - 4, corner.y - 4));
    } else {
        const ImU32 color = folder ? IM_COL32(200, 165, 80, 255) : IM_COL32(95, 105, 120, 255);
        const float inset = size * 0.18f;
        if (folder) {
            draw->AddRectFilled(ImVec2(at.x + inset, at.y + inset * 1.1f), ImVec2(at.x + size * 0.5f, corner.y - inset * 1.5f), color, 3.0f);
        }
        draw->AddRectFilled(ImVec2(at.x + inset, at.y + inset * (folder ? 1.7f : 0.8f)),
                            ImVec2(corner.x - inset, corner.y - inset * (folder ? 1.5f : 0.8f)), color, 3.0f);
        const char* text = asset == nullptr                                ? label
                           : asset->state == Asset::State::Failed          ? "Failed"
                                                                           : "Importing";
        if (!folder) {
            const ImVec2 t = ImGui::CalcTextSize(text);
            draw->AddText(ImVec2(at.x + (size - t.x) * 0.5f, at.y + (size - t.y) * 0.5f), IM_COL32_WHITE, text);
        }
    }
    if (asset != nullptr && asset->state == Asset::State::Failed) {
        draw->AddRect(ImVec2(at.x + 3, at.y + 3), ImVec2(corner.x - 3, corner.y - 3), IM_COL32(255, 90, 90, 255), 3.0f, 0, 2.0f);
    }
    const std::string shown = fit(name, size - 4);
    draw->AddText(ImVec2(at.x + (size - ImGui::CalcTextSize(shown.c_str()).x) * 0.5f, corner.y + 1),
                  ImGui::GetColorU32(ImGuiCol_Text), shown.c_str());
    ImGui::EndGroup();
    ImGui::PopID();
}

void ContentBrowser::draw(bool* open, SDL_Window* window, uint64_t selected) {
    drainPendingImports();
    if (m_dirty) {
        refresh();
    }

    if (!ImGui::Begin("Content Browser", open)) {
        ImGui::End();
        return;
    }

    if (ImGui::Button("Import...")) {
        openImportDialog(window);
    }
    ImGui::SameLine();
    if (ImGui::Button("Refresh")) {
        m_assets->rescan();
        m_dirty = true;
    }
    ImGui::SameLine();
    ImGui::BeginDisabled(m_current == m_root);
    if (ImGui::Button("Up")) {
        m_current = m_current.parent_path();
        m_dirty = true;
    }
    ImGui::EndDisabled();
    ImGui::SameLine();
    ImGui::SetNextItemWidth(140);
    ImGui::InputTextWithHint("##filter", "Filter", m_filter, sizeof(m_filter));
    ImGui::SameLine();
    const std::string relative = m_current == m_root ? "" : m_current.lexically_relative(m_root).generic_string();
    ImGui::TextDisabled("assets/%s", relative.c_str());
    if (const size_t importing = m_assets->importing(); importing > 0) {
        ImGui::SameLine();
        ImGui::Text("  Importing %zu...", importing);
    }
    ImGui::Separator();

    if (ImGui::BeginChild("##grid")) {
        if (m_entries.empty()) {
            ImGui::TextDisabled("Empty. Drag files onto the window or click Import...");
        }
        const float size = 88.0f * ImGui::GetStyle().FontScaleMain * ImGui::GetStyle().FontScaleDpi;
        const float step = size + ImGui::GetStyle().ItemSpacing.x;
        const int columns = std::max(1, static_cast<int>((ImGui::GetContentRegionAvail().x + ImGui::GetStyle().ItemSpacing.x) / step));
        int shown = 0;
        for (const auto& entry : m_entries) {
            if (m_filter[0] != '\0' && !containsIgnoringCase(entry.path().filename().string(), m_filter)) {
                continue;
            }
            if (shown++ % columns != 0) {
                ImGui::SameLine();
            }
            // Only what's on screen loads its preview (and gets imported).
            if (ImGui::IsRectVisible(ImVec2(size, size))) {
                drawEntry(entry, size, selected);
            } else {
                ImGui::Dummy(ImVec2(size, size + ImGui::GetTextLineHeight() + 6));
            }
        }
    }
    ImGui::EndChild();
    ImGui::End();
}

}  // namespace ae::editor
