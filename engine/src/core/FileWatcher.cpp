#include "adventure/core/FileWatcher.h"

#include <system_error>

namespace ae {
namespace {

std::filesystem::file_time_type writeTime(const std::filesystem::path& path) {
    std::error_code ec;
    auto t = std::filesystem::last_write_time(path, ec);
    return ec ? std::filesystem::file_time_type{} : t;
}

}  // namespace

void FileWatcher::watch(const std::filesystem::path& path) {
    const auto t = writeTime(path);
    m_files.push_back({path, t, t});
}

bool FileWatcher::poll() {
    const auto now = std::chrono::steady_clock::now();
    if (now - m_lastPoll < m_interval) {
        return false;
    }
    m_lastPoll = now;

    bool changed = false;
    for (Entry& e : m_files) {
        const auto t = writeTime(e.path);
        if (t != e.pending) {
            e.pending = t;  // still being written: wait for it to settle
        } else if (t != e.seen) {
            e.seen = t;  // stable for one interval: report it
            changed = true;
        }
    }
    return changed;
}

}  // namespace ae
