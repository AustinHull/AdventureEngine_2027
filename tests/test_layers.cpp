#include <adventure/core/Layer.h>

#include <SDL3/SDL_events.h>
#include <doctest/doctest.h>

#include <string>
#include <vector>

namespace {

class RecordingLayer final : public ae::Layer {
public:
    RecordingLayer(std::string name, std::vector<std::string>& log, bool consumes)
        : Layer(std::move(name)), m_log(log), m_consumes(consumes) {}
    bool onEvent(const SDL_Event&) override {
        m_log.push_back(name());
        return m_consumes;
    }

private:
    std::vector<std::string>& m_log;
    bool m_consumes;
};

}  // namespace

TEST_CASE("Overlays sit above layers, whatever the push order") {
    std::vector<std::string> log;
    ae::LayerStack stack;
    stack.pushOverlay(std::make_unique<RecordingLayer>("overlay", log, false));
    stack.pushLayer(std::make_unique<RecordingLayer>("game", log, false));
    stack.pushLayer(std::make_unique<RecordingLayer>("hud", log, false));

    std::vector<std::string> bottomToTop;
    for (auto& layer : stack) {
        bottomToTop.push_back(layer->name());
    }
    CHECK(bottomToTop == std::vector<std::string>{"game", "hud", "overlay"});
}

TEST_CASE("Events go top first and stop at the layer that handles them") {
    std::vector<std::string> log;
    ae::LayerStack stack;
    stack.pushLayer(std::make_unique<RecordingLayer>("game", log, false));
    stack.pushLayer(std::make_unique<RecordingLayer>("ui", log, true));  // consumes
    stack.pushOverlay(std::make_unique<RecordingLayer>("debug", log, false));

    SDL_Event e{};
    e.type = SDL_EVENT_KEY_DOWN;
    CHECK(stack.dispatchEvent(e));
    CHECK(log == std::vector<std::string>{"debug", "ui"});  // "game" never saw it
}

TEST_CASE("An unhandled event reaches every layer") {
    std::vector<std::string> log;
    ae::LayerStack stack;
    stack.pushLayer(std::make_unique<RecordingLayer>("a", log, false));
    stack.pushLayer(std::make_unique<RecordingLayer>("b", log, false));
    SDL_Event e{};
    e.type = SDL_EVENT_KEY_DOWN;
    CHECK_FALSE(stack.dispatchEvent(e));
    CHECK(log == std::vector<std::string>{"b", "a"});
}
