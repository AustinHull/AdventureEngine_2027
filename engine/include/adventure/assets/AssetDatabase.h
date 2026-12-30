#pragma once

#include "adventure/assets/AssetRef.h"
#include "adventure/assets/Importers.h"

#include <cstdint>
#include <filesystem>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace ae {

const char* assetTypeName(AssetType type);
// By file extension; nothing for files the engine doesn't import.
std::optional<AssetType> assetTypeOf(const std::filesystem::path& path);

struct Asset {
    enum class State {
        Idle,       // not needed yet, or changed since it was imported
        Importing,  // on the background thread
        Ready,
        Failed,     // `error` says why; tried again when the file changes
    };

    uint64_t id = 0;
    AssetType type = AssetType::Texture;
    std::string path;  // relative to assets/, with forward slashes
    ImportSettings settings;
    State state = State::Idle;
    std::string error;

    // The imported result, once there is one. It stays usable while a newer
    // version is being imported. `version` goes up with each new result.
    std::filesystem::path artifact;
    int version = 0;
};

// Knows every asset in a project. Each has a .meta file next to it with its
// permanent ID and import settings: commit those with the asset.
//
//   crate.png
//   crate.png.meta     [asset] id = 4f1c... / [texture] compress = true ...
//
// Imported results go to <project>/.cache/assets, named after the asset's ID
// and a hash of everything that went into them, so they're reused until the
// file, its settings or the importer changes. The folder can be deleted at
// any time.
//
// Use it from one thread. In the background it only reads files and imports.
class AssetDatabase {
public:
    struct Options {
        // Import on a background thread and notice files that change on disk.
        // Off: request() finishes the import before returning.
        bool background = false;
        // Create .meta files for assets that have none. Off, they get an ID
        // that only lasts until the program ends.
        bool writeMeta = false;
    };

    AssetDatabase();
    ~AssetDatabase();
    AssetDatabase(const AssetDatabase&) = delete;
    AssetDatabase& operator=(const AssetDatabase&) = delete;

    void open(const std::filesystem::path& projectDir, Options options);
    void close();
    const std::filesystem::path& assetsDir() const { return m_assetsDir; }

    // Call once per frame. Picks up finished imports and changes on disk.
    // Returns true if the list of assets changed (added, moved, removed).
    bool update();
    // Looks at the folder now, instead of waiting for the background thread.
    bool rescan();

    const Asset* find(uint64_t id) const;
    const Asset* findByPath(std::string_view path) const;
    // By ID, or if that's unknown, by path.
    const Asset* find(const AssetRef& ref) const;
    std::vector<const Asset*> list(std::optional<AssetType> type = {}) const;  // sorted by path

    // Asks for an asset's imported result, importing it if needed. Null if
    // there's no such asset or it can't be imported; in the background, also
    // while the first import is still running.
    const Asset* request(uint64_t id);
    size_t importing() const;  // how many imports are waiting or running

    void setSettings(uint64_t id, const ImportSettings& settings);
    void reimport(uint64_t id);
    // Moves or renames the file and its .meta together. Never replaces a file.
    bool move(uint64_t id, const std::string& newPath, std::string& error);
    // Deletes the file, its .meta and its imported result, for good.
    bool remove(uint64_t id, std::string& error);

private:
    struct FileStamp {
        uint64_t size = 0;
        int64_t time = 0;
        bool operator==(const FileStamp&) const = default;
    };
    using Listing = std::unordered_map<std::string, FileStamp>;
    struct Entry;
    struct Worker;

    static Listing listFiles(const std::filesystem::path& root);
    bool apply(const Listing& files);
    // Call after changing files ourselves: a listing the background thread
    // made before that would undo it.
    void discardListing();
    bool readMeta(Entry& entry);
    void writeMeta(const Entry& entry);
    void start(Entry& entry);
    struct Job;
    struct Result;
    static Result runJob(const Job& job);
    void finish(const Result& result);

    std::filesystem::path m_assetsDir;
    std::filesystem::path m_cacheDir;
    Options m_options;
    std::unordered_map<uint64_t, std::unique_ptr<Entry>> m_assets;
    std::unordered_map<std::string, uint64_t> m_byPath;
    Listing m_files;
    std::unique_ptr<Worker> m_worker;
};

}  // namespace ae
