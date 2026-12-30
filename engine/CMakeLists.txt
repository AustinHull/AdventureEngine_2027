add_library(AdventureEngine STATIC
    src/core/Application.cpp
    src/core/FileWatcher.cpp
    src/core/Input.cpp
    src/core/Layer.cpp
    src/core/IniFile.cpp
    src/core/Project.cpp
    src/core/UndoStack.cpp
    src/core/Log.cpp
    src/core/Paths.cpp
    src/platform/Window.cpp
    src/render/VulkanContext.cpp
    src/render/Swapchain.cpp
    src/render/FrameManager.cpp
    src/render/RenderTarget.cpp
    src/render/VkUtils.cpp
    src/render/Buffer.cpp
    src/render/Texture.cpp
    src/render/Ktx2.cpp
    src/render/Mesh.cpp
    src/render/Descriptors.cpp
    src/render/PipelineBuilder.cpp
    src/render/Light.cpp
    src/render/MeshPass.cpp
    src/render/SpriteBatch.cpp
    src/render/TextureAtlas.cpp
    src/render/Font.cpp
    src/render/Renderer2D.cpp
    src/render/PickingPass.cpp
    src/render/BindlessTextures.cpp
    src/scene/FlyCamera.cpp
    src/assets/AssetDatabase.cpp
    src/assets/AudioClip.cpp
    src/assets/Model.cpp
    src/assets/ModelImport.cpp
    src/assets/TextureImport.cpp
    src/assets/Thumbnail.cpp
    src/scene/Components.cpp
    src/scene/Scene.cpp
    src/scene/ComponentRegistry.cpp
    src/scene/SceneSerializer.cpp
    src/scene/SceneRenderer.cpp
    src/scene/Camera2D.cpp
    src/scene/Tilemap.cpp
    src/render/Screenshot.cpp
    src/render/ThirdPartyImpl.cpp)
add_library(Adventure::Engine ALIAS AdventureEngine)

target_include_directories(AdventureEngine PUBLIC include)

target_link_libraries(AdventureEngine
    PUBLIC
        Vulkan::Headers
        volk::volk
        GPUOpen::VulkanMemoryAllocator
        SDL3::SDL3-static
        glm::glm
        EnTT::EnTT
    PRIVATE
        vk-bootstrap::vk-bootstrap
        nlohmann_json::nlohmann_json
        ae_basisu
        ae_import_libs
        ae_stb)

target_compile_definitions(AdventureEngine PUBLIC
    VK_NO_PROTOTYPES                 # all Vulkan calls go through volk
    GLM_FORCE_DEPTH_ZERO_TO_ONE      # Vulkan clip space depth is [0, 1], not [-1, 1]
    GLM_FORCE_RADIANS
    $<$<CONFIG:Debug>:AE_DEBUG>)

if(AE_PROFILING)
    # TracyClient defines TRACY_ENABLE for everything that links the engine,
    # which turns on the AE_PROFILE_* macros in core/Profile.h.
    target_link_libraries(AdventureEngine PUBLIC Tracy::TracyClient)
endif()

add_dependencies(AdventureEngine ae_shaders)
ae_set_warnings(AdventureEngine)

# EnTT and nlohmann/json make more template code than MSVC's default object
# format can hold. PUBLIC: anything using a Scene includes EnTT too.
if(MSVC)
    target_compile_options(AdventureEngine PUBLIC /bigobj)
endif()
