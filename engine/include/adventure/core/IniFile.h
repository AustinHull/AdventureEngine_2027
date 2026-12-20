#pragma once

#include <filesystem>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace ae {

// A tiny INI reader/writer for settings files people may edit by hand:
//
//   # comment (';' works too)
//   [camera]
//   fly_speed = 4.0
//   invert_y = false
//
// Keys live in sections; keys before any [section] are in section "". Order
// is kept, so saving a file you loaded doesn't shuffle it (comments are not
// kept). Getters take a default, returned if the key is missing or doesn't
// parse, so adding a new setting never breaks an old file.
class IniFile {
public:
    bool parse(std::string_view text, std::string& error);
    bool load(const std::filesystem::path& path, std::string& error);
    bool save(const std::filesystem::path& path) const;
    std::string toString() const;

    bool has(std::string_view section, std::string_view key) const;
    std::string get(std::string_view section, std::string_view key, std::string_view fallback = {}) const;
    float getFloat(std::string_view section, std::string_view key, float fallback) const;
    int getInt(std::string_view section, std::string_view key, int fallback) const;
    bool getBool(std::string_view section, std::string_view key, bool fallback) const;

    void set(std::string_view section, std::string_view key, std::string_view value);
    void setFloat(std::string_view section, std::string_view key, float value);
    void setInt(std::string_view section, std::string_view key, int value);
    void setBool(std::string_view section, std::string_view key, bool value);

private:
    struct Section {
        std::string name;
        std::vector<std::pair<std::string, std::string>> values;
    };
    const std::string* find(std::string_view section, std::string_view key) const;
    std::vector<Section> m_sections;
};

}  // namespace ae
