#pragma once

#include <adventure/assets/AssetDatabase.h>

#include <filesystem>
#include <functional>
#include <mutex>
#include <string>
#include <vector>

struct SDL_Window;

namespace ae::editor {

class Thumbnails;

// Shows the project's assets/ folder as a grid of previews, and imports new
// files into it, dragged in from the OS file manager or picked with the
// Import button. "Import" copies the file in; the AssetDatabase takes it from there.
class ContentBrowser {
public:
    void init(AssetDatabase& assets, Thumbnails& thumbnails);

    // Copies a file into the folder currently being browsed. If the name is
    // taken it gets a number; nothing is ever replaced.
    bool importFile(const std::filesystem::path& source);

    // Opens the OS file picker. The selection is imported on a later draw().
    void openImportDialog(SDL_Window* window);

    // `selected` is the asset shown in the Inspector (0 = none).
    void draw(bool* open, SDL_Window* window, uint64_t selected);
    // Re-reads the folder on the next draw, e.g. after something saved a file there.
    void markDirty() { m_dirty = true; }

    std::function<void(uint64_t asset)> onSelect;
    // Double-clicked: an asset (or 0) and its file.
    std::function<void(uint64_t asset, const std::filesystem::path&)> onOpen;
    std::function<void(uint64_t asset)> onRename;
    std::function<void(uint64_t asset)> onDelete;

private:
    void refresh();
    void drainPendingImports();
    void drawEntry(const std::filesystem::directory_entry& entry, float size, uint64_t selected);

    AssetDatabase* m_assets = nullptr;
    Thumbnails* m_thumbnails = nullptr;
    std::filesystem::path m_root;
    std::filesystem::path m_current;
    std::vector<std::filesystem::directory_entry> m_entries;
    bool m_dirty = true;
    char m_filter[64] = {};

    // The SDL file dialog calls back on another thread.
    std::mutex m_pendingMutex;
    std::vector<std::filesystem::path> m_pendingImports;
};

}  // namespace ae::editor
