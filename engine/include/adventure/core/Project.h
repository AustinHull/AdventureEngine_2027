#pragma once

#include <filesystem>
#include <string>

namespace ae {

// Settings that belong to a project and are shared by everyone working on
// it, kept in <project>/project.ini (committed with the project). Personal
// editor settings live in the editor's preferences instead.
//
//   [project]
//   name = Gem Arena
//   game = scene            # what the runtime plays: "scene" or a built-in game
//   scene = scenes/main.scene.json   # the startup scene, relative to assets/
//
//   [runtime]
//   window_width = 1280
//   window_height = 720
//   vsync = true
//   fixed_update_hz = 60    # gameplay steps per second (Layer::onFixedUpdate)
struct ProjectSettings {
    static constexpr const char* kFileName = "project.ini";

    std::string name = "Untitled";
    // "scene" plays the project's startup scene. Until projects carry their own
    // scripts (milestone 8), a project can instead pick a game built into the
    // runtime: gem-arena or sprite-stress. ("demo3d" is the old name for scene.)
    std::string game = "scene";
    std::string scene;
    int windowWidth = 1280;
    int windowHeight = 720;
    bool vsync = true;
    int fixedUpdateHz = 60;

    // Missing file or keys keep the defaults above. Returns false only if the
    // file exists but can't be parsed (`error` says why).
    bool load(const std::filesystem::path& projectDir, std::string& error);
    bool save(const std::filesystem::path& projectDir) const;
    // Seconds per fixed step, clamped to a sane 10..1000 Hz.
    double fixedTimestep() const;
};

}  // namespace ae
