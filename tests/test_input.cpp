#include <adventure/core/Input.h>

#include <SDL3/SDL_events.h>
#include <doctest/doctest.h>

using namespace ae;

namespace {

SDL_Event keyEvent(SDL_Scancode code, bool down, bool repeat = false) {
    SDL_Event e{};
    e.type = down ? SDL_EVENT_KEY_DOWN : SDL_EVENT_KEY_UP;
    e.key.scancode = code;
    e.key.down = down;
    e.key.repeat = repeat;
    return e;
}

SDL_Event mouseButton(uint8_t button, bool down) {
    SDL_Event e{};
    e.type = down ? SDL_EVENT_MOUSE_BUTTON_DOWN : SDL_EVENT_MOUSE_BUTTON_UP;
    e.button.button = button;
    e.button.down = down;
    return e;
}

SDL_Event mouseMotion(float x, float y, float dx, float dy) {
    SDL_Event e{};
    e.type = SDL_EVENT_MOUSE_MOTION;
    e.motion.x = x;
    e.motion.y = y;
    e.motion.xrel = dx;
    e.motion.yrel = dy;
    return e;
}

}  // namespace

TEST_CASE("A key press is reported for exactly one frame") {
    Input input;
    input.beginFrame();
    input.handleEvent(keyEvent(SDL_SCANCODE_W, true));
    CHECK(input.keyDown(Key::W));
    CHECK(input.keyPressed(Key::W));
    CHECK_FALSE(input.keyReleased(Key::W));

    input.beginFrame();  // next frame, still held
    CHECK(input.keyDown(Key::W));
    CHECK_FALSE(input.keyPressed(Key::W));

    input.beginFrame();
    input.handleEvent(keyEvent(SDL_SCANCODE_W, false));
    CHECK_FALSE(input.keyDown(Key::W));
    CHECK(input.keyReleased(Key::W));
}

TEST_CASE("Key repeat events are not new presses") {
    Input input;
    input.handleEvent(keyEvent(SDL_SCANCODE_SPACE, true));
    input.beginFrame();
    input.handleEvent(keyEvent(SDL_SCANCODE_SPACE, true, /*repeat=*/true));
    CHECK(input.keyDown(Key::Space));
    CHECK_FALSE(input.keyPressed(Key::Space));
}

TEST_CASE("A tap within one frame still counts as pressed and released") {
    Input input;
    input.beginFrame();
    input.handleEvent(keyEvent(SDL_SCANCODE_E, true));
    input.handleEvent(keyEvent(SDL_SCANCODE_E, false));
    CHECK_FALSE(input.keyDown(Key::E));
    CHECK(input.keyPressed(Key::E));
    CHECK(input.keyReleased(Key::E));
}

TEST_CASE("Mouse movement adds up within a frame and resets the next") {
    Input input;
    input.beginFrame();
    input.handleEvent(mouseMotion(10, 20, 3, -1));
    input.handleEvent(mouseMotion(15, 18, 5, -2));
    CHECK(input.mouseDelta().x == doctest::Approx(8.0f));
    CHECK(input.mouseDelta().y == doctest::Approx(-3.0f));
    CHECK(input.mousePosition().x == doctest::Approx(15.0f));

    input.beginFrame();
    CHECK(input.mouseDelta().x == 0.0f);
    CHECK(input.mousePosition().x == doctest::Approx(15.0f));  // position stays
}

TEST_CASE("Mouse buttons report pressed and released") {
    Input input;
    input.beginFrame();
    input.handleEvent(mouseButton(SDL_BUTTON_RIGHT, true));
    CHECK(input.mouseDown(MouseButton::Right));
    CHECK(input.mousePressed(MouseButton::Right));
    CHECK_FALSE(input.mouseDown(MouseButton::Left));
    input.beginFrame();
    input.handleEvent(mouseButton(SDL_BUTTON_RIGHT, false));
    CHECK(input.mouseReleased(MouseButton::Right));
}

TEST_CASE("Losing window focus releases held keys") {
    Input input;
    input.handleEvent(keyEvent(SDL_SCANCODE_W, true));
    input.handleEvent(mouseButton(SDL_BUTTON_LEFT, true));
    input.beginFrame();
    SDL_Event focus{};
    focus.type = SDL_EVENT_WINDOW_FOCUS_LOST;
    input.handleEvent(focus);
    CHECK_FALSE(input.keyDown(Key::W));
    CHECK(input.keyReleased(Key::W));
    CHECK_FALSE(input.mouseDown(MouseButton::Left));
}

TEST_CASE("Without a gamepad, gamepad queries are neutral") {
    Input input;
    CHECK_FALSE(input.gamepadConnected());
    CHECK_FALSE(input.gamepadDown(GamepadButton::South));
    CHECK(input.gamepadAxis(GamepadAxis::LeftX) == 0.0f);
    CHECK(input.gamepadStick(GamepadAxis::LeftX, GamepadAxis::LeftY).x == 0.0f);
}
