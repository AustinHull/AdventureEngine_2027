#include "adventure/core/Input.h"

#include "adventure/core/Log.h"

#include <SDL3/SDL.h>

#include <algorithm>
#include <cmath>

namespace ae {

// Our enums reuse SDL's numbers, so converting is a cast. Check a few.
static_assert(static_cast<int>(Key::A) == SDL_SCANCODE_A);
static_assert(static_cast<int>(Key::Num0) == SDL_SCANCODE_0);
static_assert(static_cast<int>(Key::Escape) == SDL_SCANCODE_ESCAPE);
static_assert(static_cast<int>(Key::F12) == SDL_SCANCODE_F12);
static_assert(static_cast<int>(Key::Up) == SDL_SCANCODE_UP);
static_assert(static_cast<int>(Key::RightAlt) == SDL_SCANCODE_RALT);
static_assert(SDL_SCANCODE_COUNT <= 512);
static_assert(static_cast<int>(MouseButton::Right) == SDL_BUTTON_RIGHT);
static_assert(static_cast<int>(MouseButton::X2) == SDL_BUTTON_X2);
static_assert(static_cast<int>(GamepadButton::South) == SDL_GAMEPAD_BUTTON_SOUTH);
static_assert(static_cast<int>(GamepadButton::DpadRight) == SDL_GAMEPAD_BUTTON_DPAD_RIGHT);
static_assert(static_cast<int>(GamepadAxis::RightTrigger) == SDL_GAMEPAD_AXIS_RIGHT_TRIGGER);

template <size_t N>
void Input::Buttons<N>::set(size_t i, bool isDown) {
    if (i >= N) {
        return;
    }
    if (isDown && !down.test(i)) {
        pressed.set(i);
    } else if (!isDown && down.test(i)) {
        released.set(i);
    }
    down.set(i, isDown);
}

Input::~Input() {
    closeGamepad();
}

void Input::beginFrame() {
    m_keys.clearEdges();
    m_mouse.clearEdges();
    m_pad.clearEdges();
    m_mouseDelta = glm::vec2(0.0f);
    m_wheel = 0.0f;
}

void Input::releaseAll() {
    for (size_t i = 0; i < kKeyCount; ++i) {
        m_keys.set(i, false);
    }
    for (size_t i = 0; i < 8; ++i) {
        m_mouse.set(i, false);
    }
}

void Input::handleEvent(const SDL_Event& event) {
    switch (event.type) {
        case SDL_EVENT_KEY_DOWN:
        case SDL_EVENT_KEY_UP:
            // Held keys repeat KEY_DOWN events; those aren't new presses.
            if (!event.key.repeat) {
                m_keys.set(static_cast<size_t>(event.key.scancode), event.type == SDL_EVENT_KEY_DOWN);
            }
            break;

        case SDL_EVENT_MOUSE_BUTTON_DOWN:
        case SDL_EVENT_MOUSE_BUTTON_UP:
            m_mouse.set(event.button.button, event.type == SDL_EVENT_MOUSE_BUTTON_DOWN);
            break;
        case SDL_EVENT_MOUSE_MOTION:
            m_mousePosition = {event.motion.x, event.motion.y};
            // In relative mouse mode the cursor is hidden and xrel/yrel are
            // raw movement, which is what camera look wants.
            m_mouseDelta += glm::vec2(event.motion.xrel, event.motion.yrel);
            break;
        case SDL_EVENT_MOUSE_WHEEL:
            m_wheel += event.wheel.y;
            break;

        case SDL_EVENT_WINDOW_FOCUS_LOST:
            releaseAll();
            break;

        case SDL_EVENT_GAMEPAD_ADDED:
            if (m_gamepad == nullptr) {
                openGamepad(event.gdevice.which);
            }
            break;
        case SDL_EVENT_GAMEPAD_REMOVED:
            if (m_gamepad != nullptr && event.gdevice.which == m_gamepadId) {
                log::info("Gamepad disconnected: {}", m_gamepadName);
                closeGamepad();
                // Switch to another pad if one is still plugged in.
                int count = 0;
                if (SDL_JoystickID* ids = SDL_GetGamepads(&count)) {
                    if (count > 0) {
                        openGamepad(ids[0]);
                    }
                    SDL_free(ids);
                }
            }
            break;
        case SDL_EVENT_GAMEPAD_BUTTON_DOWN:
        case SDL_EVENT_GAMEPAD_BUTTON_UP:
            if (event.gbutton.which == m_gamepadId) {
                m_pad.set(event.gbutton.button, event.type == SDL_EVENT_GAMEPAD_BUTTON_DOWN);
            }
            break;
        case SDL_EVENT_GAMEPAD_AXIS_MOTION:
            if (event.gaxis.which == m_gamepadId && event.gaxis.axis < static_cast<uint8_t>(GamepadAxis::Count)) {
                m_axes[event.gaxis.axis] = std::clamp(static_cast<float>(event.gaxis.value) / 32767.0f, -1.0f, 1.0f);
            }
            break;
        default:
            break;
    }
}

float Input::gamepadAxis(GamepadAxis axis) const {
    const float v = m_axes[static_cast<size_t>(axis)];
    if (axis == GamepadAxis::LeftTrigger || axis == GamepadAxis::RightTrigger) {
        return std::max(v, 0.0f);
    }
    if (std::abs(v) < deadZone) {
        return 0.0f;
    }
    // Rescale so the output still starts at 0 just past the dead zone
    // instead of jumping straight to deadZone.
    return std::copysign((std::abs(v) - deadZone) / (1.0f - deadZone), v);
}

glm::vec2 Input::gamepadStick(GamepadAxis x, GamepadAxis y) const {
    const glm::vec2 raw(m_axes[static_cast<size_t>(x)], m_axes[static_cast<size_t>(y)]);
    const float len = std::sqrt(raw.x * raw.x + raw.y * raw.y);
    if (len < deadZone) {
        return glm::vec2(0.0f);
    }
    const float scaled = std::min((len - deadZone) / (1.0f - deadZone), 1.0f);
    return raw / len * scaled;
}

void Input::openGamepad(uint32_t id) {
    m_gamepad = SDL_OpenGamepad(id);
    if (m_gamepad == nullptr) {
        log::warn("Couldn't open gamepad: {}", SDL_GetError());
        return;
    }
    m_gamepadId = id;
    const char* name = SDL_GetGamepadName(m_gamepad);
    m_gamepadName = name != nullptr ? name : "Gamepad";
    log::info("Gamepad connected: {}", m_gamepadName);
}

void Input::closeGamepad() {
    if (m_gamepad != nullptr) {
        SDL_CloseGamepad(m_gamepad);
    }
    m_gamepad = nullptr;
    m_gamepadId = 0;
    m_gamepadName.clear();
    for (size_t i = 0; i < static_cast<size_t>(GamepadButton::Count); ++i) {
        m_pad.set(i, false);
    }
    std::fill(std::begin(m_axes), std::end(m_axes), 0.0f);
}

}  // namespace ae
