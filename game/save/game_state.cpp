// Saving and loading the game: RpgApp's side (its members declared in rpg_app.h). The
// running game is copied into a plain SaveGame (captureGame) and put back from one
// (restoreGame); save_game.cpp does the format, and game/menu/menu_saves.cpp the save slots
// (their files and worker thread, quick save and load, autosaves, saving on quit).

#include <algorithm>
#include <cmath>

#include "engine/core/log.h"
#include "engine/platform/input.h"
#include "engine/platform/paths.h"
#include "engine/platform/time.h"
#include "game/palette.h"
#include "game/rpg_app.h"

namespace rpg {
namespace {

using engine::Vec3;

// A stack that falls from `at` and settles where it lands.
GroundItem fallingItem(const std::string& item, int count, Vec3 at) {
    GroundItem g;
    g.stack = {item, count};
    g.position = at;
    return g;
}

// The same for some of a stack, keeping its quality and a forged piece's shape.
GroundItem fallingItem(const ItemStack& stack, int count, Vec3 at) {
    GroundItem g;
    g.stack = stack;
    g.stack.count = count;
    g.position = at;
    return g;
}

}  // namespace

// Start options that set something a save also holds apply over it: the hour, the camera
// (also set by the options that move the player, which frame the view from there), the look.
void RpgApp::applyOptionsOverSave(bool moved) {
    if (options_.startHourSet) {
        clock_.setHour(options_.startHour);
        prevClockHours_ = clock_.totalHours();
        sky_ = skyAt(clock_.hour(), rainAt(seed_, clock_.totalHours(), weather_), clock_.day());
        villagers_.setHour(clock_.hour());
    }
    if (options_.cameraSet || moved) follow_ = options_.camera;
    if (playerLookOptions()) {
        applyPlayerLook();
        buildPlayerModel();
    }
}

void RpgApp::captureGame(SaveGame& out) const {
    out = {};
    out.seed = seed_;
    out.clock = clock_.totalHours();

    SavedPlayer p;
    p.position = player_.body().position;
    p.facing = player_.body().facing;
    PlayerVitals vitals = player_.vitals();
    if (!player_.alive()) {  // mid-defeat: saved back on their feet where they'll wake up
        const RespawnSpot spot = respawnSpot();
        p.position = spot.position;
        p.facing = spot.facing;
        vitals.restore();
    }
    p.cameraYaw = follow_.yaw;
    p.cameraPitch = follow_.pitch;
    p.cameraDistance = follow_.distance;
    p.health = vitals.health;
    p.stamina = vitals.stamina;
    p.mana = vitals.mana;
    p.look = playerAppearance_;
    p.respawn = spawnPoint_;
    p.respawnFacing = spawnFacing_;
    if (lastSettlement_) p.settlement = lastSettlement_->center;
    out.player = p;

    out.inventory = inventory_;
    out.skills = playerSkills_.all();
    out.removedProps = world_.removedProps();
    out.harvestedProps = world_.harvestedProps();
    out.placedProps = world_.placedProps();
    out.gathered = gathering_.gatheredCounts();
    // Chests: the ones whose loot was rolled (opened), and those nothing would place again.
    chests_.forEach([&](const Chest& c) {
        if (c.filled || c.placement.once) out.chests.push_back({c.placement, c.contents, c.filled});
    });
    out.groundItems.assign(groundItems_.items().begin(), groundItems_.items().end());
    // Nothing in between gets lost: the stack held on the mouse in an open window goes back
    // into the inventory (or at the player's feet), and trees still falling drop their loot.
    if (const ItemStack& held = screen_.held(); !held.empty()) {
        const int left = out.inventory.add(items_.db(), held);
        if (left > 0) {
            out.groundItems.push_back(fallingItem(held, left, p.position + Vec3{0.0f, 0.5f, 0.0f}));
        }
    }
    for (const GatherDrop& d : gathering_.pendingDrops()) out.groundItems.push_back(fallingItem(d.item, d.count, d.position));
    // A piece still on the anvil: its inputs are saved back in the inventory.
    for (const ItemStack& in : forging_.inputsInProgress()) {
        const int left = out.inventory.add(items_.db(), in);
        if (left > 0) out.groundItems.push_back(fallingItem(in.item, left, p.position + Vec3{0.0f, 0.5f, 0.0f}));
    }
    out.forgingKnown = forging_.known();
    out.guide = journal_.guide.state();
    out.kills = creatures_.killRecords();
    out.trade = trading_.state(clock_.totalHours());
    out.equipment = equipment_;
}

// Puts a save's state into the running game (at start, or over a game in progress: F9).
// What's under way (windows, attacks, falls, creatures about) stops; creatures and chests
// come back from the world's data, as the save left them.
void RpgApp::restoreGame(const SaveGame& game) {
    if (windowOpen()) closeWindow();
    holdTarget_.reset();
    pendingChest_ = pendingStation_ = 0;
    combat_.reset();
    eating_.cancel();
    interactions_.clear();

    if (game.clock) {
        clock_.setTotalHours(*game.clock);
        prevClockHours_ = *game.clock;
        sky_ = skyAt(clock_.hour(), rainAt(seed_, clock_.totalHours(), weather_), clock_.day());
        villagers_.setHour(clock_.hour());
    }
    // The world's changes (its chunks regenerate with them), then what lies and stands in it.
    world_.restore(game.removedProps, game.harvestedProps, game.placedProps);
    gathering_.restore(game.gathered);
    chests_.clear();
    for (const SavedChest& c : game.chests) chests_.restore(c.placement, c.contents, c.filled);
    groundItems_.clear();
    for (const GroundItem& g : game.groundItems) groundItems_.restore(g);
    creatures_.reset();
    creatures_.restoreKills(game.kills);

    inventory_ = game.inventory;
    equipment_ = game.equipment;  // before the player: their health max and look count it
    playerSkills_.restore(game.skills);
    trading_.restore(game.trade);
    forging_.restore(game.forgingKnown);
    restoreGuide(game.guide);
    if (game.player) {
        const SavedPlayer& p = *game.player;
        PlayerVitals vitals;
        vitals.maxHealth += equipmentStats().health;  // an amulet's
        vitals.health = p.health;
        vitals.stamina = std::clamp(p.stamina, 0.0f, vitals.maxStamina);
        vitals.mana = std::clamp(p.mana, 0.0f, vitals.maxMana);
        Vec3 at = p.position;
        at.y = std::max(at.y, ground_(at.x, at.z));  // never under the ground
        player_.restore(at, p.facing, vitals);
        follow_.yaw = p.cameraYaw;
        follow_.pitch = p.cameraPitch;
        follow_.distance = p.cameraDistance;
        prevFollow_ = follow_;
        setPlayerAppearance(p.look);
        spawnPoint_ = p.respawn;
        spawnFacing_ = p.respawnFacing;
        lastSettlement_ = p.settlement ? settlementAt(seed_, p.settlement->x, p.settlement->y) : nullptr;
        currentSettlement_ = settlementAt(seed_, at.x, at.z);  // already in: no welcome again
    } else {  // a save without the player (an older or hand-made one): where a new game starts
        const Vec3 at = findSpawn(ground_);
        player_.restore(at, 0.0f, PlayerVitals{});
        spawnPoint_ = at;
        spawnFacing_ = 0.0f;
        lastSettlement_ = currentSettlement_ = nullptr;
    }
    hud_.setHealth(player_.vitals().maxHealth, player_.vitals().maxHealth);
    hud_.setHealth(player_.vitals().health, player_.vitals().maxHealth);
}

}  // namespace rpg
