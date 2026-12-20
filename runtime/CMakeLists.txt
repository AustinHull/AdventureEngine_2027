add_executable(AdventureRuntime
    src/main.cpp
    src/SpriteStressLayer.cpp
    # Sample games ship inside the runtime until projects and scripting
    # (milestones 6 and 8) let games live outside it.
    ${PROJECT_SOURCE_DIR}/samples/GemArena/src/GemArenaLayer.cpp)
target_include_directories(AdventureRuntime PRIVATE ${PROJECT_SOURCE_DIR}/samples/GemArena/src)
target_link_libraries(AdventureRuntime PRIVATE Adventure::Engine)
target_compile_definitions(AdventureRuntime PRIVATE
    AE_SAMPLES_DIR="${PROJECT_SOURCE_DIR}/samples")
ae_set_warnings(AdventureRuntime)
