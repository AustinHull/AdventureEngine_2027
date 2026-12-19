#pragma once

#include <glm/vec2.hpp>

#include <bitset>
#include <cstdint>
#include <string>

union SDL_Event;
struct SDL_Gamepad;

namespace ae {

// Keyboard keys by physical position (scancodes), so WASD stays WASD on AZERTY
// and other layouts. The values are SDL's scancodes; only common keys are
// named, but any SDL scancode can be cast to Key.
enum class Key : uint16_t {
    A = 4, B, C, D, E, F, G, H, I, J, K, L, M, N, O, P, Q, R, S, T, U, V, W, X, Y, Z,
    Num1 = 30, Num2, Num3, Num4, Num5, Num6, Num7, Num8, Num9, Num0,
    Enter = 40, Escape = 41, Backspace = 42, Tab = 43, Space = 44,
    F1 = 58, F2, F3, F4, F5, F6, F7, F8, F9, F10, F11, F12,
    Right = 79, Left = 80, Down = 81, Up = 82,
    LeftCtrl = 224, LeftShift = 225, LeftAlt = 226,
    RightCtrl = 228, RightShift = 229, RightAlt = 230,
};

// The values are SDL's button numbers.
enum class MouseButton : uint8_t { Left = 1, Middle = 2, Right = 3, X1 = 4, X2 = 5 };

// Named by position, so the same code works for Xbox (A/B/X/Y), PlayStation
// (cross/circle/square/triangle) and Nintendo pads. The values are SDL's.
enum class GamepadButton : uint8_t {
    South = 0,  // A on Xbox, cross on PlayStation
    East,       // B, circle
    West,       // X, square
    North,      // Y, triangle
    Back,
    Guide,
    Start,
    LeftStick,  // pressing the stick in
    RightStick,
    LeftShoulder,
    RightShoulder,
    DpadUp,
    DpadDown,
    DpadLeft,
    DpadRight,
    Count
};

enum class GamepadAxis : uint8_t {
    LeftX = 0,  // -1 (left) .. 1 (right)
    LeftY,      // -1 (up) .. 1 (down), as SDL reports it
    RightX,
    RightY,
    LeftTrigger,  // 0 (released) .. 1 (fully pressed)
    RightTrigger,
    Count
};

// Keyboard, mouse and gamepad state for the current frame.
//
// The Application feeds every SDL event to handleEvent() and calls
// beginFrame() once per frame before processing events, so game code can ask
// simple questions instead of handling events itself:
//
//   input.keyDown(Key::W)        held right now
//   input.keyPressed(Key::Space) went down this frame (true for one frame)
//   input.keyReleased(Key::E)    went up this frame
//
// Pressed and released are recorded as the events arrive, so a key tapped
// down and up within one frame still counts as pressed (and released) once.
//
// One gamepad is tracked: the first one connected. (Local multiplayer with
// several pads comes later.)
class Input {
public:
    Input() = default;
    ~Input();
    Input(const Input&) = delete;
    Input& operator=(const Input&) = delete;

    // Clears this frame's pressed/released flags and mouse movement.
    void beginFrame();
    void handleEvent(const SDL_Event& event);
    // Lets go of every key and button, e.g. when the window loses focus, so
    // nothing stays stuck down while another window has the keyboard.
    void releaseAll();

    bool keyDown(Key key) const { return m_keys.down.test(index(key)); }
    bool keyPressed(Key key) const { return m_keys.pressed.test(index(key)); }
    bool keyReleased(Key key) const { return m_keys.released.test(index(key)); }

    bool mouseDown(MouseButton b) const { return m_mouse.down.test(index(b)); }
    bool mousePressed(MouseButton b) const { return m_mouse.pressed.test(index(b)); }
    bool mouseReleased(MouseButton b) const { return m_mouse.released.test(index(b)); }
    glm::vec2 mousePosition() const { return m_mousePosition; }  // window pixels
    glm::vec2 mouseDelta() const { return m_mouseDelta; }        // pixels moved this frame
    float mouseWheel() const { return m_wheel; }                 // vertical scroll this frame

    bool gamepadConnected() const { return m_gamepad != nullptr; }
    const std::string& gamepadName() const { return m_gamepadName; }
    bool gamepadDown(GamepadButton b) const { return m_pad.down.test(index(b)); }
    bool gamepadPressed(GamepadButton b) const { return m_pad.pressed.test(index(b)); }
    bool gamepadReleased(GamepadButton b) const { return m_pad.released.test(index(b)); }
    // Sticks have a dead zone: small values near the center read as 0, since
    // a stick at rest rarely reports exactly 0. Triggers are 0..1.
    float gamepadAxis(GamepadAxis axis) const;
    // Both axes of a stick, with a round dead zone (better for 360° movement
    // than applying one to each axis). Length is at most 1.
    glm::vec2 gamepadStick(GamepadAxis x, GamepadAxis y) const;

    float deadZone = 0.15f;

private:
    template <size_t N>
    struct Buttons {
        std::bitset<N> down;
        std::bitset<N> pressed;
        std::bitset<N> released;
        void set(size_t i, bool isDown);
        void clearEdges() {
            pressed.reset();
            released.reset();
        }
    };

    static constexpr size_t kKeyCount = 512;  // SDL_SCANCODE_COUNT
    template <typename E>
    static size_t index(E e) {
        return static_cast<size_t>(e);
    }

    void openGamepad(uint32_t id);
    void closeGamepad();

    Buttons<kKeyCount> m_keys;
    Buttons<8> m_mouse;
    Buttons<static_cast<size_t>(GamepadButton::Count)> m_pad;
    glm::vec2 m_mousePosition{0.0f};
    glm::vec2 m_mouseDelta{0.0f};
    float m_wheel = 0.0f;

    SDL_Gamepad* m_gamepad = nullptr;
    uint32_t m_gamepadId = 0;
    std::string m_gamepadName;
    float m_axes[static_cast<size_t>(GamepadAxis::Count)]{};
};

}  // namespace ae
