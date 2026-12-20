#pragma once

#include <filesystem>
#include <string>

namespace ae::editor {

// Personal editor settings: how *you* like the editor, not how the project
// is set up (that's ProjectSettings, in the project's project.ini). They live
// in the per-user folder SDL picks (e.g. ~/.local/share/AdventureEngine/
// AdventureEditor/ on Linux, %APPDATA%\AdventureEngine\AdventureEditor\ on
// Windows) as preferences.ini, and are saved whenever they change.
struct Preferences {
    enum class Theme { Dark, Light, Classic };

    // Camera
    float flySpeed = 4.0f;             // units per second
    float lookSensitivity = 0.12f;     // degrees per pixel
    bool invertY = false;
    float orbitSensitivity = 0.3f;     // degrees per pixel (Alt + drag)

    // Gizmos: snapping steps while snap is on (or Ctrl is held)
    float translateSnap = 0.5f;
    float rotateSnap = 15.0f;          // degrees
    float scaleSnap = 0.1f;
    bool snap = false;

    // Interface
    Theme theme = Theme::Dark;
    float uiScale = 1.0f;
    bool showLightIcons = true;
    int undoLimit = 200;

    static std::filesystem::path defaultPath();
    // Missing file or keys keep the defaults.
    void load(const std::filesystem::path& path);
    bool save(const std::filesystem::path& path) const;
};

}  // namespace ae::editor
