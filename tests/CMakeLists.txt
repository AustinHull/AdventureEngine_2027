# Tests, run with ctest:
#   ctest --test-dir build/debug --output-on-failure
#
# Unit tests (label "unit") need no GPU. The golden-image test (label "gpu")
# renders with Vulkan; skip it with `ctest -LE gpu`.

add_executable(ae_tests
    main.cpp
    test_fixed_timestep.cpp
    test_input.cpp
    test_layers.cpp
    test_ktx2.cpp
    test_fly_camera.cpp
    test_scene_data.cpp
    test_light_outline.cpp)
target_link_libraries(ae_tests PRIVATE Adventure::Engine doctest::doctest)
ae_set_warnings(ae_tests)

# One ctest entry per TEST_CASE, so failures are reported by name.
include(${doctest_SOURCE_DIR}/scripts/cmake/doctest.cmake)
doctest_discover_tests(ae_tests PROPERTIES LABELS unit)

# Image comparison tool (stb comes with the engine).
add_executable(ae_imgdiff imgdiff.cpp)
target_link_libraries(ae_imgdiff PRIVATE Adventure::Engine ae_stb)
ae_set_warnings(ae_imgdiff)

if(AE_BUILD_RUNTIME)
    add_test(NAME render.golden_scene
        COMMAND ${CMAKE_COMMAND}
            -DRUNTIME=$<TARGET_FILE:AdventureRuntime>
            -DIMGDIFF=$<TARGET_FILE:ae_imgdiff>
            -DGOLDEN=${CMAKE_CURRENT_SOURCE_DIR}/golden/scene.png
            -DOUT_DIR=${CMAKE_CURRENT_BINARY_DIR}
            -P ${CMAKE_CURRENT_SOURCE_DIR}/RenderGoldenTest.cmake)
    set_tests_properties(render.golden_scene PROPERTIES LABELS gpu)
endif()
