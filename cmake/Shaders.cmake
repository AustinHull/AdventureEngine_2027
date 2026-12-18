# ae_add_shaders(<target> <glsl files...>)
#
# Compiles GLSL shaders to SPIR-V at build time. Each "foo.vert" becomes
# bin/shaders/foo.vert.spv, which the engine loads at runtime. Shaders are
# rebuilt whenever their source changes.
function(ae_add_shaders target)
    set(spv_outputs)
    set(out_dir ${AE_BIN_DIR}/shaders)

    foreach(src IN LISTS ARGN)
        get_filename_component(src_abs ${src} ABSOLUTE)
        get_filename_component(name ${src} NAME)
        set(spv ${out_dir}/${name}.spv)

        if(AE_GLSLC)
            set(cmd ${AE_GLSLC} --target-env=vulkan1.3 -g -o ${spv} ${src_abs})
            set(deps ${src_abs})
        elseif(AE_GLSLANG)
            set(cmd ${AE_GLSLANG} -V --target-env vulkan1.3 -g -o ${spv} ${src_abs})
            set(deps ${src_abs})
        else()
            set(cmd $<TARGET_FILE:${AE_GLSLANG_TARGET}> -V --target-env vulkan1.3 -g -o ${spv} ${src_abs})
            set(deps ${src_abs} ${AE_GLSLANG_TARGET})
        endif()

        add_custom_command(
            OUTPUT  ${spv}
            COMMAND ${CMAKE_COMMAND} -E make_directory ${out_dir}
            COMMAND ${cmd}
            DEPENDS ${deps}
            COMMENT "Compiling shader ${name}"
            VERBATIM)
        list(APPEND spv_outputs ${spv})
    endforeach()

    add_custom_target(${target} ALL DEPENDS ${spv_outputs} SOURCES ${ARGN})
endfunction()
