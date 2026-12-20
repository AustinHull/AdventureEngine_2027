#include "Preferences.h"

#include <adventure/core/IniFile.h>
#include <adventure/core/Log.h>

#include <SDL3/SDL_filesystem.h>
#include <SDL3/SDL_stdinc.h>

#include <algorithm>

namespace ae::editor {

std::filesystem::path Preferences::defaultPath() {
    char* dir = SDL_GetPrefPath("AdventureEngine", "AdventureEditor");
    if (dir == nullptr) {
        return "preferences.ini";  // no per-user folder: next to the working directory
    }
    std::filesystem::path path = std::filesystem::path(reinterpret_cast<const char8_t*>(dir)) / "preferences.ini";
    SDL_free(dir);
    return path;
}

void Preferences::load(const std::filesystem::path& path) {
    if (!std::filesystem::exists(path)) {
        return;
    }
    IniFile ini;
    std::string error;
    if (!ini.load(path, error)) {
        log::warn("Ignoring preferences ({}): {}", path.string(), error);
        return;
    }
    flySpeed = std::clamp(ini.getFloat("camera", "fly_speed", flySpeed), 0.1f, 200.0f);
    lookSensitivity = std::clamp(ini.getFloat("camera", "look_sensitivity", lookSensitivity), 0.01f, 2.0f);
    invertY = ini.getBool("camera", "invert_y", invertY);
    orbitSensitivity = std::clamp(ini.getFloat("camera", "orbit_sensitivity", orbitSensitivity), 0.01f, 2.0f);
    translateSnap = std::max(0.001f, ini.getFloat("gizmo", "translate_snap", translateSnap));
    rotateSnap = std::max(0.1f, ini.getFloat("gizmo", "rotate_snap", rotateSnap));
    scaleSnap = std::max(0.001f, ini.getFloat("gizmo", "scale_snap", scaleSnap));
    snap = ini.getBool("gizmo", "snap", snap);
    const std::string themeName = ini.get("interface", "theme", "dark");
    theme = themeName == "light" ? Theme::Light : themeName == "classic" ? Theme::Classic : Theme::Dark;
    uiScale = std::clamp(ini.getFloat("interface", "ui_scale", uiScale), 0.5f, 3.0f);
    showLightIcons = ini.getBool("interface", "show_light_icons", showLightIcons);
    undoLimit = std::clamp(ini.getInt("interface", "undo_limit", undoLimit), 10, 10000);
}

bool Preferences::save(const std::filesystem::path& path) const {
    IniFile ini;
    ini.setFloat("camera", "fly_speed", flySpeed);
    ini.setFloat("camera", "look_sensitivity", lookSensitivity);
    ini.setBool("camera", "invert_y", invertY);
    ini.setFloat("camera", "orbit_sensitivity", orbitSensitivity);
    ini.setFloat("gizmo", "translate_snap", translateSnap);
    ini.setFloat("gizmo", "rotate_snap", rotateSnap);
    ini.setFloat("gizmo", "scale_snap", scaleSnap);
    ini.setBool("gizmo", "snap", snap);
    ini.set("interface", "theme", theme == Theme::Light ? "light" : theme == Theme::Classic ? "classic" : "dark");
    ini.setFloat("interface", "ui_scale", uiScale);
    ini.setBool("interface", "show_light_icons", showLightIcons);
    ini.setInt("interface", "undo_limit", undoLimit);
    return ini.save(path);
}

}  // namespace ae::editor
