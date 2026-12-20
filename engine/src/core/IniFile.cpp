#include "adventure/core/IniFile.h"

#include <charconv>
#include <fstream>
#include <sstream>

namespace ae {

namespace {

std::string_view trim(std::string_view s) {
    const auto first = s.find_first_not_of(" \t\r");
    if (first == std::string_view::npos) {
        return {};
    }
    const auto last = s.find_last_not_of(" \t\r");
    return s.substr(first, last - first + 1);
}

}  // namespace

bool IniFile::parse(std::string_view text, std::string& error) {
    m_sections.clear();
    m_sections.push_back({"", {}});
    size_t start = 0;
    int lineNumber = 0;
    while (start < text.size()) {
        size_t end = text.find('\n', start);
        if (end == std::string_view::npos) {
            end = text.size();
        }
        ++lineNumber;
        const std::string_view line = trim(text.substr(start, end - start));
        start = end + 1;
        if (line.empty() || line[0] == '#' || line[0] == ';') {
            continue;
        }
        if (line.front() == '[') {
            if (line.back() != ']') {
                error = "line " + std::to_string(lineNumber) + ": missing ']'";
                return false;
            }
            m_sections.push_back({std::string(trim(line.substr(1, line.size() - 2))), {}});
            continue;
        }
        const auto eq = line.find('=');
        if (eq == std::string_view::npos) {
            error = "line " + std::to_string(lineNumber) + ": expected 'key = value'";
            return false;
        }
        m_sections.back().values.emplace_back(std::string(trim(line.substr(0, eq))),
                                              std::string(trim(line.substr(eq + 1))));
    }
    return true;
}

bool IniFile::load(const std::filesystem::path& path, std::string& error) {
    std::ifstream file(path, std::ios::binary);
    if (!file) {
        error = "cannot open " + path.string();
        return false;
    }
    std::ostringstream ss;
    ss << file.rdbuf();
    return parse(ss.str(), error);
}

std::string IniFile::toString() const {
    std::string out;
    for (const Section& section : m_sections) {
        if (section.values.empty()) {
            continue;
        }
        if (!section.name.empty()) {
            if (!out.empty()) {
                out += "\n";
            }
            out += "[" + section.name + "]\n";
        }
        for (const auto& [key, value] : section.values) {
            out += key + " = " + value + "\n";
        }
    }
    return out;
}

bool IniFile::save(const std::filesystem::path& path) const {
    std::error_code ec;
    if (path.has_parent_path()) {
        std::filesystem::create_directories(path.parent_path(), ec);
    }
    std::ofstream file(path, std::ios::binary | std::ios::trunc);
    if (!file) {
        return false;
    }
    file << toString();
    return static_cast<bool>(file);
}

const std::string* IniFile::find(std::string_view section, std::string_view key) const {
    // Later entries win, like most INI readers.
    const std::string* found = nullptr;
    for (const Section& s : m_sections) {
        if (s.name != section) {
            continue;
        }
        for (const auto& [k, v] : s.values) {
            if (k == key) {
                found = &v;
            }
        }
    }
    return found;
}

bool IniFile::has(std::string_view section, std::string_view key) const {
    return find(section, key) != nullptr;
}

std::string IniFile::get(std::string_view section, std::string_view key, std::string_view fallback) const {
    const std::string* v = find(section, key);
    return v != nullptr ? *v : std::string(fallback);
}

float IniFile::getFloat(std::string_view section, std::string_view key, float fallback) const {
    const std::string* v = find(section, key);
    if (v == nullptr) {
        return fallback;
    }
    // istringstream with the classic locale: "1.5" means 1.5 whatever the system locale.
    std::istringstream in(*v);
    in.imbue(std::locale::classic());
    float out = 0.0f;
    return (in >> out) ? out : fallback;
}

int IniFile::getInt(std::string_view section, std::string_view key, int fallback) const {
    const std::string* v = find(section, key);
    int out = 0;
    if (v == nullptr || std::from_chars(v->data(), v->data() + v->size(), out).ec != std::errc{}) {
        return fallback;
    }
    return out;
}

bool IniFile::getBool(std::string_view section, std::string_view key, bool fallback) const {
    const std::string* v = find(section, key);
    if (v == nullptr) {
        return fallback;
    }
    if (*v == "true" || *v == "1" || *v == "yes" || *v == "on") {
        return true;
    }
    if (*v == "false" || *v == "0" || *v == "no" || *v == "off") {
        return false;
    }
    return fallback;
}

void IniFile::set(std::string_view section, std::string_view key, std::string_view value) {
    if (m_sections.empty()) {
        m_sections.push_back({"", {}});
    }
    Section* target = nullptr;
    for (Section& s : m_sections) {
        if (s.name == section) {
            target = &s;
        }
    }
    if (target == nullptr) {
        m_sections.push_back({std::string(section), {}});
        target = &m_sections.back();
    }
    for (auto& [k, v] : target->values) {
        if (k == key) {
            v = std::string(value);
            return;
        }
    }
    target->values.emplace_back(std::string(key), std::string(value));
}

void IniFile::setFloat(std::string_view section, std::string_view key, float value) {
    std::ostringstream out;
    out.imbue(std::locale::classic());
    out << value;
    set(section, key, out.str());
}

void IniFile::setInt(std::string_view section, std::string_view key, int value) {
    set(section, key, std::to_string(value));
}

void IniFile::setBool(std::string_view section, std::string_view key, bool value) {
    set(section, key, value ? "true" : "false");
}

}  // namespace ae
