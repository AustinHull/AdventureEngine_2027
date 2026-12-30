#pragma once

#include <memory>
#include <string>
#include <vector>

union SDL_Event;

namespace ae {

class Application;
struct FrameContext;

// A slice of a program: the game, the editor UI, a debug overlay. Programs are
// built by pushing layers onto the Application instead of subclassing it.
//
// Each frame the Application calls, in this order:
//
//   1. onEvent         for each SDL event, top layer first; return true to
//                      stop lower layers from seeing it (e.g. a UI overlay
//                      eating clicks meant for its buttons). Handling a quit
//                      or window-close event keeps the program open.
//   2. onFixedUpdate   0..N times, bottom layer first, with a fixed dt
//                      (gameplay, physics: anything that must not depend on FPS)
//   3. onUpdate        once, bottom first (camera, UI, per-frame work)
//   4. onRender        once, bottom first, recording into the frame's
//                      command buffer
//
// "Top" is the last overlay pushed; overlays always sit above normal layers.
class Layer {
public:
    explicit Layer(std::string name) : m_name(std::move(name)) {}
    virtual ~Layer() = default;
    Layer(const Layer&) = delete;
    Layer& operator=(const Layer&) = delete;

    // Called once the GPU is ready (or right away if pushed while running).
    // Return false to stop the program.
    virtual bool onAttach() { return true; }
    // Called at shutdown, top layer first, with the GPU idle.
    virtual void onDetach() {}

    virtual bool onEvent(const SDL_Event& /*event*/) { return false; }
    virtual void onFixedUpdate(float /*dt*/) {}
    virtual void onUpdate(const FrameContext& /*frame*/) {}
    virtual void onRender(FrameContext& /*frame*/) {}
    virtual void onSwapchainRecreated() {}

    const std::string& name() const { return m_name; }

protected:
    // The Application this layer is pushed onto: the window, Vulkan, input.
    Application& app() { return *m_app; }
    const Application& app() const { return *m_app; }

private:
    friend class LayerStack;
    std::string m_name;
    Application* m_app = nullptr;
};

// Owns layers in order: normal layers at the bottom, overlays on top.
class LayerStack {
public:
    explicit LayerStack(Application* app = nullptr) : m_app(app) {}

    Layer& pushLayer(std::unique_ptr<Layer> layer);
    Layer& pushOverlay(std::unique_ptr<Layer> layer);
    // Destroys every layer, top first. (Call onDetach() yourself before.)
    void clear();

    // Bottom to top.
    auto begin() { return m_layers.begin(); }
    auto end() { return m_layers.end(); }
    // Top to bottom.
    auto rbegin() { return m_layers.rbegin(); }
    auto rend() { return m_layers.rend(); }
    size_t size() const { return m_layers.size(); }

    // Offers the event to each layer from the top; stops at the first that
    // handles it. Returns true if one did.
    bool dispatchEvent(const SDL_Event& event);

private:
    Application* m_app;
    std::vector<std::unique_ptr<Layer>> m_layers;
    size_t m_overlayStart = 0;  // index of the first overlay
};

}  // namespace ae
