#include "adventure/assets/AssetDatabase.h"

#include "adventure/core/IniFile.h"
#include "adventure/core/Log.h"
#include "adventure/core/Profile.h"

#include <stb_image.h>

#include <algorithm>
#include <atomic>
#include <cctype>
#include <charconv>
#include <condition_variable>
#include <cstdio>
#include <deque>
#include <mutex>
#include <random>
#include <thread>

namespace ae {

namespace fs = std::filesystem;

const char* assetTypeName(AssetType type) {
    switch (type) {
        case AssetType::Texture: return "Texture";
        case AssetType::Model: return "Model";
        case AssetType::Audio: return "Audio";
    }
    return "Unknown";
}

namespace {

std::string lowerExtension(const fs::path& path) {
    std::string ext = path.extension().string();
    std::transform(ext.begin(), ext.end(), ext.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return ext;
}

const char* artifactExtension(AssetType type) {
    return type == AssetType::Texture ? ".ktx2" : type == AssetType::Model ? ".aemodel" : ".wav";
}

std::string idText(uint64_t id) {
    char text[17];
    std::snprintf(text, sizeof(text), "%016llx", static_cast<unsigned long long>(id));
    return text;
}

uint64_t newId() {
    static std::mt19937_64 rng = [] {
        std::random_device device;
        std::seed_seq seed{device(), device(), device(), device()};
        return std::mt19937_64(seed);
    }();
    uint64_t id = 0;
    while (id == 0) {
        id = rng();
    }
    return id;
}

// FNV-1a. Not for security, just to notice changes.
struct Hash {
    uint64_t value = 14695981039346656037ull;
    void add(const void* data, size_t size) {
        const auto* p = static_cast<const uint8_t*>(data);
        for (size_t i = 0; i < size; ++i) {
            value = (value ^ p[i]) * 1099511628211ull;
        }
    }
    void add(const std::string& text) { add(text.data(), text.size() + 1); }
};

fs::path withSuffix(fs::path path, const char* suffix) {
    path += suffix;
    return path;
}

// The settings that matter for a type, as they are in the .meta file.
void settingsToIni(IniFile& ini, AssetType type, const ImportSettings& s) {
    if (type == AssetType::Texture) {
        ini.setBool("texture", "compress", s.compress);
        ini.setBool("texture", "mipmaps", s.mipmaps);
        ini.setBool("texture", "color", s.color);
        ini.setInt("texture", "max_size", s.maxSize);
    } else if (type == AssetType::Model) {
        ini.setFloat("model", "scale", s.scale);
    }
}

ImportSettings defaultSettings(AssetType type, const fs::path& file) {
    ImportSettings s;
    std::vector<uint8_t> bytes;
    int w = 0;
    int h = 0;
    int channels = 0;
    if (type == AssetType::Texture && readFileBytes(file, bytes) &&
        stbi_info_from_memory(bytes.data(), static_cast<int>(bytes.size()), &w, &h, &channels) != 0 && std::min(w, h) < 64) {
        // Small images are usually pixel art or icons, where compression
        // artifacts show most and saves least.
        s.compress = false;
        s.mipmaps = false;
    }
    return s;
}

}  // namespace

std::optional<AssetType> assetTypeOf(const fs::path& path) {
    const std::string ext = lowerExtension(path);
    for (const char* e : {".png", ".jpg", ".jpeg", ".tga", ".bmp", ".ktx2"}) {
        if (ext == e) return AssetType::Texture;
    }
    for (const char* e : {".gltf", ".glb"}) {
        if (ext == e) return AssetType::Model;
    }
    for (const char* e : {".wav", ".mp3", ".flac", ".ogg"}) {
        if (ext == e) return AssetType::Audio;
    }
    return {};
}

struct AssetDatabase::Entry : Asset {
    bool requested = false;  // someone uses it: import again by itself when it changes
    int job = 0;             // the newest import started; older results are ignored
};

struct AssetDatabase::Job {
    uint64_t id = 0;
    int number = 0;
    AssetType type = AssetType::Texture;
    std::string path;
    ImportSettings settings;
    fs::path source;
    fs::path cacheDir;
};

struct AssetDatabase::Result {
    uint64_t id = 0;
    int number = 0;
    fs::path artifact;  // empty if it failed
    std::string error;
};

struct AssetDatabase::Worker {
    std::mutex mutex;
    std::condition_variable wake;
    std::deque<Job> jobs;
    std::vector<Result> results;
    std::optional<Listing> listing;  // a new look at the folder, not yet picked up
    int generation = 0;              // goes up when we change files; older listings are out of date
    size_t running = 0;
    bool stop = false;
    std::thread thread;
};

AssetDatabase::AssetDatabase() = default;

AssetDatabase::~AssetDatabase() {
    close();
}

void AssetDatabase::close() {
    if (m_worker != nullptr) {
        {
            std::lock_guard lock(m_worker->mutex);
            m_worker->stop = true;
        }
        m_worker->wake.notify_all();
        m_worker->thread.join();  // waits for the import it's on, if any
        m_worker.reset();
    }
    m_assets.clear();
    m_byPath.clear();
    m_files.clear();
}

void AssetDatabase::open(const fs::path& projectDir, Options options) {
    close();
    std::error_code ec;
    m_assetsDir = projectDir / "assets";
    m_cacheDir = projectDir / ".cache" / "assets";
    m_options = options;
    rescan();
    if (!options.background) {
        return;
    }
    m_worker = std::make_unique<Worker>();
    m_worker->thread = std::thread([worker = m_worker.get(), root = m_assetsDir] {
        AE_PROFILE_THREAD_NAME("Assets");
        std::unique_lock lock(worker->mutex);
        while (!worker->stop) {
            if (!worker->jobs.empty()) {
                const Job job = std::move(worker->jobs.front());
                worker->jobs.pop_front();
                worker->running = 1;
                lock.unlock();
                Result result = runJob(job);
                lock.lock();
                worker->running = 0;
                worker->results.push_back(std::move(result));
                continue;
            }
            if (worker->wake.wait_for(lock, std::chrono::milliseconds(700),
                                      [&] { return worker->stop || !worker->jobs.empty(); })) {
                continue;
            }
            const int generation = worker->generation;
            lock.unlock();
            Listing listing = listFiles(root);
            lock.lock();
            if (generation == worker->generation) {
                worker->listing = std::move(listing);
            }
        }
    });
}

// ---------------------------------------------------------------------------
// The folder
// ---------------------------------------------------------------------------

AssetDatabase::Listing AssetDatabase::listFiles(const fs::path& root) {
    Listing files;
    std::error_code ec;
    for (auto it = fs::recursive_directory_iterator(root, fs::directory_options::skip_permission_denied, ec);
         !ec && it != fs::recursive_directory_iterator(); it.increment(ec)) {
        std::error_code e;
        if (!it->is_regular_file(e)) {
            continue;
        }
        const FileStamp stamp{it->file_size(e), static_cast<int64_t>(it->last_write_time(e).time_since_epoch().count())};
        if (!e) {
            files.emplace(it->path().lexically_relative(root).generic_string(), stamp);
        }
    }
    return files;
}

void AssetDatabase::discardListing() {
    if (m_worker != nullptr) {
        std::lock_guard lock(m_worker->mutex);
        ++m_worker->generation;
        m_worker->listing.reset();
    }
}

bool AssetDatabase::rescan() {
    discardListing();
    return apply(listFiles(m_assetsDir));
}

bool AssetDatabase::readMeta(Entry& entry) {
    const fs::path source = m_assetsDir / entry.path;
    const fs::path path = withSuffix(source, ".meta");
    std::error_code ec;
    if (!fs::exists(source, ec)) {
        return false;  // gone again already
    }
    if (!fs::exists(path, ec)) {
        entry.id = newId();
        entry.settings = defaultSettings(entry.type, source);
        writeMeta(entry);
        return true;
    }
    IniFile ini;
    std::string error;
    const bool loaded = ini.load(path, error);
    const std::string id = ini.get("asset", "id");
    const auto [end, result] = std::from_chars(id.data(), id.data() + id.size(), entry.id, 16);
    if (!loaded || result != std::errc{} || end != id.data() + id.size() || entry.id == 0) {
        // Don't make up a new ID over it: scenes may refer to the real one.
        log::error("{} is damaged; fix it, or delete it to give the asset a new ID", path.string());
        return false;
    }
    ImportSettings& s = entry.settings;
    s.compress = ini.getBool("texture", "compress", s.compress);
    s.mipmaps = ini.getBool("texture", "mipmaps", s.mipmaps);
    s.color = ini.getBool("texture", "color", s.color);
    s.maxSize = std::max(0, ini.getInt("texture", "max_size", s.maxSize));
    s.scale = std::clamp(ini.getFloat("model", "scale", s.scale), 0.0001f, 10000.0f);
    return true;
}

void AssetDatabase::writeMeta(const Entry& entry) {
    if (!m_options.writeMeta) {
        return;
    }
    IniFile ini;
    ini.set("asset", "id", idText(entry.id));
    settingsToIni(ini, entry.type, entry.settings);
    const fs::path path = withSuffix(m_assetsDir / entry.path, ".meta");
    if (!ini.save(path)) {
        log::error("Could not write {}", path.string());
    }
}

// Brings the list in line with what's on disk.
bool AssetDatabase::apply(const Listing& files) {
    // .meta files come and go with their asset; they aren't news by themselves.
    bool changed = false;
    const auto matters = [](const std::string& path) { return !path.ends_with(".meta"); };
    for (const auto& [path, stamp] : m_files) {
        changed |= matters(path) && !files.contains(path);
    }
    std::vector<std::string> appeared;
    std::vector<std::string> touched;
    for (const auto& [path, stamp] : files) {
        const auto old = m_files.find(path);
        if (old == m_files.end()) {
            appeared.push_back(path);
            changed |= matters(path);
        } else if (old->second != stamp) {
            touched.push_back(path);
        }
    }

    // Forget what's gone, but keep it at hand: the same ID may turn up below
    // under another name, if a file was moved together with its .meta.
    std::unordered_map<uint64_t, std::unique_ptr<Entry>> gone;
    for (auto it = m_assets.begin(); it != m_assets.end();) {
        if (!files.contains(it->second->path)) {
            m_byPath.erase(it->second->path);
            gone.emplace(it->first, std::move(it->second));
            it = m_assets.erase(it);
        } else {
            ++it;
        }
    }
    m_files = files;

    // In a fixed order, so which of two copies keeps its ID isn't random.
    // Copying a file with its .meta gives both the same ID. If we know one of
    // them already it keeps it; otherwise the one with the older .meta does.
    const auto metaTime = [&](const std::string& path) {
        const auto it = files.find(path + ".meta");
        return it == files.end() ? INT64_MAX : it->second.time;
    };
    std::sort(appeared.begin(), appeared.end(), [&](const std::string& a, const std::string& b) {
        return std::pair(metaTime(a), a) < std::pair(metaTime(b), b);
    });
    const auto add = [&](const std::string& path) {
        const auto type = assetTypeOf(path);
        if (!type || m_byPath.contains(path)) {
            return;
        }
        auto entry = std::make_unique<Entry>();
        entry->type = *type;
        entry->path = path;
        if (!readMeta(*entry)) {
            return;
        }
        if (const auto twin = m_assets.find(entry->id); twin != m_assets.end()) {
            log::info("{} is a copy of {}, so it gets an ID of its own", path, twin->second->path);
            entry->id = newId();
            writeMeta(*entry);
        } else if (const auto moved = gone.find(entry->id); moved != gone.end()) {
            log::info("{} moved to {}", moved->second->path, path);
            entry->requested = moved->second->requested;
            entry->artifact = moved->second->artifact;
            entry->version = moved->second->version;
            entry->job = moved->second->job;
        }
        m_byPath[path] = entry->id;
        const uint64_t id = entry->id;
        const bool restart = entry->requested;
        Entry& added = *(m_assets[id] = std::move(entry));
        if (restart) {
            start(added);
        }
    };
    for (const std::string& path : appeared) {
        add(path);
    }

    for (const std::string& path : touched) {
        std::vector<Entry*> affected;
        if (path.ends_with(".meta")) {
            // Edited by hand or by version control: take the new settings.
            const std::string owner = path.substr(0, path.size() - 5);
            const auto it = m_byPath.find(owner);
            if (it == m_byPath.end()) {
                add(owner);  // perhaps it was damaged before
                continue;
            }
            Entry& entry = *m_assets.at(it->second);
            Entry fresh;
            fresh.type = entry.type;
            fresh.path = entry.path;
            if (!readMeta(fresh)) {
                continue;
            }
            if (fresh.id != entry.id && !m_assets.contains(fresh.id)) {
                auto node = m_assets.extract(entry.id);
                node.key() = fresh.id;
                node.mapped()->id = fresh.id;
                it->second = fresh.id;
                m_assets.insert(std::move(node));
                changed = true;
            }
            if (fresh.settings != entry.settings) {
                entry.settings = fresh.settings;
                affected.push_back(&entry);
            }
        } else if (const auto it = m_byPath.find(path); it != m_byPath.end()) {
            affected.push_back(m_assets.at(it->second).get());
        } else if (lowerExtension(path) == ".bin") {
            // Geometry that a .gltf in the same folder may be using.
            const fs::path folder = fs::path(path).parent_path();
            for (auto& [id, entry] : m_assets) {
                if (lowerExtension(entry->path) == ".gltf" && fs::path(entry->path).parent_path() == folder) {
                    affected.push_back(entry.get());
                }
            }
        }
        for (Entry* entry : affected) {
            entry->state = Asset::State::Idle;
            if (entry->requested) {
                start(*entry);
            }
        }
    }
    return changed;
}

bool AssetDatabase::update() {
    if (m_worker == nullptr) {
        return false;
    }
    std::vector<Result> results;
    std::optional<Listing> listing;
    {
        std::lock_guard lock(m_worker->mutex);
        results.swap(m_worker->results);
        listing.swap(m_worker->listing);
    }
    for (const Result& result : results) {
        finish(result);
    }
    return listing && apply(*listing);
}

// ---------------------------------------------------------------------------
// Importing
// ---------------------------------------------------------------------------

AssetDatabase::Result AssetDatabase::runJob(const Job& job) {
    AE_PROFILE_FUNCTION();
    Result result{.id = job.id, .number = job.number, .artifact = {}, .error = {}};
    std::vector<uint8_t> bytes;
    if (!readFileBytes(job.source, bytes)) {
        result.error = "can't read the file";
        return result;
    }

    // Everything that decides what the result looks like.
    Hash hash;
    hash.add(bytes.data(), bytes.size());
    IniFile settings;
    settingsToIni(settings, job.type, job.settings);
    hash.add(settings.toString());
    hash.add(std::to_string(kImporterVersion));
    if (job.type == AssetType::Model) {
        hash.add(fs::path(job.path).parent_path().generic_string());  // its texture paths depend on this
        for (const fs::path& dependency : importDependencies(job.source)) {
            if (readFileBytes(dependency, bytes)) {
                hash.add(bytes.data(), bytes.size());
            }
        }
    }
    const std::string prefix = idText(job.id) + "-";
    const std::string name = prefix + idText(hash.value) + artifactExtension(job.type);
    const fs::path artifact = job.cacheDir / name;
    std::error_code ec;
    if (fs::exists(artifact, ec)) {
        result.artifact = artifact;
        return result;
    }

    if (lowerExtension(job.source) == ".ktx2") {
        // Ready to load as it is.
        result.artifact = job.source;
        return result;
    }

    // Import into a folder of our own and move the result into place, so
    // another program (or a crash) never sees half of one.
    static std::atomic<int> counter = 0;
    const fs::path temp = job.cacheDir / ("tmp-" + idText(newId()) + std::to_string(counter++));
    fs::create_directories(temp, ec);
    if (ec) {
        result.error = "can't create " + job.cacheDir.string();
        return result;
    }
    const fs::path output = temp / name;
    bool ok = false;
    switch (job.type) {
        case AssetType::Texture: ok = importTexture(job.source, job.settings, output, result.error); break;
        case AssetType::Model: ok = importModel(job.source, job.path, job.settings, output, result.error); break;
        case AssetType::Audio: ok = importAudio(job.source, output, result.error); break;
    }
    if (ok) {
        // The main file goes last: when it's there, everything is.
        for (const auto& file : fs::directory_iterator(temp, ec)) {
            if (file.path() != output) {
                fs::rename(file.path(), job.cacheDir / file.path().filename(), ec);
            }
        }
        fs::rename(output, artifact, ec);
        if (ec && !fs::exists(artifact)) {
            result.error = "can't write to " + job.cacheDir.string();
        } else {
            result.artifact = artifact;
        }
    }
    fs::remove_all(temp, ec);
    if (result.artifact.empty() && result.error.empty()) {
        result.error = "the import failed";
    }
    return result;
}

void AssetDatabase::start(Entry& entry) {
    Job job{
        .id = entry.id,
        .number = ++entry.job,
        .type = entry.type,
        .path = entry.path,
        .settings = entry.settings,
        .source = m_assetsDir / entry.path,
        .cacheDir = m_cacheDir,
    };
    entry.state = Asset::State::Importing;
    if (m_worker == nullptr) {
        finish(runJob(job));
        return;
    }
    {
        std::lock_guard lock(m_worker->mutex);
        // Only the newest settings matter: drop an older request still waiting.
        std::erase_if(m_worker->jobs, [&](const Job& j) { return j.id == job.id; });
        m_worker->jobs.push_back(std::move(job));
    }
    m_worker->wake.notify_all();
}

void AssetDatabase::finish(const Result& result) {
    const auto it = m_assets.find(result.id);
    if (it == m_assets.end() || it->second->job != result.number) {
        return;  // deleted, or changed again since
    }
    Entry& entry = *it->second;
    if (result.artifact.empty()) {
        entry.state = Asset::State::Failed;
        entry.error = result.error;
        log::error("Could not import {}: {}", entry.path, result.error);
        return;
    }
    entry.state = Asset::State::Ready;
    entry.error.clear();
    entry.artifact = result.artifact;
    ++entry.version;

    // Older results of this asset are no use to anyone now.
    if (result.artifact.parent_path() == m_cacheDir) {
        const std::string prefix = idText(entry.id) + "-";
        const std::string keep = result.artifact.filename().string();
        std::error_code ec;
        std::vector<fs::path> old;
        for (const auto& file : fs::directory_iterator(m_cacheDir, ec)) {
            const std::string name = file.path().filename().string();
            if (name.starts_with(prefix) && !name.starts_with(keep)) {
                old.push_back(file.path());
            }
        }
        for (const fs::path& path : old) {
            fs::remove(path, ec);
        }
    }
}

const Asset* AssetDatabase::request(uint64_t id) {
    const auto it = m_assets.find(id);
    if (it == m_assets.end()) {
        return nullptr;
    }
    Entry& entry = *it->second;
    entry.requested = true;
    if (entry.state == Asset::State::Idle) {
        start(entry);
    }
    return entry.artifact.empty() ? nullptr : &entry;
}

size_t AssetDatabase::importing() const {
    if (m_worker == nullptr) {
        return 0;
    }
    std::lock_guard lock(m_worker->mutex);
    return m_worker->jobs.size() + m_worker->running;
}

// ---------------------------------------------------------------------------
// Looking up and changing
// ---------------------------------------------------------------------------

const Asset* AssetDatabase::find(uint64_t id) const {
    const auto it = m_assets.find(id);
    return it == m_assets.end() ? nullptr : it->second.get();
}

const Asset* AssetDatabase::findByPath(std::string_view path) const {
    const auto it = m_byPath.find(std::string(path));
    return it == m_byPath.end() ? nullptr : find(it->second);
}

const Asset* AssetDatabase::find(const AssetRef& ref) const {
    const Asset* asset = ref.id != 0 ? find(ref.id) : nullptr;
    return asset != nullptr || ref.path.empty() ? asset : findByPath(ref.path);
}

std::vector<const Asset*> AssetDatabase::list(std::optional<AssetType> type) const {
    std::vector<const Asset*> out;
    for (const auto& [id, entry] : m_assets) {
        if (!type || entry->type == *type) {
            out.push_back(entry.get());
        }
    }
    std::sort(out.begin(), out.end(), [](const Asset* a, const Asset* b) { return a->path < b->path; });
    return out;
}

void AssetDatabase::setSettings(uint64_t id, const ImportSettings& settings) {
    const auto it = m_assets.find(id);
    if (it == m_assets.end() || it->second->settings == settings) {
        return;
    }
    it->second->settings = settings;
    writeMeta(*it->second);
    start(*it->second);
}

void AssetDatabase::reimport(uint64_t id) {
    const auto it = m_assets.find(id);
    if (it == m_assets.end()) {
        return;
    }
    // Without its result in the cache, it has to be made again.
    std::error_code ec;
    if (it->second->artifact.parent_path() == m_cacheDir) {
        fs::remove(it->second->artifact, ec);
    }
    start(*it->second);
}

bool AssetDatabase::move(uint64_t id, const std::string& newPath, std::string& error) {
    const auto it = m_assets.find(id);
    if (it == m_assets.end()) {
        error = "no such asset";
        return false;
    }
    Entry& entry = *it->second;
    const fs::path from = m_assetsDir / entry.path;
    const fs::path to = m_assetsDir / newPath;
    const std::string relative = to.lexically_normal().lexically_relative(m_assetsDir.lexically_normal()).generic_string();
    std::error_code ec;
    if (relative.empty() || relative.starts_with("..") || lowerExtension(from) != lowerExtension(to)) {
        error = "the new name has to stay in the assets folder and keep its file type";
        return false;
    }
    if (relative == entry.path) {
        return true;
    }
    if (fs::exists(to, ec) || fs::exists(withSuffix(to, ".meta"), ec)) {
        error = relative + " already exists";
        return false;
    }
    fs::create_directories(to.parent_path(), ec);
    fs::rename(from, to, ec);
    if (ec) {
        error = ec.message();
        return false;
    }
    fs::rename(withSuffix(from, ".meta"), withSuffix(to, ".meta"), ec);
    m_byPath.erase(entry.path);
    m_byPath[relative] = id;
    // So the next look at the folder doesn't take this for a change.
    for (const char* suffix : {"", ".meta"}) {
        if (auto node = m_files.extract(entry.path + suffix); !node.empty()) {
            node.key() = relative + suffix;
            m_files.insert(std::move(node));
        }
    }
    entry.path = relative;
    discardListing();
    if (entry.type == AssetType::Model && entry.requested) {
        start(entry);  // its texture paths are relative to where it is
    } else if (lowerExtension(entry.path) == ".ktx2" && !entry.artifact.empty()) {
        entry.artifact = to;
    }
    return true;
}

bool AssetDatabase::remove(uint64_t id, std::string& error) {
    const auto it = m_assets.find(id);
    if (it == m_assets.end()) {
        error = "no such asset";
        return false;
    }
    const std::string path = it->second->path;
    std::error_code ec;
    if (!fs::remove(m_assetsDir / path, ec) || ec) {
        error = ec ? ec.message() : "the file is already gone";
        return false;
    }
    fs::remove(withSuffix(m_assetsDir / path, ".meta"), ec);
    std::vector<fs::path> old;
    for (const auto& file : fs::directory_iterator(m_cacheDir, ec)) {
        if (file.path().filename().string().starts_with(idText(id) + "-")) {
            old.push_back(file.path());
        }
    }
    for (const fs::path& file : old) {
        fs::remove(file, ec);
    }
    m_files.erase(path);
    m_files.erase(path + ".meta");
    m_byPath.erase(path);
    m_assets.erase(it);
    discardListing();
    return true;
}

}  // namespace ae
