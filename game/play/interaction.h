#pragma once

#include <cstdint>
#include <functional>
#include <optional>
#include <span>
#include <string>
#include <vector>

#include "engine/math/vec.h"

namespace rpg {

// Something the player can use with E: a pickable prop, an item on the ground, a chest,
// and later NPCs, doors or crafting stations.
struct Interactable {
    int source = -1;              // the InteractionSource it came from (Interactions sets it)
    std::uint64_t id = 0;         // the source's own id for it (prop id, ground item id, chest id...)
    engine::Vec3 position;        // its base: distance, facing and the prompt's anchor
    float promptHeight = 0.5f;    // the prompt floats this far above position
    std::string verb;             // "Pick up", "Open", "Talk to"...
    std::string name;             // "Stick", "Chest"...
    std::string icon;             // an item id whose icon the prompt shows, or empty
    int count = 1;                // shown as "Stick x3" when more than 1
    std::string hold;             // a second action for holding E ("Pick up"); empty: none
};

// A kind of interactable thing. To add one (NPCs, doors...), register a source with
// Interactions::add; nothing else needs to change.
struct InteractionSource {
    std::string name;  // for debugging
    // Appends everything this source offers within `radius` of `center`.
    std::function<void(engine::Vec3 center, float radius, std::vector<Interactable>& out)> gather;
    // The player pressed E on `target` (one this source gathered this tick).
    std::function<void(const Interactable& target)> interact;
};

// The best target among candidates for a player at `from` facing `facingYaw` (radians,
// 0 faces -Z): the nearest by horizontal distance, where things off to the side count as
// up to 1.75x farther and things behind up to 2.5x. Candidates beyond `range`, or more
// than kMaxHeightDifference above or below, don't count. -1 if none.
inline constexpr float kMaxHeightDifference = 2.0f;
int chooseInteractable(std::span<const Interactable> candidates, engine::Vec3 from, float facingYaw, float range);

// The registry of sources, and the current target. The game calls update() once per
// tick and interact() when E is pressed.
class Interactions {
public:
    static constexpr float kRange = 2.0f;  // meters

    int add(InteractionSource source);
    void update(engine::Vec3 playerPosition, float facingYaw);
    void clear() { target_.reset(); }
    const std::optional<Interactable>& target() const { return target_; }
    // Uses the current target. Returns false if there is none.
    bool interact();

private:
    std::vector<InteractionSource> sources_;
    std::vector<Interactable> candidates_;
    std::optional<Interactable> target_;
};

}  // namespace rpg
