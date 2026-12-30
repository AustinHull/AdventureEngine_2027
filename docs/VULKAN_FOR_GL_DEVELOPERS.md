# Vulkan for OpenGL / WebGL developers

You already know the graphics pipeline: vertex and fragment shaders, buffers, textures, framebuffers, blending, depth testing. None of that changes. What changes is **who is responsible for what**. OpenGL is a state machine where the driver guesses your intent. In Vulkan, you state your intent explicitly and the driver does exactly that, nothing more.

## Concept map

| OpenGL / WebGL | Vulkan | Where it lives here |
|---|---|---|
| Context (`wglCreateContext`, canvas `getContext`) | `VkInstance` + `VkPhysicalDevice` + `VkDevice` + `VkQueue` | `render/VulkanContext` |
| Default framebuffer, `SwapBuffers` | `VkSwapchainKHR`: acquire, render, present | `render/Swapchain`, `core/Application` |
| `glGetError` | Every call returns `VkResult`; **validation layers** check usage | `AE_VK_CHECK`, debug callback |
| Global state (`glEnable`, `glBlendFunc`, `glUseProgram`) | One immutable `VkPipeline` per state combination | `render/PipelineBuilder`, `MeshPass::buildPipeline` |
| `glDraw*` executes "now" | Commands are **recorded** into a `VkCommandBuffer`, then **submitted** | `FrameManager`, `Application::renderFrame` |
| Implicit sync, driver tracks hazards | **You** add barriers, semaphores and fences | `vk::transitionImage`, frame fences |
| FBO + color attachment | `VkImage` + `VkImageView`, used with `vkCmdBeginRendering` | `render/RenderTarget` |
| `glBufferData` / `glTexImage2D` allocate for you | Allocate memory and bind it; VMA does this for us | `render/Buffer`, `render/Texture` |
| `glGenerateMipmap` | No equivalent: blit each mip level from the one above | `Texture::createFromPixels` |
| VAO + `glVertexAttribPointer` | Vertex binding + attribute descriptions, baked into the pipeline | `MeshPass::buildPipeline` |
| `glUniform*` (small values) | Push constants | `PushConstants` in `render/MeshPass.cpp` |
| UBO / texture bindings | Descriptor sets; textures are **bindless** (one big array, indexed per draw) | `render/Descriptors`, `render/BindlessTextures` |
| Compressed textures (`glCompressedTexImage2D`) | Upload BCn data as is; KTX2 is the standard container | `render/Ktx2`, `tools/png_to_ktx2.py` |
| GLSL compiled by the driver at runtime | GLSL compiled **offline** to SPIR-V | `shaders/`, `cmake/Shaders.cmake` |
| Clip space Y up, depth -1..1 | Clip space **Y down**, depth **0..1** | `GLM_FORCE_DEPTH_ZERO_TO_ONE`, `FlyCamera::projection` |

## The three things that will bite you

### 1. Synchronization

The GPU runs asynchronously and in parallel. If pass B reads an image that pass A wrote, you must insert a **barrier** between them, and you must also change the image's **layout** (its internal format for a given use). This codebase starts with a deliberately conservative `transitionImage()` (waits on all commands) so you can focus on correctness first. Turn on *synchronization validation* in vkconfig early.

- **Fence**: GPU signals, CPU waits. "Has frame N finished?"
- **Semaphore**: GPU signals, GPU waits. "Don't render until the swapchain image is available."
- **Barrier**: ordering plus memory visibility *inside* a command buffer or queue.

### 2. Object lifetimes

Nothing is reference-counted. Destroying a buffer the GPU is still using is undefined behaviour, often a silent crash. The engine waits on each frame slot's fence before reusing per-frame resources, and anything else that frames in flight might use goes on a **deletion queue** that runs after those frames finish (see `render/DeletionQueue.h` and `EditorLayer::resizeViewportIfNeeded`).

### 3. Verbosity hides the signal

Most Vulkan code is filling in structs. Learn to scan for the few fields that matter (formats, usage flags, layouts, stage masks). vk-bootstrap and VMA handle the boilerplate so you can focus on rendering.

## Suggested reading order (alongside this codebase)

1. [vkguide.dev](https://vkguide.dev): modern Vulkan, structured like an engine. This codebase follows its conventions closely.
2. [docs.vulkan.org tutorial](https://docs.vulkan.org/tutorial/latest/00_Introduction.html): the fundamentals, in depth.
3. ["Understanding Vulkan Synchronization"](https://www.khronos.org/blog/understanding-vulkan-synchronization) on the Khronos blog.
4. [Sascha Willems' samples](https://github.com/SaschaWillems/Vulkan): reference code for nearly every feature.
5. The [Vulkan spec](https://docs.vulkan.org/spec/latest/index.html), once you know what you're looking for.

## Exercises using this codebase

1. With the editor running, edit `shaders/mesh.frag` (try `outColor = vec4(N * 0.5 + 0.5, 1.0);` to see normals) and save. It recompiles and reloads in about a second; GLSL errors show in the Console.
2. Run `AdventureRuntime` under RenderDoc and find the blit from the scene target to the swapchain.
3. Remove the `transitionImage` call before the blit in `runtime/src/main.cpp` and read what the validation layers say.
4. Add a `makeSphere()` generator to `render/Mesh.cpp` and a `Sphere` to `MeshShape`, then add one to a scene in the editor.
5. Switch `cullBackFaces()` to `VK_FRONT_FACE_CLOCKWISE` in `MeshPass` and work out why the crates turn inside out.
6. Convert `grid.png` with `tools/png_to_ktx2.py --format bc1`, apply it to the ground in the editor, and compare the Stats panel and the look up close.
