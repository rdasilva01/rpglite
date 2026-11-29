#pragma once

#include <cstdint>
#include <functional>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <vector>

#include "engine/gfx/particles.h"
#include "engine/math/vec.h"
#include "game/crafting/recipes.h"
#include "game/forging/forge_data.h"
#include "game/forging/forge_session.h"
#include "game/palette.h"
#include "game/skills/skills.h"

namespace rpg {

// What forging reads and changes in the rest of the game.
struct ForgeWorld {
    Container* inventory = nullptr;  // the player's slots
    const ItemDb* items = nullptr;
    const SkillDb* skills = nullptr;
    const PlayerSkills* playerSkills = nullptr;
    engine::ParticleSystem* particles = nullptr;
    engine::Vec3 anvil;        // the anvil's face, where the sparks fly
    float anvilYaw = 0.0f;
    float hour = 12.0f;        // the time of day (some techniques care)
    bool furnaceNear = false;  // a furnace within the tuning's range of the anvil: quick reheats
    std::uint32_t seed = 0;
    std::function<void(const ItemStack& stack)> give;  // into the inventory (toasted; what doesn't fit drops)
    std::function<void(std::string_view skill, float xp)> addXp;
    std::function<void(const std::string& text, Pal color)> toast;
};

// What the forging window (ForgeScreen) asks for.
struct ForgeRequest {
    enum class Kind : std::uint8_t { None, Select, Aim, CancelAim, Strike, Act, Reheat, Quench, Close };
    Kind kind = Kind::None;
    std::string technique;  // Select, Act
    float x = 0.0f;         // Aim: columns along the bar
    float power = -1.0f;    // Strike: the needle's position (scripts); negative: where it is now
};

// A finished piece: what came out, its score, and what was learned.
struct ForgeOutcome {
    ItemStack made;
    ForgeScore score;
    float xp = 0.0f;
};

// --- forging: the minigame at the anvil, books, and what the smith knows -------------------------
//
// Ties the pure pieces (forge_data, forge_session) to the game: the data (data/forging.txt),
// which anvil recipes can be forged, starting a piece (the recipe's inputs are taken at
// once), the blows and actions the window asks for (with sparks off the anvil), the quench
// that scores it and hands over the item at its quality with Smithing XP, tricks discovered
// on the way, books read, and the techniques known (saved). No GL: ForgeScreen draws it.
class Forging {
public:
    // Loads data/forging.txt (on errors the old data stays) and checks the books in `items`.
    bool load(const std::string& path, const ItemDb& items);
    const ForgeDb& db() const { return db_; }

    // --- what the smith knows ----------------------------------------------------------------
    const std::set<std::string>& known() const { return known_; }
    bool knows(std::string_view id) const { return known_.contains(std::string(id)); }
    // Learns a technique (false if it's no technique or already known).
    bool learn(const std::string& id);
    void restore(std::set<std::string> known) { known_ = std::move(known); }

    // A book (ItemDef::teaches): read it. Learned (the book is used up by the caller),
    // already Known, or it teaches something there's no such technique (Unknown).
    enum class Read : std::uint8_t { NotABook, Learned, Known, Unknown };
    Read read(const ItemDef& book);

    // --- which recipes can be forged ----------------------------------------------------------
    // An anvil recipe whose output is a weapon or tool of a class data/forging.txt shapes,
    // of a metal it knows (by the item's tier).
    bool forgeable(const RecipeDef& recipe, const ItemDb& items) const;

    // --- the piece on the anvil ---------------------------------------------------------------
    // Takes the recipe's inputs and puts the bar on the anvil (prop id `anvil`). False, with
    // a toast, when the recipe can't be made (skill, inputs) or forged.
    bool start(const RecipeDef& recipe, std::uint64_t anvil, ForgeWorld& w);
    bool active() const { return session_.has_value(); }                  // the window is up
    bool working() const { return session_ && !session_->done(); }        // not quenched yet
    ForgeSession* session() { return session_ ? &*session_ : nullptr; }
    const ForgeSession* session() const { return session_ ? &*session_ : nullptr; }
    const std::optional<ForgeOutcome>& outcome() const { return outcome_; }
    std::uint64_t anvil() const { return anvil_; }
    const RecipeDef* recipe() const { return recipe_ ? &*recipe_ : nullptr; }
    // The heat, the needle; reports the reveal's lifetime.
    void tick(float dt, ForgeWorld& w);
    // Does what the window asked. A quench finishes the piece: scored, given, XP.
    void handle(const ForgeRequest& request, ForgeWorld& w);
    // Closes the window: a piece still being worked is quenched as it is first.
    void close(ForgeWorld& w);
    // A save while a piece is on the anvil keeps its inputs instead (nothing is lost).
    std::vector<ItemStack> inputsInProgress() const;
    // How many blows have landed (the window's sparks follow it) and the last one.
    int blows() const { return blows_; }
    const ForgeSession::Strike& lastBlow() const { return lastBlow_; }
    float lastBlowX() const { return lastBlowX_; }

private:
    void finish(ForgeWorld& w);
    void sparks(ForgeWorld& w, float amount, bool cracked);

    ForgeDb db_;
    std::set<std::string> known_;
    std::optional<ForgeSession> session_;
    std::optional<RecipeDef> recipe_;
    std::optional<ForgeOutcome> outcome_;
    std::uint64_t anvil_ = 0;
    int blows_ = 0;
    ForgeSession::Strike lastBlow_;
    float lastBlowX_ = 0.0f;
    std::uint32_t pieces_ = 0;  // seeds each piece's cracks and sparks
};

}  // namespace rpg
