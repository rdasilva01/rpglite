#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace engine {
class Input;
enum class Key : std::uint16_t;
enum class MouseButton : std::uint8_t;
}  // namespace engine

namespace rpg {

// --- controls: game actions bound to keys and mouse buttons -------------------------------------
//
// Gameplay never reads a key itself: it asks Bindings whether an Action is down or was pressed.
// Each action has two slots (a key or mouse button each, or nothing); one key or button belongs
// to one action at most, and rebinding one that's taken swaps it or clears the other. Esc is
// the Pause action's fixed first key (it also closes windows and cancels); the debug keys
// F1-F5 and F10 can't be bound. Saved in settings.txt as `bind <action> <first> <second>`.

enum class Action : std::uint8_t {
    MoveForward,
    MoveBack,
    MoveLeft,
    MoveRight,
    Jump,
    Run,        // held: run (with "always run": walk)
    AlwaysRun,  // toggles "always run"
    Dodge,      // a roll; held on after it: sprint
    Attack,       // light attack, bow draw
    HeavyAttack,  // heavy attack, bow aim, eat, read, turn a station
    Guard,
    Interact,
    Drop,  // one from the hand (Ctrl: the stack)
    Inventory,
    Skills,
    Guide,      // the Guide (game/guide): also the pause menu's button
    Character,  // the character editor: also the pause menu's button
    Pause,
    QuickSave,
    QuickLoad,
    Hotbar1,
    Hotbar2,
    Hotbar3,
    Hotbar4,
    Hotbar5,
    Hotbar6,
    Hotbar7,
    Hotbar8,
    Count
};
inline constexpr std::size_t kActionCount = static_cast<std::size_t>(Action::Count);
inline constexpr int kBindingSlots = 2;

struct ActionInfo {
    std::string_view id;     // in settings.txt: move_forward
    std::string_view name;   // in the Controls tab: Move forward
    std::string_view group;  // its heading there: Movement
};
const ActionInfo& actionInfo(Action action);
std::optional<Action> actionNamed(std::string_view id);
inline Action hotbarAction(int slot) { return static_cast<Action>(static_cast<int>(Action::Hotbar1) + slot); }

// One key or mouse button (or nothing).
struct Binding {
    enum class Device : std::uint8_t { None, Key, Mouse };
    Device device = Device::None;
    std::uint16_t code = 0;  // a Key (USB HID code) or a MouseButton

    static Binding key(engine::Key key);
    static Binding mouse(engine::MouseButton button);
    bool empty() const { return device == Device::None; }
    bool operator==(const Binding&) const = default;
};

// "W", "Space", "L Shift", "LMB", "Mouse 4"; "" for none.
std::string bindingName(Binding binding);
// The word for it in settings.txt ("W", "Space", "LShift", "Mouse1", "-" for none), and back.
std::string bindingToken(Binding binding);
std::optional<Binding> bindingFromToken(std::string_view token);
// Keys nothing can be bound to: Esc (Pause's own) and the debug keys F1-F5 and F10.
bool reservedBinding(Binding binding);

class Bindings {
public:
    static Bindings defaults();

    const Binding& get(Action action, int slot) const { return slots_[static_cast<std::size_t>(action)][slot]; }
    // A slot that can't be changed: Pause's Esc.
    static bool locked(Action action, int slot) { return action == Action::Pause && slot == 0; }

    struct Use {
        Action action = Action::Count;
        int slot = 0;
        bool operator==(const Use&) const = default;
    };
    // Which action and slot `binding` is on (other than `except`), if any.
    std::optional<Use> find(Binding binding, std::optional<Use> except = std::nullopt) const;

    // What a rebind does with a key or button another action already has.
    enum class Resolve {
        Swap,   // the other action gets this slot's old binding
        Clear,  // the other action's slot is cleared
    };
    // Puts `binding` on (action, slot). If another action had it, `how` settles it and the
    // other use is returned. Nothing happens to locked slots or reserved keys (returns nullopt).
    std::optional<Use> rebind(Action action, int slot, Binding binding, Resolve how);
    void clear(Action action, int slot);
    // Sets a slot as given (settings loading: no conflict handling).
    void set(Action action, int slot, Binding binding);
    void reset() { *this = defaults(); }

    // Slots that share a binding with another (a hand-edited file): each pair once.
    std::vector<std::pair<Use, Use>> conflicts() const;

    // The state of an action: any of its bindings down, pressed or released this tick.
    bool down(const engine::Input& input, Action action) const;
    bool pressed(const engine::Input& input, Action action) const;
    bool released(const engine::Input& input, Action action) const;

    // Its bindings for help texts: "W", "Tab / I", "?" when unbound.
    std::string label(Action action) const;

    // settings.txt: one `bind <action> <first> <second>` line per action, and reading one
    // line's words after "bind" (false: an unknown action or binding; nothing changes).
    std::string format() const;
    bool parseLine(std::string_view words, std::string& error);

    bool operator==(const Bindings&) const = default;

private:
    std::array<std::array<Binding, kBindingSlots>, kActionCount> slots_{};
};

// The lines of the controls help (the released-mouse screen), with the current bindings.
std::vector<std::string> controlsHelp(const Bindings& b);
// The short form for the window title.
std::string controlsSummary(const Bindings& b);

}  // namespace rpg
