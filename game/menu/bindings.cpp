#include "game/menu/bindings.h"

#include <algorithm>
#include <cctype>
#include <cstdlib>

#include "engine/core/text.h"
#include "engine/platform/input.h"

namespace rpg {
namespace {

using engine::Key;
using engine::MouseButton;

constexpr std::array<ActionInfo, kActionCount> kActions = {{
    {"move_forward", "Move forward", "Movement"},
    {"move_back", "Move back", "Movement"},
    {"move_left", "Move left", "Movement"},
    {"move_right", "Move right", "Movement"},
    {"jump", "Jump", "Movement"},
    {"run", "Run (hold)", "Movement"},
    {"always_run", "Always run (toggle)", "Movement"},
    {"dodge", "Dodge (hold: sprint)", "Movement"},
    {"attack", "Light attack", "Combat"},
    {"heavy_attack", "Heavy attack / aim", "Combat"},
    {"guard", "Guard", "Combat"},
    {"interact", "Interact", "Actions"},
    {"drop", "Drop (Ctrl: stack)", "Actions"},
    {"inventory", "Inventory", "Windows"},
    {"skills", "Skills", "Windows"},
    {"guide", "Guide", "Windows"},
    {"character", "Character editor", "Windows"},
    {"pause", "Pause menu", "Windows"},
    {"quick_save", "Quick save", "Windows"},
    {"quick_load", "Quick load", "Windows"},
    {"hotbar_1", "Hotbar 1", "Hotbar"},
    {"hotbar_2", "Hotbar 2", "Hotbar"},
    {"hotbar_3", "Hotbar 3", "Hotbar"},
    {"hotbar_4", "Hotbar 4", "Hotbar"},
    {"hotbar_5", "Hotbar 5", "Hotbar"},
    {"hotbar_6", "Hotbar 6", "Hotbar"},
    {"hotbar_7", "Hotbar 7", "Hotbar"},
    {"hotbar_8", "Hotbar 8", "Hotbar"},
}};

// Keys by USB HID code: the file's word and the name shown.
struct KeyName {
    std::uint16_t code;
    std::string_view token;
    std::string_view name;
};
constexpr KeyName kKeyNames[] = {
    {40, "Enter", "Enter"},       {41, "Escape", "Esc"},          {42, "Backspace", "Backspace"},
    {43, "Tab", "Tab"},           {44, "Space", "Space"},         {45, "Minus", "-"},
    {46, "Equals", "="},          {47, "LBracket", "["},          {48, "RBracket", "]"},
    {49, "Backslash", "\\"},      {51, "Semicolon", ";"},         {52, "Apostrophe", "'"},
    {53, "Grave", "`"},           {54, "Comma", ","},             {55, "Period", "."},
    {56, "Slash", "/"},           {57, "CapsLock", "Caps Lock"},  {73, "Insert", "Insert"},
    {74, "Home", "Home"},         {75, "PageUp", "Page Up"},      {76, "Delete", "Delete"},
    {77, "End", "End"},           {78, "PageDown", "Page Down"},  {79, "Right", "Right"},
    {80, "Left", "Left"},         {81, "Down", "Down"},           {82, "Up", "Up"},
    {84, "KpDivide", "Num /"},    {85, "KpMultiply", "Num *"},    {86, "KpMinus", "Num -"},
    {87, "KpPlus", "Num +"},      {88, "KpEnter", "Num Enter"},   {98, "Kp0", "Num 0"},
    {99, "KpPeriod", "Num ."},    {224, "LCtrl", "L Ctrl"},       {225, "LShift", "L Shift"},
    {226, "LAlt", "L Alt"},       {228, "RCtrl", "R Ctrl"},       {229, "RShift", "R Shift"},
    {230, "RAlt", "R Alt"},
};

constexpr std::string_view kMouseNames[] = {"", "LMB", "MMB", "RMB", "Mouse 4", "Mouse 5"};
constexpr std::string_view kMouseTokens[] = {"", "MouseLeft", "MouseMiddle", "MouseRight", "Mouse4", "Mouse5"};

std::string keyText(std::uint16_t code, bool token) {
    if (code >= 4 && code <= 29) return std::string(1, static_cast<char>('A' + (code - 4)));
    if (code >= 30 && code <= 38) return std::string(1, static_cast<char>('1' + (code - 30)));
    if (code == 39) return "0";
    if (code >= 58 && code <= 69) return "F" + std::to_string(code - 57);
    if (code >= 89 && code <= 97) return (token ? "Kp" : "Num ") + std::to_string(code - 88);
    for (const KeyName& k : kKeyNames) {
        if (k.code == code) return std::string(token ? k.token : k.name);
    }
    return token ? "Key" + std::to_string(code) : "Key " + std::to_string(code);
}

bool equalsIgnoreCase(std::string_view a, std::string_view b) {
    return a.size() == b.size() && std::equal(a.begin(), a.end(), b.begin(), [](char x, char y) {
               return std::tolower(static_cast<unsigned char>(x)) == std::tolower(static_cast<unsigned char>(y));
           });
}

}  // namespace

const ActionInfo& actionInfo(Action action) {
    return kActions[static_cast<std::size_t>(action)];
}

std::optional<Action> actionNamed(std::string_view id) {
    for (std::size_t i = 0; i < kActionCount; ++i) {
        if (kActions[i].id == id) return static_cast<Action>(i);
    }
    return std::nullopt;
}

Binding Binding::key(Key key) {
    return {Device::Key, static_cast<std::uint16_t>(key)};
}

Binding Binding::mouse(MouseButton button) {
    return {Device::Mouse, static_cast<std::uint16_t>(button)};
}

std::string bindingName(Binding b) {
    switch (b.device) {
        case Binding::Device::None: return {};
        case Binding::Device::Key: return keyText(b.code, false);
        case Binding::Device::Mouse:
            return b.code < std::size(kMouseNames) ? std::string(kMouseNames[b.code]) : "Mouse " + std::to_string(b.code);
    }
    return {};
}

std::string bindingToken(Binding b) {
    switch (b.device) {
        case Binding::Device::None: return "-";
        case Binding::Device::Key: return keyText(b.code, true);
        case Binding::Device::Mouse:
            return b.code < std::size(kMouseTokens) ? std::string(kMouseTokens[b.code]) : "Mouse" + std::to_string(b.code);
    }
    return "-";
}

std::optional<Binding> bindingFromToken(std::string_view token) {
    if (token == "-" || token.empty()) return Binding{};
    for (std::uint16_t code = 1; code < std::size(kMouseTokens); ++code) {
        if (equalsIgnoreCase(token, kMouseTokens[code])) return Binding{Binding::Device::Mouse, code};
    }
    if (token.size() > 5 && equalsIgnoreCase(token.substr(0, 5), "Mouse")) {
        const int n = std::atoi(std::string(token.substr(5)).c_str());
        if (n >= 1 && n <= 7) return Binding{Binding::Device::Mouse, static_cast<std::uint16_t>(n)};
        return std::nullopt;
    }
    if (token.size() > 3 && equalsIgnoreCase(token.substr(0, 3), "Key")) {
        const int n = std::atoi(std::string(token.substr(3)).c_str());
        if (n > 0 && n < 512) return Binding{Binding::Device::Key, static_cast<std::uint16_t>(n)};
        return std::nullopt;
    }
    for (std::uint16_t code = 4; code < 512; ++code) {
        if (equalsIgnoreCase(token, keyText(code, true))) return Binding{Binding::Device::Key, code};
    }
    return std::nullopt;
}

bool reservedBinding(Binding b) {
    if (b.device != Binding::Device::Key) return false;
    const auto key = static_cast<Key>(b.code);
    return key == Key::Escape || key == Key::F1 || key == Key::F2 || key == Key::F3 || key == Key::F4 ||
           key == Key::F5 || key == Key::F10;
}

Bindings Bindings::defaults() {
    Bindings b;
    const auto two = [&](Action a, Binding first, Binding second = {}) {
        b.slots_[static_cast<std::size_t>(a)] = {first, second};
    };
    const auto key = [](Key k) { return Binding::key(k); };
    two(Action::MoveForward, key(Key::W), key(Key::Up));
    two(Action::MoveBack, key(Key::S), key(Key::Down));
    two(Action::MoveLeft, key(Key::A), key(Key::Left));
    two(Action::MoveRight, key(Key::D), key(Key::Right));
    two(Action::Jump, key(Key::Space));
    two(Action::Run, key(Key::LShift), key(Key::RShift));
    two(Action::AlwaysRun, key(Key::CapsLock));
    two(Action::Dodge, key(Key::C), key(Key::LAlt));
    two(Action::Attack, Binding::mouse(MouseButton::Left));
    two(Action::HeavyAttack, Binding::mouse(MouseButton::Right));
    two(Action::Guard, key(Key::F));
    two(Action::Interact, key(Key::E));
    two(Action::Drop, key(Key::Q));
    two(Action::Inventory, key(Key::Tab), key(Key::I));
    two(Action::Skills, key(Key::K));
    two(Action::Guide, key(Key::J));
    two(Action::Character, key(Key::L));
    two(Action::Pause, key(Key::Escape));
    two(Action::QuickSave, key(Key::F6));
    two(Action::QuickLoad, key(Key::F9));
    for (int i = 0; i < 8; ++i) two(hotbarAction(i), key(static_cast<Key>(static_cast<int>(Key::Num1) + i)));
    return b;
}

std::optional<Bindings::Use> Bindings::find(Binding binding, std::optional<Use> except) const {
    if (binding.empty()) return std::nullopt;
    for (std::size_t a = 0; a < kActionCount; ++a) {
        for (int s = 0; s < kBindingSlots; ++s) {
            const Use use{static_cast<Action>(a), s};
            if (slots_[a][s] == binding && (!except || !(use == *except))) return use;
        }
    }
    return std::nullopt;
}

std::optional<Bindings::Use> Bindings::rebind(Action action, int slot, Binding binding, Resolve how) {
    if (locked(action, slot) || reservedBinding(binding) || action == Action::Count) return std::nullopt;
    const Binding old = get(action, slot);
    const std::optional<Use> other = find(binding, Use{action, slot});
    set(action, slot, binding);
    if (!other) return std::nullopt;
    if (other->action == action) {  // its own other slot: they trade places (or that one empties)
        set(other->action, other->slot, how == Resolve::Swap ? old : Binding{});
    } else if (how == Resolve::Swap && !locked(other->action, other->slot)) {
        set(other->action, other->slot, old);
    } else if (!locked(other->action, other->slot)) {
        set(other->action, other->slot, {});
    }
    return other;
}

void Bindings::clear(Action action, int slot) {
    if (!locked(action, slot)) set(action, slot, {});
}

void Bindings::set(Action action, int slot, Binding binding) {
    if (action == Action::Count || slot < 0 || slot >= kBindingSlots) return;
    slots_[static_cast<std::size_t>(action)][slot] = binding;
}

std::vector<std::pair<Bindings::Use, Bindings::Use>> Bindings::conflicts() const {
    std::vector<std::pair<Use, Use>> out;
    for (std::size_t a = 0; a < kActionCount; ++a) {
        for (int s = 0; s < kBindingSlots; ++s) {
            const Binding b = slots_[a][s];
            if (b.empty()) continue;
            const Use here{static_cast<Action>(a), s};
            for (std::size_t a2 = a; a2 < kActionCount; ++a2) {
                for (int s2 = a2 == a ? s + 1 : 0; s2 < kBindingSlots; ++s2) {
                    if (slots_[a2][s2] == b) out.push_back({here, Use{static_cast<Action>(a2), s2}});
                }
            }
        }
    }
    return out;
}

bool Bindings::down(const engine::Input& input, Action action) const {
    for (const Binding& b : slots_[static_cast<std::size_t>(action)]) {
        if (b.device == Binding::Device::Key && input.down(static_cast<Key>(b.code))) return true;
        if (b.device == Binding::Device::Mouse && input.mouseDown(static_cast<MouseButton>(b.code))) return true;
    }
    return false;
}

bool Bindings::pressed(const engine::Input& input, Action action) const {
    for (const Binding& b : slots_[static_cast<std::size_t>(action)]) {
        if (b.device == Binding::Device::Key && input.pressed(static_cast<Key>(b.code))) return true;
        if (b.device == Binding::Device::Mouse && input.mousePressed(static_cast<MouseButton>(b.code))) return true;
    }
    return false;
}

bool Bindings::released(const engine::Input& input, Action action) const {
    for (const Binding& b : slots_[static_cast<std::size_t>(action)]) {
        if (b.device == Binding::Device::Key && input.released(static_cast<Key>(b.code))) return true;
        if (b.device == Binding::Device::Mouse && input.mouseReleased(static_cast<MouseButton>(b.code))) return true;
    }
    return false;
}

std::string Bindings::label(Action action) const {
    // Both of a modifier's keys read as one: "Shift", not "L Shift / R Shift".
    struct Pair {
        Key left, right;
        const char* name;
    };
    const auto& s = slots_[static_cast<std::size_t>(action)];
    for (const Pair& p : {Pair{Key::LShift, Key::RShift, "Shift"}, Pair{Key::LCtrl, Key::RCtrl, "Ctrl"},
                          Pair{Key::LAlt, Key::RAlt, "Alt"}}) {
        const Binding l = Binding::key(p.left), r = Binding::key(p.right);
        if ((s[0] == l && s[1] == r) || (s[0] == r && s[1] == l)) return p.name;
    }
    std::string out;
    for (const Binding& b : slots_[static_cast<std::size_t>(action)]) {
        if (b.empty()) continue;
        if (!out.empty()) out += " / ";
        out += bindingName(b);
    }
    return out.empty() ? "?" : out;
}

std::string Bindings::format() const {
    std::string out;
    for (std::size_t a = 0; a < kActionCount; ++a) {
        out += "bind ";
        out += kActions[a].id;
        for (const Binding& b : slots_[a]) out += " " + bindingToken(b);
        out += "\n";
    }
    return out;
}

bool Bindings::parseLine(std::string_view words, std::string& error) {
    const std::vector<std::string_view> w = engine::splitWords(words);
    if (w.empty()) {
        error = "bind: no action";
        return false;
    }
    const std::optional<Action> action = actionNamed(w[0]);
    if (!action) {
        error = "bind: unknown action '" + std::string(w[0]) + "'";
        return false;
    }
    std::array<Binding, kBindingSlots> found{};
    for (std::size_t i = 1; i < w.size() && i <= static_cast<std::size_t>(kBindingSlots); ++i) {
        const std::optional<Binding> b = bindingFromToken(w[i]);
        if (!b) {
            error = "bind " + std::string(w[0]) + ": unknown key '" + std::string(w[i]) + "'";
            return false;
        }
        found[i - 1] = *b;
    }
    for (int s = 0; s < kBindingSlots; ++s) {
        if (locked(*action, s)) continue;
        set(*action, s, reservedBinding(found[static_cast<std::size_t>(s)]) ? Binding{} : found[static_cast<std::size_t>(s)]);
    }
    return true;
}

std::vector<std::string> controlsHelp(const Bindings& b) {
    const auto l = [&](Action a) { return b.label(a); };
    std::string move = b.label(Action::MoveForward);
    if (b.get(Action::MoveForward, 0).device == Binding::Device::Key &&
        b.get(Action::MoveLeft, 0).device == Binding::Device::Key &&
        b.get(Action::MoveBack, 0).device == Binding::Device::Key &&
        b.get(Action::MoveRight, 0).device == Binding::Device::Key) {
        move = bindingName(b.get(Action::MoveForward, 0)) + bindingName(b.get(Action::MoveLeft, 0)) +
               bindingName(b.get(Action::MoveBack, 0)) + bindingName(b.get(Action::MoveRight, 0));
    }
    const std::string first = [&] {
        const Binding h1 = b.get(Action::Hotbar1, 0), h8 = b.get(Action::Hotbar8, 0);
        return h1.empty() || h8.empty() ? std::string("hotbar keys") : bindingName(h1) + "-" + bindingName(h8);
    }();
    return {
        "Click to play",
        "",
        move + " walk   " + l(Action::Run) + " run   " + l(Action::Jump) + " jump",
        l(Action::AlwaysRun) + ": always run (then " + l(Action::Run) + " walks)",
        l(Action::Attack) + " light attack   " + l(Action::HeavyAttack) + " heavy attack / aim / eat",
        "Chain three: some light/heavy mixes are combos",
        l(Action::Guard) + " guard   " + l(Action::Dodge) + " dodge   Mouse look   Wheel zoom",
        l(Action::Interact) + " use, talk, trade (hold: pick up)   " + l(Action::Drop) + " drop   " + first + " hotbar",
        l(Action::Inventory) + " inventory and crafting   " + l(Action::Skills) + " skills",
        l(Action::Guide) + " guide   " + l(Action::Character) + " character editor",
        "Esc pause menu (options, controls, save, load)",
        "F1 views   F2 lighting   F3 free camera   F4 fast time",
        "F5 reload data   " + l(Action::QuickSave) + " quick save   " + l(Action::QuickLoad) + " quick load   F10 quit",
    };
}

std::string controlsSummary(const Bindings& b) {
    const auto l = [&](Action a) { return b.label(a); };
    return controlsHelp(b)[2] + ", " + l(Action::Attack) + " light, " + l(Action::HeavyAttack) + " heavy/aim, " +
           l(Action::Guard) + " guard, " + l(Action::Dodge) + " dodge, " + l(Action::Interact) + " interact, " +
           l(Action::Drop) + " drop, " + l(Action::Inventory) + " inventory, " + l(Action::Skills) + " skills, " +
           l(Action::Guide) + " guide, " + l(Action::Character) + " character, Esc menu, F1 views, F3 free camera, F4 fast-forward, " + l(Action::QuickSave) + " quick save, " +
           l(Action::QuickLoad) + " quick load, F10 quit";
}

}  // namespace rpg
