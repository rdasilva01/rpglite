#include "engine/platform/input.h"

#include <SDL3/SDL_events.h>

namespace engine {
namespace {

constexpr std::uint8_t kDown = 1 << 0;
constexpr std::uint8_t kPressed = 1 << 1;
constexpr std::uint8_t kReleased = 1 << 2;

static_assert(static_cast<int>(Key::A) == SDL_SCANCODE_A);
static_assert(static_cast<int>(Key::W) == SDL_SCANCODE_W);
static_assert(static_cast<int>(Key::Num0) == SDL_SCANCODE_0);
static_assert(static_cast<int>(Key::Escape) == SDL_SCANCODE_ESCAPE);
static_assert(static_cast<int>(Key::Space) == SDL_SCANCODE_SPACE);
static_assert(static_cast<int>(Key::CapsLock) == SDL_SCANCODE_CAPSLOCK);
static_assert(static_cast<int>(Key::F12) == SDL_SCANCODE_F12);
static_assert(static_cast<int>(Key::Up) == SDL_SCANCODE_UP);
static_assert(static_cast<int>(Key::LShift) == SDL_SCANCODE_LSHIFT);
static_assert(static_cast<int>(Key::RShift) == SDL_SCANCODE_RSHIFT);
static_assert(static_cast<int>(Key::RAlt) == SDL_SCANCODE_RALT);
static_assert(static_cast<int>(MouseButton::Right) == SDL_BUTTON_RIGHT);
static_assert(static_cast<int>(MouseButton::X2) == SDL_BUTTON_X2);

void setDown(std::uint8_t& state) {
    state |= kDown | kPressed;
}

void setUp(std::uint8_t& state) {
    if (state & kDown) {
        state = static_cast<std::uint8_t>((state & ~kDown) | kReleased);
    }
}

}  // namespace

void Input::handleEvent(const SDL_Event& event) {
    switch (event.type) {
        case SDL_EVENT_QUIT:
            quit_ = true;
            break;
        case SDL_EVENT_KEY_DOWN:
            if (!event.key.repeat && event.key.scancode < kKeyCount) {
                setDown(keys_[event.key.scancode]);
            }
            break;
        case SDL_EVENT_KEY_UP:
            if (event.key.scancode < kKeyCount) {
                setUp(keys_[event.key.scancode]);
            }
            break;
        case SDL_EVENT_MOUSE_BUTTON_DOWN:
            if (event.button.button < kButtonCount) {
                setDown(buttons_[event.button.button]);
            }
            break;
        case SDL_EVENT_MOUSE_BUTTON_UP:
            if (event.button.button < kButtonCount) {
                setUp(buttons_[event.button.button]);
            }
            break;
        case SDL_EVENT_MOUSE_MOTION:
            mouseX_ = event.motion.x;
            mouseY_ = event.motion.y;
            mouseDx_ += event.motion.xrel;
            mouseDy_ += event.motion.yrel;
            break;
        case SDL_EVENT_MOUSE_WHEEL:
            wheel_ += event.wheel.y;
            break;
        case SDL_EVENT_TEXT_INPUT:
            if (event.text.text) text_ += event.text.text;
            break;
        case SDL_EVENT_WINDOW_FOCUS_LOST:
            // The key-up events will go to another window, so release everything now
            // rather than leaving keys stuck down.
            for (auto& key : keys_) setUp(key);
            for (auto& button : buttons_) setUp(button);
            focusLost_ = true;
            break;
        default:
            break;
    }
}

void Input::endTick() {
    constexpr auto kEdges = static_cast<std::uint8_t>(kPressed | kReleased);
    for (auto& key : keys_) key = static_cast<std::uint8_t>(key & ~kEdges);
    for (auto& button : buttons_) button = static_cast<std::uint8_t>(button & ~kEdges);
    mouseDx_ = 0.0f;
    mouseDy_ = 0.0f;
    wheel_ = 0.0f;
    text_.clear();
    focusLost_ = false;
}

std::optional<Key> Input::firstPressedKey() const {
    for (std::size_t i = 0; i < keys_.size(); ++i) {
        if (keys_[i] & kPressed) return static_cast<Key>(i);
    }
    return std::nullopt;
}

std::optional<MouseButton> Input::firstPressedButton() const {
    for (std::size_t i = 1; i < buttons_.size(); ++i) {
        if (buttons_[i] & kPressed) return static_cast<MouseButton>(i);
    }
    return std::nullopt;
}

void Input::setKey(Key key, bool down) {
    const auto i = static_cast<std::size_t>(key);
    if (i >= keys_.size()) return;
    if (down) {
        if (!(keys_[i] & kDown)) setDown(keys_[i]);
    } else {
        setUp(keys_[i]);
    }
}

void Input::setButton(MouseButton button, bool down) {
    const auto i = static_cast<std::size_t>(button);
    if (i >= buttons_.size()) return;
    if (down) {
        if (!(buttons_[i] & kDown)) setDown(buttons_[i]);
    } else {
        setUp(buttons_[i]);
    }
}

bool Input::down(Key key) const {
    return keys_[static_cast<std::size_t>(key)] & kDown;
}

bool Input::pressed(Key key) const {
    return keys_[static_cast<std::size_t>(key)] & kPressed;
}

bool Input::released(Key key) const {
    return keys_[static_cast<std::size_t>(key)] & kReleased;
}

bool Input::mouseDown(MouseButton button) const {
    return buttons_[static_cast<std::size_t>(button)] & kDown;
}

bool Input::mousePressed(MouseButton button) const {
    return buttons_[static_cast<std::size_t>(button)] & kPressed;
}

bool Input::mouseReleased(MouseButton button) const {
    return buttons_[static_cast<std::size_t>(button)] & kReleased;
}

}  // namespace engine
