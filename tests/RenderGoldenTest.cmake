# Renders the demo scene headless and compares it with the golden image.
# Run by ctest (see tests/CMakeLists.txt); the variables come from there:
#   RUNTIME  AdventureRuntime    IMGDIFF  ae_imgdiff
#   GOLDEN   reference image     OUT_DIR  where the render and diff go
#
# The golden image was rendered with lavapipe (Mesa's CPU Vulkan driver),
# which is what CI uses. Other GPUs render it very slightly differently (an
# NVIDIA GTX 1650 differs in 32 of 921,600 pixels), well inside ae_imgdiff's
# tolerance, so the test runs on whatever GPU the machine has.
#
# To update the golden image after an intended visual change:
#   VK_LOADER_DRIVERS_SELECT='*lvp*' build/debug/bin/AdventureRuntime --headless \
#       --frames 30 --screenshot tests/golden/scene.png
# and check the new image before committing it.

set(actual "${OUT_DIR}/render_scene.png")
set(diff "${OUT_DIR}/render_scene_diff.png")
file(REMOVE "${actual}" "${diff}")

execute_process(
    COMMAND "${RUNTIME}" --headless --frames 30 --screenshot "${actual}"
    OUTPUT_VARIABLE out ERROR_VARIABLE out
    RESULT_VARIABLE result)
message("${out}")

if(NOT result EQUAL 0 OR NOT EXISTS "${actual}")
    message(FATAL_ERROR "The runtime failed (exit code ${result})")
endif()
if(out MATCHES "\\[error\\]")
    message(FATAL_ERROR "The runtime logged errors (validation layers?); see the output above")
endif()

execute_process(
    COMMAND "${IMGDIFF}" "${actual}" "${GOLDEN}" --diff "${diff}"
    OUTPUT_VARIABLE diffOut ERROR_VARIABLE diffOut
    RESULT_VARIABLE diffResult)
message("${diffOut}")
if(NOT diffResult EQUAL 0)
    message(FATAL_ERROR "The render doesn't match ${GOLDEN}.\n"
                        "Render: ${actual}\nDifferences (red): ${diff}")
endif()
