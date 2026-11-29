#pragma once

#include <cstdint>
#include <functional>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "engine/gfx/particles.h"
#include "engine/math/scalar.h"
#include "engine/math/vec.h"
#include "game/crafting/crafting.h"
#include "game/crafting/placement.h"
#include "game/crafting/recipes.h"
#include "game/crafting/station_effects.h"
#include "game/palette.h"
#include "game/play/interaction.h"
#include "game/ui/crafting_panel.h"
#include "game/world/world.h"

namespace rpg {

// What the workshop reads and changes in the rest of the game.
struct WorkshopWorld {
    World* world = nullptr;
    Container* inventory = nullptr;       // the player's slots
    const ItemDb* items = nullptr;
    const SkillDb* skills = nullptr;
    const PlayerSkills* playerSkills = nullptr;
    engine::ParticleSystem* particles = nullptr;
    SurfaceFn surface;                    // the rendered ground
    ColliderQuery colliders;              // everything a station can't overlap
    // Gives the player items (toasted; what doesn't fit drops at their feet).
    std::function<void(std::string_view item, int count)> give;
    // Something was crafted into the inventory: toast it, and drop what didn't fit.
    std::function<void(const ItemStack& made, int leftover)> made;
    std::function<void(std::string_view skill, float xp)> addXp;
    std::function<void(const std::string& text, Pal color)> toast;
};

// --- the workshop: recipes, stations in the world, placing them, crafting at them ----------------
//
// Ties the crafting pieces to the game: the recipe data (data/recipes.txt), the stations as
// interactables ("Use Workbench"; ones the player placed can also be picked up by holding
// E), placing a station from the item in hand (the preview, then LMB; RMB turns it), the
// crafting itself (inputs out, the output in, XP, the station's burst of particles), and
// the campfires' fire and light. No GL: the preview is drawn by StationGhosts.
class Workshop {
public:
    static constexpr float kUseRange = 3.5f;       // walking farther from a station closes its window
    static constexpr float kTurnStep = engine::kPi * 0.25f;

    // Loads data/recipes.txt (on errors the old recipes stay).
    bool load(const std::string& path, const ItemDb& items, const SkillDb& skills);
    const RecipeDb& recipes() const { return recipes_.db(); }

    // --- placing -------------------------------------------------------------------------
    // Each tick: with an item that places a station in hand, where it would go (else none).
    // `place` (LMB) puts it there if it fits, using up the item, or says why not; `turn`
    // (RMB) turns it a step. Returns true when the click was the workshop's (no punch).
    bool tickPlacement(const ItemDef* hand, int handSlot, engine::Vec3 feet, float facing, bool place, bool turn,
                       WorkshopWorld& w);
    const std::optional<Placement>& preview() const { return preview_; }
    // Puts a station in the world for good (World::placeProp), as from the hand. Returns its
    // prop id (0 if it didn't fit).
    std::uint64_t place(const Placement& placement, WorkshopWorld& w);

    // --- using -------------------------------------------------------------------------------
    // The stations around `center` as interactables: "Use <station>", and for placed ones
    // a hold action that picks them up.
    void gather(const World& world, engine::Vec3 center, float radius, const ItemDb& items,
                std::vector<Interactable>& out) const;
    // Takes a placed station back into the inventory. False if it isn't one.
    bool pickUp(std::uint64_t id, WorkshopWorld& w);
    // The item that places a station (empty if none).
    std::string itemFor(Station station, const ItemDb& items) const;

    // --- crafting ----------------------------------------------------------------------------
    // Makes what the crafting window asked for, at `at` (the station's prop; for hand
    // recipes, anything standing where the player is). Says why not when it can't.
    void craft(const CraftingPanel::Request& request, const PropInstance& at, WorkshopWorld& w);

    // --- fires -------------------------------------------------------------------------------
    // Finds the campfires near the player now and then, and keeps them burning.
    void tick(float dt, engine::Vec3 player, float night, const World& world, engine::ParticleSystem& particles);
    // The flames of the campfires nearby (their light: AmbientInputs::fires).
    std::span<const engine::Vec3> fires() const { return fires_; }

private:
    Recipes recipes_;
    StationEffects effects_;
    std::optional<Placement> preview_;
    float turn_ = 0.0f;
    std::vector<engine::Vec3> fires_;
    std::vector<PropInstance> scratch_;
    int refreshIn_ = 0;
};

// The stations' prop kinds (for World::propsNear).
const PropKindSet& stationKinds();

}  // namespace rpg
