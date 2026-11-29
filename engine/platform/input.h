#pragma once

#include <array>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

union SDL_Event;

namespace engine {

// Key codes are USB HID usage IDs, which are the same values SDL uses for scancodes, so
// no translation table is needed (input.cpp static_asserts this). Keys are physical
// positions: Key::W is the key in the "W" spot whatever the keyboard layout.
enum class Key : std::uint16_t {
    A = 4, B, C, D, E, F, G, H, I, J, K, L, M, N, O, P, Q, R, S, T, U, V, W, X, Y, Z,
    Num1 = 30, Num2, Num3, Num4, Num5, Num6, Num7, Num8, Num9, Num0,
    Return = 40, Escape = 41, Backspace = 42, Tab = 43, Space = 44, CapsLock = 57,
    F1 = 58, F2, F3, F4, F5, F6, F7, F8, F9, F10, F11, F12,
    Right = 79, Left = 80, Down = 81, Up = 82,
    LCtrl = 224, LShift = 225, LAlt = 226, RCtrl = 228, RShift = 229, RAlt = 230,
};

// X1 and X2 are the side buttons (back and forward).
enum class MouseButton : std::uint8_t { Left = 1, Middle = 2, Right = 3, X1 = 4, X2 = 5 };

// Keyboard and mouse state.
//
// down() reports the current state. pressed(), released(), the mouse deltas and the
// wheel are tick-scoped: they report what happened since the previous simulation tick.
// engine::run calls endTick() after every tick. A press therefore reaches exactly one
// tick, even when a frame runs zero ticks (fast monitor) or several (slow frame).
class Input {
public:
    void handleEvent(const SDL_Event& event);
    void endTick();

    bool down(Key key) const;
    bool pressed(Key key) const;
    bool released(Key key) const;

    bool mouseDown(MouseButton button) const;
    bool mousePressed(MouseButton button) const;
    bool mouseReleased(MouseButton button) const;
    // Either Shift / Ctrl key held.
    bool shiftDown() const { return down(Key::LShift) || down(Key::RShift); }
    bool ctrlDown() const { return down(Key::LCtrl) || down(Key::RCtrl); }
    // Cursor position in window points (multiply by Window::pixelDensity() for pixels).
    float mouseX() const { return mouseX_; }
    float mouseY() const { return mouseY_; }
    float mouseDeltaX() const { return mouseDx_; }
    float mouseDeltaY() const { return mouseDy_; }
    float wheel() const { return wheel_; }
    // Moves the remembered cursor position, e.g. right after Window::warpMouse, so the
    // new position counts before the next motion event arrives.
    void setMousePosition(float x, float y) {
        mouseX_ = x;
        mouseY_ = y;
    }

    bool quitRequested() const { return quit_; }

    // The first key / mouse button pressed since the last tick, if any (key capture for
    // rebinding controls).
    std::optional<Key> firstPressedKey() const;
    std::optional<MouseButton> firstPressedButton() const;
    // Text typed since the last tick (UTF-8), while the window takes text input
    // (Window::startTextInput).
    const std::string& text() const { return text_; }
    // True for the tick in which the window lost the keyboard focus.
    bool focusLost() const { return focusLost_; }
    // Feeds a key or button change as if its event had arrived (scripted input, tests).
    void setKey(Key key, bool down);
    void setButton(MouseButton button, bool down);
    void addText(std::string_view text) { text_ += text; }

private:
    static constexpr int kKeyCount = 512;
    static constexpr int kButtonCount = 8;

    std::array<std::uint8_t, kKeyCount> keys_{};
    std::array<std::uint8_t, kButtonCount> buttons_{};
    float mouseX_ = 0.0f;
    float mouseY_ = 0.0f;
    float mouseDx_ = 0.0f;
    float mouseDy_ = 0.0f;
    float wheel_ = 0.0f;
    std::string text_;
    bool focusLost_ = false;
    bool quit_ = false;
};

}  // namespace engine
