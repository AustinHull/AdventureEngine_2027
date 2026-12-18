#include "adventure/core/Log.h"

#include <cstdio>
#include <deque>
#include <mutex>

namespace ae::log {
namespace {

constexpr size_t kMaxRecent = 512;

std::mutex g_mutex;
std::deque<Entry> g_recent;

const char* prefix(Level level) {
    switch (level) {
        case Level::Trace: return "[trace]";
        case Level::Info:  return "[info] ";
        case Level::Warn:  return "[warn] ";
        case Level::Error: return "[error]";
    }
    return "";
}

}  // namespace

void write(Level level, std::string_view message) {
    std::lock_guard lock(g_mutex);
    FILE* out = level >= Level::Warn ? stderr : stdout;
    std::fprintf(out, "%s %.*s\n", prefix(level), static_cast<int>(message.size()), message.data());
    std::fflush(out);

    g_recent.push_back({level, std::string(message)});
    if (g_recent.size() > kMaxRecent) {
        g_recent.pop_front();
    }
}

std::vector<Entry> recent() {
    std::lock_guard lock(g_mutex);
    return {g_recent.begin(), g_recent.end()};
}

void clearRecent() {
    std::lock_guard lock(g_mutex);
    g_recent.clear();
}

}  // namespace ae::log
