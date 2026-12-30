#include "adventure/core/Project.h"

#include "adventure/core/IniFile.h"

#include <algorithm>

namespace ae {

bool ProjectSettings::load(const std::filesystem::path& projectDir, std::string& error) {
    const auto path = projectDir / kFileName;
    if (!std::filesystem::exists(path)) {
        return true;  // no file: defaults
    }
    IniFile ini;
    if (!ini.load(path, error)) {
        return false;
    }
    name = ini.get("project", "name", name);
    game = ini.get("project", "game", game);
    if (game == "demo3d") {
        game = "scene";
    }
    scene = ini.get("project", "scene", scene);
    windowWidth = std::max(320, ini.getInt("runtime", "window_width", windowWidth));
    windowHeight = std::max(240, ini.getInt("runtime", "window_height", windowHeight));
    vsync = ini.getBool("runtime", "vsync", vsync);
    fixedUpdateHz = ini.getInt("runtime", "fixed_update_hz", fixedUpdateHz);
    return true;
}

bool ProjectSettings::save(const std::filesystem::path& projectDir) const {
    IniFile ini;
    ini.set("project", "name", name);
    ini.set("project", "game", game);
    ini.set("project", "scene", scene);
    ini.setInt("runtime", "window_width", windowWidth);
    ini.setInt("runtime", "window_height", windowHeight);
    ini.setBool("runtime", "vsync", vsync);
    ini.setInt("runtime", "fixed_update_hz", fixedUpdateHz);
    return ini.save(projectDir / kFileName);
}

double ProjectSettings::fixedTimestep() const {
    return 1.0 / static_cast<double>(std::clamp(fixedUpdateHz, 10, 1000));
}

}  // namespace ae
