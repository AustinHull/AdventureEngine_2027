#include "ContentBrowser.h"

#include <adventure/core/Log.h>

#include <SDL3/SDL_dialog.h>
#include <imgui.h>

#include <algorithm>
#include <cctype>
#include <system_error>

namespace fs = std::filesystem;

namespace ae::editor {
namespace {

const char* iconFor(const fs::directory_entry& entry) {
    if (entry.is_directory()) {
        return "[DIR]";
    }
    std::string ext = entry.path().extension().string();
    std::transform(ext.begin(), ext.end(), ext.begin(), [](unsigned char ch) { return static_cast<char>(std::tolower(ch)); });
    if (ext == ".png" || ext == ".jpg" || ext == ".jpeg" || ext == ".ktx2" || ext == ".tga") return "[IMG]";
    if (ext == ".gltf" || ext == ".glb" || ext == ".obj" || ext == ".fbx") return "[3D] ";
    if (ext == ".wav" || ext == ".ogg" || ext == ".mp3" || ext == ".flac") return "[SND]";
    if (ext == ".lua" || ext == ".cs" || ext == ".wasm") return "[SCR]";
    if (ext == ".vert" || ext == ".frag" || ext == ".comp" || ext == ".slang") return "[SHD]";
    if (ext == ".scene" || ext == ".json") return "[DAT]";
    return "[ - ]";
}

}  // namespace

void ContentBrowser::setRoot(const fs::path& assetsDir) {
    std::error_code ec;
    fs::create_directories(assetsDir, ec);
    m_root = fs::weakly_canonical(assetsDir, ec);
    m_current = m_root;
    m_dirty = true;
}

void ContentBrowser::refresh() {
    m_entries.clear();
    std::error_code ec;
    for (const auto& entry : fs::directory_iterator(m_current, ec)) {
        m_entries.push_back(entry);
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
    const fs::path dest = m_current / source.filename();
    fs::copy_file(source, dest, fs::copy_options::overwrite_existing, ec);
    if (ec) {
        log::error("Import failed for {}: {}", source.string(), ec.message());
        return false;
    }
    log::info("Imported {} -> {}", source.filename().string(), fs::relative(dest, m_root.parent_path(), ec).string());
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

void ContentBrowser::draw(bool* open, SDL_Window* window) {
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
    std::error_code ec;
    std::string relative = fs::relative(m_current, m_root, ec).generic_string();
    if (relative == ".") {
        relative.clear();
    }
    ImGui::TextDisabled("assets/%s", relative.c_str());
    ImGui::Separator();

    if (m_entries.empty()) {
        ImGui::TextDisabled("Empty. Drag files onto the window or click Import...");
    }
    for (const auto& entry : m_entries) {
        const std::string label = std::string(iconFor(entry)) + "  " + entry.path().filename().string();
        if (ImGui::Selectable(label.c_str(), false, ImGuiSelectableFlags_AllowDoubleClick) &&
            ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) {
            if (entry.is_directory()) {
                m_current = entry.path();
                m_dirty = true;
            } else if (onOpenFile) {
                onOpenFile(entry.path());
            }
        }
        if (ImGui::IsItemHovered() && !entry.is_directory()) {
            ImGui::SetTooltip("Double-click to open%s", iconFor(entry)[1] == 'I' ? " (applies to the selected object)" : "");
        }
    }

    ImGui::End();
}

}  // namespace ae::editor
