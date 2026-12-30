#pragma once

#include <filesystem>
#include <functional>
#include <mutex>
#include <string>
#include <vector>

struct SDL_Window;

namespace ae::editor {

// Shows the project's assets/ folder and imports new files into it, either
// dragged in from the OS file manager or picked with the Import button.
//
// Today "import" means "copy into assets/". The asset pipeline milestone adds
// .meta files with UUIDs, conversion to engine formats and hot-reload.
class ContentBrowser {
public:
    void setRoot(const std::filesystem::path& assetsDir);
    const std::filesystem::path& root() const { return m_root; }

    // Copies a file into the folder currently being browsed.
    bool importFile(const std::filesystem::path& source);

    // Opens the OS file picker. The selection is imported on a later draw().
    void openImportDialog(SDL_Window* window);

    void draw(bool* open, SDL_Window* window);
    // Re-reads the folder on the next draw, e.g. after something saved a file there.
    void markDirty() { m_dirty = true; }

    // Called when a file (not a folder) is double-clicked.
    std::function<void(const std::filesystem::path&)> onOpenFile;

private:
    void refresh();
    void drainPendingImports();

    std::filesystem::path m_root;
    std::filesystem::path m_current;
    std::vector<std::filesystem::directory_entry> m_entries;
    bool m_dirty = true;

    // The SDL file dialog calls back on another thread.
    std::mutex m_pendingMutex;
    std::vector<std::filesystem::path> m_pendingImports;
};

}  // namespace ae::editor
