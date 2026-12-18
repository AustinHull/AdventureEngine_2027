add_executable(AdventureRuntime src/main.cpp)
target_link_libraries(AdventureRuntime PRIVATE Adventure::Engine)
ae_set_warnings(AdventureRuntime)
