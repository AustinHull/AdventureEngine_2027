add_executable(AdventureRuntime src/main.cpp)
target_link_libraries(AdventureRuntime PRIVATE Adventure::Engine)
target_compile_definitions(AdventureRuntime PRIVATE
    AE_DEFAULT_PROJECT_DIR="${PROJECT_SOURCE_DIR}/samples/Sandbox")
ae_set_warnings(AdventureRuntime)
