# ae_set_warnings(<target>) applies a sensible warning set to our own code only
# (never to third-party dependencies).
function(ae_set_warnings target)
    if(MSVC)
        target_compile_options(${target} PRIVATE /W4 /permissive- /utf-8)
        if(AE_WARNINGS_AS_ERRORS)
            target_compile_options(${target} PRIVATE /WX)
        endif()
    else()
        target_compile_options(${target} PRIVATE
            -Wall -Wextra -Wpedantic -Wshadow -Wnon-virtual-dtor
            -Wcast-align -Woverloaded-virtual -Wnull-dereference
            # Vulkan create-info structs are designated-initialized; omitted fields
            # are zero, which is intended.
            -Wno-missing-field-initializers)
        if(AE_WARNINGS_AS_ERRORS)
            target_compile_options(${target} PRIVATE -Werror)
        endif()
    endif()
endfunction()
