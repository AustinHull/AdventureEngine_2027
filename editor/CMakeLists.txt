add_executable(AdventureEditor
    src/main.cpp
    src/EditorLayer.cpp
    src/EditorViewport.cpp
    src/Preferences.cpp
    src/ImGuiLayer.cpp
    src/ContentBrowser.cpp
    src/EditorAssets.cpp
    src/Thumbnails.cpp
    src/AudioPreview.cpp
    src/ShaderRebuilder.cpp)

target_link_libraries(AdventureEditor PRIVATE Adventure::Engine ae_imgui)

target_compile_definitions(AdventureEditor PRIVATE
    # Default project opened when no --project argument is given.
    AE_DEFAULT_PROJECT_DIR="${PROJECT_SOURCE_DIR}/samples/Sandbox"
    # Used by shader hot-reload to rerun the ae_shaders build target.
    AE_SHADER_SOURCE_DIR="${PROJECT_SOURCE_DIR}/shaders"
    AE_CMAKE_COMMAND="${CMAKE_COMMAND}"
    AE_BINARY_DIR="${CMAKE_BINARY_DIR}"
    AE_BUILD_CONFIG="$<CONFIG>")

ae_set_warnings(AdventureEditor)
