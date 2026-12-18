#include "adventure/platform/Window.h"

#include "adventure/core/Log.h"

#include <SDL3/SDL.h>
#include <SDL3/SDL_vulkan.h>

namespace ae {

Window::Window(const WindowDesc& desc) {
    SDL_WindowFlags flags = SDL_WINDOW_VULKAN | SDL_WINDOW_HIGH_PIXEL_DENSITY;
    if (desc.resizable) {
        flags |= SDL_WINDOW_RESIZABLE;
    }
    m_window = SDL_CreateWindow(desc.title.c_str(), desc.width, desc.height, flags);
    if (m_window == nullptr) {
        log::error("SDL_CreateWindow failed: {}", SDL_GetError());
    }
}

Window::~Window() {
    if (m_window != nullptr) {
        SDL_DestroyWindow(m_window);
    }
}

VkExtent2D Window::framebufferExtent() const {
    int w = 0;
    int h = 0;
    SDL_GetWindowSizeInPixels(m_window, &w, &h);
    return {static_cast<uint32_t>(w), static_cast<uint32_t>(h)};
}

bool Window::minimized() const {
    return (SDL_GetWindowFlags(m_window) & SDL_WINDOW_MINIMIZED) != 0;
}

void Window::setTitle(const std::string& title) {
    SDL_SetWindowTitle(m_window, title.c_str());
}

VkSurfaceKHR Window::createSurface(VkInstance instance) const {
    VkSurfaceKHR surface = VK_NULL_HANDLE;
    if (!SDL_Vulkan_CreateSurface(m_window, instance, nullptr, &surface)) {
        log::error("SDL_Vulkan_CreateSurface failed: {}", SDL_GetError());
    }
    return surface;
}

std::vector<const char*> Window::requiredInstanceExtensions() {
    Uint32 count = 0;
    const char* const* names = SDL_Vulkan_GetInstanceExtensions(&count);
    if (names == nullptr) {
        log::error("SDL_Vulkan_GetInstanceExtensions failed: {}", SDL_GetError());
        return {};
    }
    return {names, names + count};
}

}  // namespace ae
