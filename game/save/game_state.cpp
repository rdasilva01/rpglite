// Saving and loading the game: RpgApp's side (its members declared in rpg_app.h). The
// running game is copied into a plain SaveGame (captureGame) and put back from one
// (restoreGame); GameSaves does the file and the worker thread, save_game.cpp the format.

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

double msSince(std::uint64_t startNs) {
    return static_cast<double>(engine::nowNs() - startNs) * 1e-6;
}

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

// Where saves go (the user data directory, or --save-dir; none in test runs), and this
// world's save loaded. False: a new game.
bool RpgApp::startSaves() {
    std::string dir = options_.saveDir;
    if (dir.empty()) {
        if (options_.testRun) {
            engine::logInfo("saves: off in this test run (the real save is left alone; --save-dir <dir> loads and "
                            "saves there)");
            return false;
        }
        const std::string user = engine::userDataDir("", "rpglite");
        if (user.empty()) {
            engine::logError("saves: off (no user data directory)");
            return false;
        }
        dir = user + "saves";
    }
    saves_.configure(dir, seed_);
    if (options_.newGame) {
        engine::logInfo("saves: --new-game: %s isn't loaded (the next save replaces it, the old one becomes .bak)",
                        saves_.path().c_str());
        return false;
    }
    SaveGame game;
    const GameSaves::LoadResult r = saves_.load(game);
    switch (r.status) {
        case GameSaves::Status::Off: return false;
        case GameSaves::Status::None:
            engine::logInfo("saves: no save at %s yet: a new game", saves_.path().c_str());
            return false;
        case GameSaves::Status::Damaged:
            engine::logError("saves: %s is damaged (%s); kept as %s, and there's no good backup: a new game",
                             saves_.path().c_str(), r.error.c_str(), r.asidePath.empty() ? "?" : r.asidePath.c_str());
            hud_.toast("Save damaged: new game", {}, Pal::Rose);
            return false;
        case GameSaves::Status::Recovered:
            engine::logError("saves: %s is damaged (%s); kept as %s, and its backup loaded", saves_.path().c_str(),
                             r.error.c_str(), r.asidePath.empty() ? "?" : r.asidePath.c_str());
            hud_.toast("Save damaged: backup loaded", {}, Pal::Rose);
            break;
        case GameSaves::Status::Loaded: break;
    }
    const std::uint64_t start = engine::nowNs();
    restoreGame(game);
    engine::logInfo("saves: loaded %s (%.1f KB): read %.2f ms, parse %.2f ms, restore %.2f ms", r.file.c_str(),
                    static_cast<double>(r.bytes) / 1024.0, r.readMs, r.parseMs, msSince(start));
    if (r.status == GameSaves::Status::Loaded) hud_.toast("Loaded", {}, Pal::Black);
    newGame_ = false;
    return true;
}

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

void RpgApp::saveGame() {
    autosaveTicks_ = 0;
    if (!saves_.enabled()) {
        hud_.toast("Saving is off in test runs", {}, Pal::Rose);
        return;
    }
    const std::uint64_t start = engine::nowNs();
    SaveGame game;
    captureGame(game);
    captureMs_ = msSince(start);
    saves_.save(std::move(game));  // formatted and written on the save thread
}

void RpgApp::reloadGame() {
    if (!saves_.enabled()) {
        hud_.toast("Saving is off in test runs", {}, Pal::Rose);
        return;
    }
    SaveGame game;
    const GameSaves::LoadResult r = saves_.load(game);  // waits for a save in flight
    switch (r.status) {
        case GameSaves::Status::Off: return;
        case GameSaves::Status::None: hud_.toast("No save yet", {}, Pal::Rose); return;
        case GameSaves::Status::Damaged:
            engine::logError("saves: %s is damaged (%s); kept as %s, and there's no good backup", saves_.path().c_str(),
                             r.error.c_str(), r.asidePath.empty() ? "?" : r.asidePath.c_str());
            hud_.toast("Save damaged: not loaded", {}, Pal::Rose);
            return;
        case GameSaves::Status::Recovered: hud_.toast("Save damaged: backup loaded", {}, Pal::Rose); break;
        case GameSaves::Status::Loaded: break;
    }
    const std::uint64_t start = engine::nowNs();
    restoreGame(game);
    autosaveTicks_ = 0;  // the game is as saved
    const Vec3 at = player_.body().position;
    world_.preload(at);
    villagers_.update(seed_, at, characters_.db(), ground_);
    creatures_.update(seed_, at, creatureData_.db(), ground_);
    engine::logInfo("saves: reloaded %s (%.1f KB): read %.2f ms, parse %.2f ms, restore and preload %.2f ms",
                    r.file.c_str(), static_cast<double>(r.bytes) / 1024.0, r.readMs, r.parseMs, msSince(start));
    if (r.status == GameSaves::Status::Loaded) hud_.toast("Loaded", {}, Pal::Black);
}

// F6 saves, F9 goes back to the last save, autosaves every few minutes of play (never
// while defeated), and finished saves say so. Runs first in every World-view tick.
void RpgApp::tickSaves(engine::AppContext& ctx) {
    using engine::Key;
    const auto ticks = [&](float seconds) { return static_cast<int>(std::lround(seconds / ctx.tickSeconds)); };
    if (ctx.input.pressed(Key::F6)) saveGame();
    const bool reloadNow = options_.reloadAfter > 0.0f && !timers_.reloaded && worldTicks_ >= ticks(options_.reloadAfter);
    if (reloadNow) timers_.reloaded = true;  // --reload-after
    if (ctx.input.pressed(Key::F9) || reloadNow) reloadGame();
    if (saves_.enabled() && options_.autosaveSeconds > 0.0f && player_.alive() &&
        ++autosaveTicks_ >= ticks(options_.autosaveSeconds)) {
        saveGame();
    }
    if (const std::optional<GameSaves::Written> done = saves_.poll()) {
        if (done->ok) {
            hud_.toast("Saved", {}, Pal::Black);
            engine::logInfo("saves: saved %s (%.1f KB): snapshot %.2f ms on the main thread; format %.2f ms and write "
                            "%.2f ms on the save thread",
                            saves_.path().c_str(), static_cast<double>(done->bytes) / 1024.0, captureMs_, done->formatMs,
                            done->writeMs);
        } else {
            hud_.toast("Save failed", {}, Pal::Rose);
            engine::logError("saves: saving failed: %s", done->error.c_str());
        }
    }
}

// On quit (F10, closing the window), and at the end of a --save-on-exit run.
void RpgApp::saveOnExit(const engine::AppContext& ctx) {
    if (!saves_.enabled()) {
        if (options_.saveOnExit) engine::logError("saves: --save-on-exit does nothing in a test run without --save-dir");
        return;
    }
    if (!ctx.quitRequested && !options_.saveOnExit) {  // the run ended by itself (--quit-after)
        saves_.flush();
        return;
    }
    saveGame();
    saves_.flush();
    if (const std::optional<GameSaves::Written> done = saves_.poll()) {
        if (done->ok) {
            engine::logInfo("saves: saved %s on exit (%.1f KB): snapshot %.2f ms, format %.2f ms, write %.2f ms",
                            saves_.path().c_str(), static_cast<double>(done->bytes) / 1024.0, captureMs_, done->formatMs,
                            done->writeMs);
        } else {
            engine::logError("saves: saving on exit failed: %s", done->error.c_str());
        }
    }
}

}  // namespace rpg
