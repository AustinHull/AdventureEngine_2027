#pragma once

#include <volk.h>

#include <string>
#include <vector>

struct SDL_Window;

namespace ae {

struct WindowDesc {
    std::string title = "AdventureEngine";
    int width = 1600;
    int height = 900;
    bool resizable = true;
};

// Thin wrapper around an SDL3 window created for Vulkan rendering.
// (In OpenGL you'd create a GL context here. In Vulkan the window only
// provides a VkSurfaceKHR; everything else is explicit.)
class Window {
public:
    explicit Window(const WindowDesc& desc);
    ~Window();

    Window(const Window&) = delete;
    Window& operator=(const Window&) = delete;

    bool valid() const { return m_window != nullptr; }
    SDL_Window* handle() const { return m_window; }

    // Size in pixels (differs from window size on high-DPI displays).
    VkExtent2D framebufferExtent() const;
    bool minimized() const;
    void setTitle(const std::string& title);

    VkSurfaceKHR createSurface(VkInstance instance) const;

    // Instance extensions the platform needs to present to this window
    // (VK_KHR_surface + VK_KHR_win32_surface / xlib / wayland ...).
    static std::vector<const char*> requiredInstanceExtensions();

private:
    SDL_Window* m_window = nullptr;
};

}  // namespace ae
