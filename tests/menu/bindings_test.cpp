#include <doctest/doctest.h>

#include <set>
#include <string>

#include "engine/platform/input.h"
#include "game/menu/bindings.h"

using namespace rpg;
using engine::Key;
using engine::MouseButton;

TEST_CASE("bindings: the defaults bind every action once, and no key twice") {
    const Bindings b = Bindings::defaults();
    CHECK(b.conflicts().empty());
    for (std::size_t a = 0; a < kActionCount; ++a) {
        const Action action = static_cast<Action>(a);
        CHECK_MESSAGE(!b.get(action, 0).empty(), actionInfo(action).id);
        CHECK(actionNamed(actionInfo(action).id) == action);
    }
    CHECK(b.get(Action::MoveForward, 0) == Binding::key(Key::W));
    CHECK(b.get(Action::Inventory, 1) == Binding::key(Key::I));
    CHECK(b.get(Action::Attack, 0) == Binding::mouse(MouseButton::Left));
    CHECK(b.get(Action::Pause, 0) == Binding::key(Key::Escape));
    CHECK(b.get(Action::QuickSave, 0) == Binding::key(Key::F6));
    CHECK(b.get(Action::QuickLoad, 0) == Binding::key(Key::F9));
    CHECK(b.get(hotbarAction(7), 0) == Binding::key(Key::Num8));
    CHECK(b.label(Action::Inventory) == "Tab / I");
    CHECK(b.label(Action::Run) == "Shift");
    CHECK(b.label(Action::Dodge) == "C / L Alt");
    // The Guide and the character editor (game/guide): their own keys, besides the menu's buttons.
    CHECK(b.get(Action::Guide, 0) == Binding::key(Key::J));
    CHECK(b.get(Action::Character, 0) == Binding::key(Key::L));
    CHECK(actionNamed("guide") == Action::Guide);
    CHECK(actionNamed("character") == Action::Character);
    bool listed = false;
    for (const std::string& line : controlsHelp(b)) listed = listed || line == "J guide   L character editor";
    CHECK(listed);
}

TEST_CASE("bindings: lookups find the action and slot a key is on") {
    const Bindings b = Bindings::defaults();
    const auto use = b.find(Binding::key(Key::LAlt));
    REQUIRE(use);
    CHECK(use->action == Action::Dodge);
    CHECK(use->slot == 1);
    CHECK_FALSE(b.find(Binding::key(Key::Z)));
    CHECK_FALSE(b.find(Binding{}));  // nothing is never "taken"
    // ...except the slot asked about.
    CHECK_FALSE(b.find(Binding::key(Key::F), Bindings::Use{Action::Guard, 0}));
}

TEST_CASE("bindings: rebinding a free key, a taken one (swap or clear), and the action's own other slot") {
    Bindings b = Bindings::defaults();
    // A free key: nothing else changes.
    CHECK_FALSE(b.rebind(Action::Guard, 1, Binding::key(Key::G), Bindings::Resolve::Swap));
    CHECK(b.get(Action::Guard, 1) == Binding::key(Key::G));
    CHECK(b.conflicts().empty());

    // E for Jump, swapped: Interact gets Jump's old Space.
    auto other = b.rebind(Action::Jump, 0, Binding::key(Key::E), Bindings::Resolve::Swap);
    REQUIRE(other);
    CHECK(other->action == Action::Interact);
    CHECK(b.get(Action::Jump, 0) == Binding::key(Key::E));
    CHECK(b.get(Action::Interact, 0) == Binding::key(Key::Space));
    CHECK(b.conflicts().empty());

    // Q for Guard, replacing: Drop loses it.
    other = b.rebind(Action::Guard, 0, Binding::key(Key::Q), Bindings::Resolve::Clear);
    REQUIRE(other);
    CHECK(other->action == Action::Drop);
    CHECK(b.get(Action::Drop, 0).empty());
    CHECK(b.get(Action::Guard, 0) == Binding::key(Key::Q));

    // Its own second key into the first slot: the two trade places.
    b.rebind(Action::Inventory, 0, Binding::key(Key::I), Bindings::Resolve::Swap);
    CHECK(b.get(Action::Inventory, 0) == Binding::key(Key::I));
    CHECK(b.get(Action::Inventory, 1) == Binding::key(Key::Tab));

    // A mouse button.
    b.rebind(Action::Guard, 1, Binding::mouse(MouseButton::X1), Bindings::Resolve::Swap);
    CHECK(bindingName(b.get(Action::Guard, 1)) == "Mouse 4");
    CHECK(b.conflicts().empty());
}

TEST_CASE("bindings: Esc is the pause menu's for good, and the debug keys can't be bound") {
    Bindings b = Bindings::defaults();
    CHECK(Bindings::locked(Action::Pause, 0));
    CHECK_FALSE(Bindings::locked(Action::Pause, 1));
    CHECK_FALSE(b.rebind(Action::Pause, 0, Binding::key(Key::P), Bindings::Resolve::Swap));
    CHECK(b.get(Action::Pause, 0) == Binding::key(Key::Escape));
    b.clear(Action::Pause, 0);
    CHECK(b.get(Action::Pause, 0) == Binding::key(Key::Escape));
    b.rebind(Action::Pause, 1, Binding::key(Key::P), Bindings::Resolve::Swap);
    CHECK(b.get(Action::Pause, 1) == Binding::key(Key::P));
    for (const Key k : {Key::Escape, Key::F1, Key::F2, Key::F3, Key::F4, Key::F5, Key::F10}) {
        CHECK(reservedBinding(Binding::key(k)));
        CHECK_FALSE(b.rebind(Action::Jump, 0, Binding::key(k), Bindings::Resolve::Swap));
    }
    CHECK(b.get(Action::Jump, 0) == Binding::key(Key::Space));
    CHECK_FALSE(reservedBinding(Binding::key(Key::F6)));
}

TEST_CASE("bindings: tokens and names round-trip for every key and button") {
    for (std::uint16_t code = 4; code < 232; ++code) {
        const Binding b{Binding::Device::Key, code};
        const std::string token = bindingToken(b);
        CHECK(token.find(' ') == std::string::npos);
        CHECK_MESSAGE(bindingFromToken(token) == b, token);
        CHECK_FALSE(bindingName(b).empty());
    }
    for (std::uint16_t code = 1; code <= 5; ++code) {
        const Binding b{Binding::Device::Mouse, code};
        CHECK(bindingFromToken(bindingToken(b)) == b);
    }
    CHECK(bindingFromToken("-") == Binding{});
    CHECK(bindingFromToken("lshift") == Binding::key(Key::LShift));
    CHECK(bindingName(Binding::key(Key::Num3)) == "3");
    CHECK(bindingName(Binding::key(Key::Space)) == "Space");
    CHECK(bindingName(Binding::mouse(MouseButton::Right)) == "RMB");
    CHECK_FALSE(bindingFromToken("NoSuchKey"));
}

TEST_CASE("bindings: format and parse round-trip; bad lines change nothing") {
    Bindings b = Bindings::defaults();
    b.rebind(Action::Jump, 0, Binding::key(Key::E), Bindings::Resolve::Swap);
    b.rebind(Action::Guard, 1, Binding::mouse(MouseButton::X2), Bindings::Resolve::Swap);
    b.clear(Action::Skills, 0);
    b.rebind(Action::Pause, 1, Binding::key(Key::P), Bindings::Resolve::Swap);

    Bindings read = Bindings::defaults();
    std::string error;
    std::size_t start = 0;
    const std::string text = b.format();
    while (start < text.size()) {
        const std::size_t end = text.find('\n', start);
        const std::string line = text.substr(start, end - start);
        start = end + 1;
        REQUIRE(line.starts_with("bind "));
        CHECK_MESSAGE(read.parseLine(line.substr(5), error), error);
    }
    CHECK(read == b);

    Bindings untouched = Bindings::defaults();
    CHECK_FALSE(untouched.parseLine("no_such_action W", error));
    CHECK(error.find("no_such_action") != std::string::npos);
    CHECK_FALSE(untouched.parseLine("jump Flurb", error));
    CHECK(untouched == Bindings::defaults());
    // A file can't take Esc off the pause menu, nor bind a debug key.
    CHECK(untouched.parseLine("pause F1 P", error));
    CHECK(untouched.get(Action::Pause, 0) == Binding::key(Key::Escape));
    CHECK(untouched.get(Action::Pause, 1) == Binding::key(Key::P));
    CHECK(untouched.parseLine("jump F2", error));
    CHECK(untouched.get(Action::Jump, 0).empty());
}

TEST_CASE("bindings: a hand-edited file's shared key shows as a conflict") {
    Bindings b = Bindings::defaults();
    std::string error;
    REQUIRE(b.parseLine("guard E", error));
    const auto clashes = b.conflicts();
    REQUIRE(clashes.size() == 1);
    const std::set<Action> both{clashes[0].first.action, clashes[0].second.action};
    CHECK(both == std::set<Action>{Action::Guard, Action::Interact});
}

TEST_CASE("bindings: actions read the input through any of their keys or buttons") {
    const Bindings b = Bindings::defaults();
    engine::Input input;
    CHECK_FALSE(b.down(input, Action::MoveForward));
    input.setKey(Key::Up, true);  // the second key
    CHECK(b.down(input, Action::MoveForward));
    CHECK(b.pressed(input, Action::MoveForward));
    CHECK(input.firstPressedKey() == Key::Up);
    input.endTick();
    CHECK(b.down(input, Action::MoveForward));
    CHECK_FALSE(b.pressed(input, Action::MoveForward));
    CHECK_FALSE(input.firstPressedKey());
    input.setKey(Key::Up, false);
    CHECK(b.released(input, Action::MoveForward));
    CHECK_FALSE(b.down(input, Action::MoveForward));

    input.setButton(MouseButton::Right, true);
    CHECK(b.pressed(input, Action::HeavyAttack));
    CHECK(input.firstPressedButton() == MouseButton::Right);
    CHECK_FALSE(b.pressed(input, Action::Attack));
}

TEST_CASE("bindings: the controls help names the current keys") {
    Bindings b = Bindings::defaults();
    std::vector<std::string> help = controlsHelp(b);
    REQUIRE(help.size() > 4);
    CHECK(help[2].starts_with("WASD walk"));
    b.rebind(Action::MoveForward, 0, Binding::key(Key::E), Bindings::Resolve::Swap);
    b.rebind(Action::MoveLeft, 0, Binding::key(Key::S), Bindings::Resolve::Swap);
    b.rebind(Action::MoveBack, 0, Binding::key(Key::D), Bindings::Resolve::Swap);
    b.rebind(Action::MoveRight, 0, Binding::key(Key::F), Bindings::Resolve::Swap);
    help = controlsHelp(b);
    CHECK(help[2].starts_with("ESDF walk"));
    CHECK(controlsSummary(b).find("ESDF walk") != std::string::npos);
}
