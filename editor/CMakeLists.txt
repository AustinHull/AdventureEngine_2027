add_executable(AdventureEditor
    src/main.cpp
    src/EditorApp.cpp
    src/ImGuiLayer.cpp
    src/ContentBrowser.cpp)

target_link_libraries(AdventureEditor PRIVATE Adventure::Engine ae_imgui)

# Default project opened when no --project argument is given.
target_compile_definitions(AdventureEditor PRIVATE
    AE_DEFAULT_PROJECT_DIR="${PROJECT_SOURCE_DIR}/samples/Sandbox")

ae_set_warnings(AdventureEditor)
