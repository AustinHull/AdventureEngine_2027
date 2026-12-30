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
    test_light_outline.cpp
    test_2d.cpp
    test_editor_foundations.cpp
    test_scene.cpp
    test_assets.cpp)
target_link_libraries(ae_tests PRIVATE Adventure::Engine doctest::doctest)
# Some tests read the sample projects' assets (fonts, atlases).
target_compile_definitions(ae_tests PRIVATE AE_SAMPLES_DIR="${PROJECT_SOURCE_DIR}/samples")
ae_set_warnings(ae_tests)

# One ctest entry per TEST_CASE, so failures are reported by name.
include(${doctest_SOURCE_DIR}/scripts/cmake/doctest.cmake)
doctest_discover_tests(ae_tests PROPERTIES LABELS unit)

# Image comparison tool (stb comes with the engine).
add_executable(ae_imgdiff imgdiff.cpp)
target_link_libraries(ae_imgdiff PRIVATE Adventure::Engine ae_stb)
ae_set_warnings(ae_imgdiff)

# Golden-image tests: render a sample headless, compare with tests/golden/<name>.png.
function(ae_add_golden_test name args)
    add_test(NAME render.golden_${name}
        COMMAND ${CMAKE_COMMAND}
            -DRUNTIME=$<TARGET_FILE:AdventureRuntime>
            -DIMGDIFF=$<TARGET_FILE:ae_imgdiff>
            -DGOLDEN=${CMAKE_CURRENT_SOURCE_DIR}/golden/${name}.png
            -DOUT_DIR=${CMAKE_CURRENT_BINARY_DIR}
            -DNAME=${name}
            "-DARGS=${args}"
            -P ${CMAKE_CURRENT_SOURCE_DIR}/RenderGoldenTest.cmake)
    set_tests_properties(render.golden_${name} PROPERTIES LABELS gpu)
endfunction()

if(AE_BUILD_RUNTIME)
    ae_add_golden_test(scene "--frames|30")
    # Parenting, per-axis scale, tiling and sprites (behind, in front, tilted, see-through).
    ae_add_golden_test(components "--scene|scenes/components.scene.json|--frames|60")
    # An imported glTF model: its own texture, tinted, and with another texture.
    ae_add_golden_test(models "--scene|scenes/models.scene.json|--frames|20")
    # 4 seconds of the title screen's attract mode: tiles, sprites, sorting,
    # particles and MSDF text all in one picture.
    ae_add_golden_test(gem_arena "--game|gem-arena|--frames|240")
endif()
