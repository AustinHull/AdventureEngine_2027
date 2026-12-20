// AdventureEditor: the developer kit.
//
// Usage:
//   AdventureEditor [--project <dir>] [--no-vsync] [--validation | --no-validation]

#include "EditorLayer.h"

#include <adventure/core/Log.h>
#include <adventure/core/Project.h>

#include <SDL3/SDL_main.h>

#include <string_view>

int main(int argc, char** argv) {
    ae::ApplicationDesc desc;
    desc.name = "AdventureEditor";
    std::filesystem::path project = AE_DEFAULT_PROJECT_DIR;

    for (int i = 1; i < argc; ++i) {
        const std::string_view arg = argv[i];
        if (arg == "--project" && i + 1 < argc) {
            project = argv[++i];
        } else if (arg == "--no-vsync") {
            desc.vsync = false;
        } else if (arg == "--validation") {
            desc.validation = true;
        } else if (arg == "--no-validation") {
            desc.validation = false;
        } else {
            ae::log::error("Unknown argument '{}'", arg);
            return 2;
        }
    }

    // The project decides how fast gameplay steps run, in the editor's play
    // mode too, so it behaves the same as in the runtime.
    ae::ProjectSettings settings;
    std::string error;
    if (settings.load(project, error)) {
        desc.fixedTimestep = settings.fixedTimestep();
    }

    ae::Application app(std::move(desc));
    app.pushLayer(std::make_unique<ae::editor::EditorLayer>(std::filesystem::absolute(project)));
    return app.run();
}
