#pragma once

#include <format>
#include <string>
#include <string_view>
#include <vector>

// Minimal thread-safe logger. Messages go to stdout/stderr and into a ring
// buffer the editor's Console panel reads from.
namespace ae::log {

enum class Level { Trace, Info, Warn, Error };

struct Entry {
    Level level;
    std::string message;
};

void write(Level level, std::string_view message);

// Copy of the most recent messages (oldest first). Used by the editor console.
std::vector<Entry> recent();
void clearRecent();

template <class... Args>
void trace(std::format_string<Args...> fmt, Args&&... args) {
    write(Level::Trace, std::format(fmt, std::forward<Args>(args)...));
}
template <class... Args>
void info(std::format_string<Args...> fmt, Args&&... args) {
    write(Level::Info, std::format(fmt, std::forward<Args>(args)...));
}
template <class... Args>
void warn(std::format_string<Args...> fmt, Args&&... args) {
    write(Level::Warn, std::format(fmt, std::forward<Args>(args)...));
}
template <class... Args>
void error(std::format_string<Args...> fmt, Args&&... args) {
    write(Level::Error, std::format(fmt, std::forward<Args>(args)...));
}

}  // namespace ae::log
