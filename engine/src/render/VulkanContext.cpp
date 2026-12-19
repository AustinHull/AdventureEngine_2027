#include "adventure/render/VulkanContext.h"

#include "adventure/core/Log.h"
#include "adventure/platform/Window.h"
#include "adventure/render/VkUtils.h"

#include <VkBootstrap.h>

namespace ae {
namespace {

// Routes validation-layer messages into the engine log. When something goes
// wrong in Vulkan, this callback is usually the first and best place to look.
VKAPI_ATTR VkBool32 VKAPI_CALL debugCallback(VkDebugUtilsMessageSeverityFlagBitsEXT severity,
                                             VkDebugUtilsMessageTypeFlagsEXT /*types*/,
                                             const VkDebugUtilsMessengerCallbackDataEXT* data,
                                             void* /*userData*/) {
    if (severity & VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT) {
        log::error("[vulkan] {}", data->pMessage);
    } else if (severity & VK_DEBUG_UTILS_MESSAGE_SEVERITY_WARNING_BIT_EXT) {
        log::warn("[vulkan] {}", data->pMessage);
    } else {
        log::trace("[vulkan] {}", data->pMessage);
    }
    return VK_FALSE;  // never abort the call that triggered the message
}

}  // namespace

VulkanContext::~VulkanContext() {
    shutdown();
}

bool VulkanContext::init(const VulkanContextDesc& desc) {
    // 1. Load the Vulkan loader (vulkan-1.dll / libvulkan.so.1) at runtime.
    if (volkInitialize() != VK_SUCCESS) {
        log::error("No Vulkan loader found. Install a Vulkan-capable GPU driver.");
        return false;
    }

    // 2. Instance: the connection between the app and the Vulkan loader.
    //    We mark it "headless" for vk-bootstrap and pass SDL's surface
    //    extensions ourselves, so the same code path works on every platform.
    vkb::InstanceBuilder instanceBuilder(vkGetInstanceProcAddr);
    instanceBuilder.set_app_name(desc.appName.c_str())
        .set_engine_name("AdventureEngine")
        .require_api_version(1, 3, 0)
        .set_headless(true);

    if (desc.window != nullptr) {
        instanceBuilder.enable_extensions(Window::requiredInstanceExtensions());
    }
    bool validationAvailable = false;
    if (desc.enableValidation) {
        auto system = vkb::SystemInfo::get_system_info(vkGetInstanceProcAddr);
        validationAvailable = system && system.value().validation_layers_available;
        instanceBuilder.request_validation_layers(true).set_debug_callback(debugCallback);
    }

    auto instanceResult = instanceBuilder.build();
    if (!instanceResult) {
        log::error("Failed to create Vulkan instance: {}", instanceResult.error().message());
        return false;
    }
    vkb::Instance vkbInstance = instanceResult.value();
    instance = vkbInstance.instance;
    debugMessenger = vkbInstance.debug_messenger;
    volkLoadInstance(instance);

    if (desc.enableValidation) {
        if (validationAvailable) {
            log::info("Validation layers enabled");
        } else {
            log::warn("Validation requested but VK_LAYER_KHRONOS_validation is not installed. "
                      "See docs/BUILDING.md to install it.");
        }
    }

    // 3. Surface: the window's drawable area, as Vulkan sees it.
    if (desc.window != nullptr) {
        surface = desc.window->createSurface(instance);
        if (surface == VK_NULL_HANDLE) {
            return false;
        }
    }

    // 4. Physical device: pick a GPU that supports everything we need.
    VkPhysicalDeviceVulkan13Features features13{.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES};
    features13.dynamicRendering = VK_TRUE;
    features13.synchronization2 = VK_TRUE;

    VkPhysicalDeviceVulkan12Features features12{.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES};
    features12.bufferDeviceAddress = VK_TRUE;
    features12.descriptorIndexing = VK_TRUE;
    // Bindless textures (render/BindlessTextures): one big, partially filled
    // texture array that can be updated while it's bound.
    features12.runtimeDescriptorArray = VK_TRUE;
    features12.descriptorBindingPartiallyBound = VK_TRUE;
    features12.descriptorBindingSampledImageUpdateAfterBind = VK_TRUE;
    features12.shaderSampledImageArrayNonUniformIndexing = VK_TRUE;

    VkPhysicalDeviceFeatures features{};
    features.samplerAnisotropy = VK_TRUE;  // sharper textures at glancing angles

    vkb::PhysicalDeviceSelector selector(vkbInstance);
    selector.set_minimum_version(1, 3)
        .set_required_features(features)
        .set_required_features_13(features13)
        .set_required_features_12(features12)
        .prefer_gpu_device_type(vkb::PreferredDeviceType::discrete);
    if (surface != VK_NULL_HANDLE) {
        selector.set_surface(surface).require_present(true);
    }

    auto physicalResult = selector.select();
    if (!physicalResult) {
        log::error("No suitable GPU (needs Vulkan 1.3): {}", physicalResult.error().message());
        return false;
    }
    vkb::PhysicalDevice vkbPhysical = physicalResult.value();
    physicalDevice = vkbPhysical.physical_device;
    deviceName = vkbPhysical.name;
    properties = vkbPhysical.properties;

    // Optional: block-compressed textures (KTX2 files with BC1/BC3/BC7 data).
    VkPhysicalDeviceFeatures optional{};
    optional.textureCompressionBC = VK_TRUE;
    supportsBC = vkbPhysical.enable_features_if_present(optional);

    // 5. Logical device + queue. One graphics queue (which can also present
    //    and transfer) is enough for now; async compute/transfer queues come later.
    auto deviceResult = vkb::DeviceBuilder(vkbPhysical).build();
    if (!deviceResult) {
        log::error("Failed to create Vulkan device: {}", deviceResult.error().message());
        return false;
    }
    vkb::Device vkbDevice = deviceResult.value();
    device = vkbDevice.device;
    volkLoadDevice(device);

    graphicsQueue = vkbDevice.get_queue(vkb::QueueType::graphics).value();
    graphicsQueueFamily = vkbDevice.get_queue_index(vkb::QueueType::graphics).value();

    // 6. Memory allocator. Unlike glBufferData, Vulkan makes you allocate and
    //    bind memory yourself; VMA does the sub-allocation for us.
    VmaVulkanFunctions vmaFunctions{};
    vmaFunctions.vkGetInstanceProcAddr = vkGetInstanceProcAddr;
    vmaFunctions.vkGetDeviceProcAddr = vkGetDeviceProcAddr;

    VmaAllocatorCreateInfo allocatorInfo{};
    allocatorInfo.flags = VMA_ALLOCATOR_CREATE_BUFFER_DEVICE_ADDRESS_BIT;
    allocatorInfo.vulkanApiVersion = VK_API_VERSION_1_3;
    allocatorInfo.physicalDevice = physicalDevice;
    allocatorInfo.device = device;
    allocatorInfo.instance = instance;
    allocatorInfo.pVulkanFunctions = &vmaFunctions;
    AE_VK_CHECK(vmaCreateAllocator(&allocatorInfo, &allocator));

    // 7. Resources for immediateSubmit().
    VkCommandPoolCreateInfo poolInfo{
        .sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO,
        .flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT,
        .queueFamilyIndex = graphicsQueueFamily,
    };
    AE_VK_CHECK(vkCreateCommandPool(device, &poolInfo, nullptr, &m_immediatePool));

    VkCommandBufferAllocateInfo cmdInfo{
        .sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO,
        .commandPool = m_immediatePool,
        .level = VK_COMMAND_BUFFER_LEVEL_PRIMARY,
        .commandBufferCount = 1,
    };
    AE_VK_CHECK(vkAllocateCommandBuffers(device, &cmdInfo, &m_immediateCmd));

    VkFenceCreateInfo fenceInfo{.sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};
    AE_VK_CHECK(vkCreateFence(device, &fenceInfo, nullptr, &m_immediateFence));

    log::info("Vulkan ready: {} ({})", deviceName, headless() ? "headless" : "windowed");
    return true;
}

void VulkanContext::immediateSubmit(const std::function<void(VkCommandBuffer)>& record) {
    AE_VK_CHECK(vkResetFences(device, 1, &m_immediateFence));
    AE_VK_CHECK(vkResetCommandBuffer(m_immediateCmd, 0));

    VkCommandBufferBeginInfo begin{
        .sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO,
        .flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT,
    };
    AE_VK_CHECK(vkBeginCommandBuffer(m_immediateCmd, &begin));
    record(m_immediateCmd);
    AE_VK_CHECK(vkEndCommandBuffer(m_immediateCmd));

    VkCommandBufferSubmitInfo cmdSubmit{
        .sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_SUBMIT_INFO,
        .commandBuffer = m_immediateCmd,
    };
    VkSubmitInfo2 submit{
        .sType = VK_STRUCTURE_TYPE_SUBMIT_INFO_2,
        .commandBufferInfoCount = 1,
        .pCommandBufferInfos = &cmdSubmit,
    };
    AE_VK_CHECK(vkQueueSubmit2(graphicsQueue, 1, &submit, m_immediateFence));
    AE_VK_CHECK(vkWaitForFences(device, 1, &m_immediateFence, VK_TRUE, UINT64_MAX));
}

void VulkanContext::shutdown() {
    if (device != VK_NULL_HANDLE) {
        vkDeviceWaitIdle(device);
        vkDestroyFence(device, m_immediateFence, nullptr);
        vkDestroyCommandPool(device, m_immediatePool, nullptr);
        if (allocator != VK_NULL_HANDLE) {
            vmaDestroyAllocator(allocator);
        }
        vkDestroyDevice(device, nullptr);
    }
    if (instance != VK_NULL_HANDLE) {
        if (surface != VK_NULL_HANDLE) {
            vkDestroySurfaceKHR(instance, surface, nullptr);
        }
        if (debugMessenger != VK_NULL_HANDLE) {
            vkb::destroy_debug_utils_messenger(instance, debugMessenger);
        }
        vkDestroyInstance(instance, nullptr);
    }
    instance = VK_NULL_HANDLE;
    debugMessenger = VK_NULL_HANDLE;
    surface = VK_NULL_HANDLE;
    physicalDevice = VK_NULL_HANDLE;
    device = VK_NULL_HANDLE;
    graphicsQueue = VK_NULL_HANDLE;
    allocator = VK_NULL_HANDLE;
    m_immediatePool = VK_NULL_HANDLE;
    m_immediateCmd = VK_NULL_HANDLE;
    m_immediateFence = VK_NULL_HANDLE;
}

}  // namespace ae
