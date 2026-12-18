#pragma once

// Always include VMA through this header so the configuration macros match the
// implementation compiled in ThirdPartyImpl.cpp. Vulkan functions are fetched
// at runtime (via volk) rather than linked statically.
#include <volk.h>

#define VMA_STATIC_VULKAN_FUNCTIONS 0
#define VMA_DYNAMIC_VULKAN_FUNCTIONS 1
#include <vk_mem_alloc.h>
