#pragma once

#include <chrono>
#include <filesystem>
#include <vector>

namespace ae {

// Polls a handful of files for changes (cheap enough for shaders and a few
// assets). poll() returns true once per change, after the file has stopped
// changing for one poll interval, so half-written files are skipped.
class FileWatcher {
public:
    explicit FileWatcher(std::chrono::milliseconds interval = std::chrono::milliseconds(300)) : m_interval(interval) {}

    void watch(const std::filesystem::path& path);
    void clear() { m_files.clear(); }
    bool poll();

private:
    struct Entry {
        std::filesystem::path path;
        std::filesystem::file_time_type seen{};     // last time we reported
        std::filesystem::file_time_type pending{};  // newest time observed
    };
    std::vector<Entry> m_files;
    std::chrono::milliseconds m_interval;
    std::chrono::steady_clock::time_point m_lastPoll{};
};

}  // namespace ae
