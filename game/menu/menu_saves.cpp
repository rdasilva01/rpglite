// Save slots: RpgApp's side (members declared in rpg_app.h, like game/save/game_state.cpp).
// Where saves go and which one a start continues, quick save and load, autosaves, saving on
// quit, the Save and Load screens' slots and thumbnails, a new game, and switching worlds
// when a save of another seed loads.

#include <algorithm>
#include <cmath>
#include <ctime>

#include "engine/core/file.h"
#include "engine/core/log.h"
#include "engine/gfx/gl.h"
#include "engine/platform/input.h"
#include "engine/platform/paths.h"
#include "engine/platform/screenshot.h"
#include "engine/platform/time.h"
#include "engine/platform/window.h"
#include "game/palette.h"
#include "game/rpg_app.h"

namespace rpg {
namespace {

using engine::Vec3;

double msSince(std::uint64_t startNs) {
    return static_cast<double>(engine::nowNs() - startNs) * 1e-6;
}

std::string savedText(SlotRef ref) {
    switch (ref.kind) {
        case SlotKind::Manual: return "Saved to " + slotTag(ref);
        case SlotKind::Auto: return "Autosaved";
        case SlotKind::Quick: return "Quicksaved";
        case SlotKind::Legacy: break;
    }
    return "Saved";
}

}  // namespace

// Where saves go (the user data directory's saves/, or --save-dir; none in test runs), and
// the save a start continues: the newest slot (of --seed's world, if given), else an older
// version's save of the world. False: a new game.
bool RpgApp::startSaves() {
    std::string dir = options_.saveDir;
    if (dir.empty()) {
        if (options_.testRun) {
            engine::logInfo("saves: off in this test run (the real saves are left alone; --save-dir <dir> loads and "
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
    slots_.configure(dir);
    if (options_.newGame) {
        engine::logInfo("saves: --new-game: no save loaded from %s", slots_.dir().c_str());
        return false;
    }
    menu_.slots = slots_.list();
    menu_.slotsDirty = true;  // the thumbnails aren't loaded yet
    const std::optional<std::uint32_t> seed = options_.seedSet ? std::optional<std::uint32_t>(options_.seed) : std::nullopt;
    const SlotSummary* pick = newestSave(menu_.slots, seed, seed_);
    if (!pick) {
        engine::logInfo("saves: no save in %s%s yet: a new game", slots_.dir().c_str(),
                        seed ? (" of world " + std::to_string(*seed)).c_str() : "");
        return false;
    }
    return loadSlot(pick->ref, true);
}

bool RpgApp::loadSlot(SlotRef ref, bool atStart) {
    if (!slots_.enabled()) {
        hud_.toast("Saving is off in test runs", {}, Pal::Rose);
        return false;
    }
    SaveGame game;
    const SlotStore::LoadResult r = slots_.load(ref, game);
    const std::string tag = slotTag(ref);
    switch (r.status) {
        case SlotStore::Status::Off: return false;
        case SlotStore::Status::None: hud_.toast(tag + " is empty", {}, Pal::Rose); return false;
        case SlotStore::Status::Damaged:
            engine::logError("saves: %s is damaged (%s); kept as %s, and there's no good backup", slots_.path(ref).c_str(),
                             r.error.c_str(), r.asidePath.empty() ? "?" : r.asidePath.c_str());
            hud_.toast(atStart ? "Save damaged: new game" : "Save damaged: not loaded", {}, Pal::Rose);
            menu_.slotsDirty = true;
            return false;
        case SlotStore::Status::Recovered:
            engine::logError("saves: %s is damaged (%s); kept as %s, and its backup loaded", slots_.path(ref).c_str(),
                             r.error.c_str(), r.asidePath.empty() ? "?" : r.asidePath.c_str());
            hud_.toast("Save damaged: backup loaded", {}, Pal::Rose);
            break;
        case SlotStore::Status::Loaded: break;
    }
    const std::uint64_t start = engine::nowNs();
    const bool otherWorld = game.seed != seed_;
    if (otherWorld) switchWorld(game.seed);
    restoreGame(game);
    playSeconds_ = game.info.playSeconds;
    autosaveTicks_ = 0;  // the game is as saved
    newGame_ = false;
    if (ref.kind == SlotKind::Manual) currentSlot_ = ref;
    if (!atStart) {  // at the start, init does this after the start options
        const Vec3 at = player_.body().position;
        world_.preload(at);
        villagers_.update(seed_, at, characters_.db(), ground_);
        creatures_.update(seed_, at, creatureData_.db(), ground_);
    }
    engine::logInfo("saves: loaded %s (%s, world %u%s, %.1f KB): read %.2f ms, parse %.2f ms, restore%s %.2f ms",
                    r.file.c_str(), tag.c_str(), seed_, otherWorld ? ", switched worlds" : "",
                    static_cast<double>(r.bytes) / 1024.0, r.readMs, r.parseMs, atStart ? "" : " and preload",
                    msSince(start));
    if (r.status == SlotStore::Status::Loaded) {
        hud_.toast(ref.kind == SlotKind::Legacy ? std::string("Loaded") : "Loaded " + tag, {}, Pal::Black);
    }
    menu_.slotsDirty = true;
    return true;
}

void RpgApp::saveGame(engine::AppContext& ctx, SlotRef slot, std::string name) {
    autosaveTicks_ = 0;
    if (!slots_.enabled()) {
        hud_.toast("Saving is off in test runs", {}, Pal::Rose);
        return;
    }
    const std::uint64_t start = engine::nowNs();
    SaveGame game;
    captureGame(game);
    game.info.name = name.empty() ? autoSaveName() : std::move(name);
    game.info.savedAt = static_cast<std::int64_t>(std::time(nullptr));
    game.info.playSeconds = playSeconds_;
    captureMs_ = msSince(start);
    const std::uint64_t shotStart = engine::nowNs();
    engine::Image thumbnail = takeThumbnail(ctx);
    engine::logInfo("saves: %s: snapshot %.2f ms, thumbnail %.2f ms", slotTag(slot).c_str(), captureMs_, msSince(shotStart));
    slots_.save(slot, std::move(game), std::move(thumbnail));  // formatted and written on the save thread
    if (slot.kind == SlotKind::Manual) currentSlot_ = slot;
}

// Quick load: the quicksave, or (with none yet) this world's newest save.
void RpgApp::reloadGame() {
    if (!slots_.enabled()) {
        hud_.toast("Saving is off in test runs", {}, Pal::Rose);
        return;
    }
    SlotRef ref = SlotRef::quicksave();
    if (!slots_.exists(ref)) {
        const std::vector<SlotSummary> all = slots_.list();
        const SlotSummary* newest = newestSave(all, seed_, seed_);
        if (!newest) {
            hud_.toast("No save yet", {}, Pal::Rose);
            return;
        }
        ref = newest->ref;
    }
    loadSlot(ref);
}

// Quick save and load (F6 / F9 by default), autosaves every few minutes of play (never while
// defeated), and finished saves say so. Runs first in every World-view tick.
void RpgApp::tickSaves(engine::AppContext& ctx) {
    const auto ticks = [&](float seconds) { return static_cast<int>(std::lround(seconds / ctx.tickSeconds)); };
    playSeconds_ += ctx.tickSeconds;
    if (bindings().pressed(ctx.input, Action::QuickSave)) saveGame(ctx, SlotRef::quicksave());
    const bool reloadNow = options_.reloadAfter > 0.0f && !timers_.reloaded && worldTicks_ >= ticks(options_.reloadAfter);
    if (reloadNow) timers_.reloaded = true;  // --reload-after
    if (bindings().pressed(ctx.input, Action::QuickLoad) || reloadNow) reloadGame();
    if (slots_.enabled() && options_.autosaveSeconds > 0.0f && player_.alive() &&
        ++autosaveTicks_ >= ticks(options_.autosaveSeconds)) {
        saveGame(ctx, SlotRef::autosave());
    }
    pollSaves();
}

void RpgApp::pollSaves() {
    const std::optional<SlotStore::Written> done = slots_.poll();
    if (!done) return;
    if (done->ok) {
        hud_.toast(savedText(done->ref), {}, Pal::Black);
        engine::logInfo("saves: saved %s (%.1f KB): format %.2f ms and write %.2f ms on the save thread",
                        slots_.path(done->ref).c_str(), static_cast<double>(done->bytes) / 1024.0, done->formatMs,
                        done->writeMs);
    } else {
        hud_.toast("Save failed", {}, Pal::Rose);
        engine::logError("saves: saving %s failed: %s", slotTag(done->ref).c_str(), done->error.c_str());
    }
    menu_.slotsDirty = true;
}

// On quit (F10, closing the window, the menu's Save and quit), and at the end of a
// --save-on-exit run: into the autosave slot.
void RpgApp::saveOnExit(engine::AppContext& ctx) {
    if (menu_.settingsDirty) saveSettings();
    if (!slots_.enabled()) {
        if (options_.saveOnExit) engine::logError("saves: --save-on-exit does nothing in a test run without --save-dir");
        return;
    }
    if (!ctx.quitRequested && !options_.saveOnExit) {  // the run ended by itself (--quit-after)
        slots_.flush();
        return;
    }
    saveGame(ctx, SlotRef::autosave());
    slots_.flush();
    if (const std::optional<SlotStore::Written> done = slots_.poll()) {
        if (done->ok) {
            engine::logInfo("saves: saved %s on exit (%.1f KB): snapshot %.2f ms, format %.2f ms, write %.2f ms",
                            slots_.path(done->ref).c_str(), static_cast<double>(done->bytes) / 1024.0, captureMs_,
                            done->formatMs, done->writeMs);
        } else {
            engine::logError("saves: saving on exit failed: %s", done->error.c_str());
        }
    }
}

// Everything that depends on the world's seed, emptied for another world (a save of another
// seed loading, a new game); restoreGame or newGame fills it in again.
void RpgApp::switchWorld(std::uint32_t seed) {
    engine::logInfo("world: switching from seed %u to %u", seed_, seed);
    if (windowOpen()) closeWindow();
    holdTarget_.reset();
    pendingChest_ = pendingStation_ = pendingTrade_ = 0;
    combat_.reset();
    eating_.cancel();
    interactions_.clear();
    gathering_ = Gathering();  // falls under way too: they'd land in the other world
    gathering_.setData(&resources_.db());
    particles_.clear();
    floating_.clear();
    ambient_.reset();
    villagers_.reset();
    villagerView_.clear();
    creatures_.reset();
    creatureView_.clear();
    chests_.clear();
    groundItems_.clear();
    seed_ = seed;
    renderer_.setSeed(seed_);
    world_.reset(seed_, terrainLayers(), &propModels_);
    currentSettlement_.reset();
    lastSettlement_.reset();
    sky_ = skyAt(clock_.hour(), rainAt(seed_, clock_.totalHours(), weather_), clock_.day());
}

// A new game in world `seed`: the start of a fresh world (the morning, the default look, the
// starting kit and the starter chest).
void RpgApp::newGame(std::uint32_t seed) {
    switchWorld(seed);
    SaveGame fresh;
    fresh.seed = seed;
    restoreGame(fresh);  // empties the inventory, skills, wallet, world changes...
    clock_.setTotalHours(kStartHour);
    prevClockHours_ = clock_.totalHours();
    sky_ = skyAt(clock_.hour(), rainAt(seed_, clock_.totalHours(), weather_), clock_.day());
    villagers_.setHour(clock_.hour());
    playerAppearance_ = Appearance{};
    applyPlayerLook();
    buildPlayerModel();
    const Vec3 at = findSpawn(ground_);
    player_.restore(at, 0.0f, PlayerVitals{});
    spawnPoint_ = at;
    spawnFacing_ = 0.0f;
    follow_ = FollowCamera{};
    follow_.distance = settings_.cameraDistance;
    prevFollow_ = follow_;
    world_.preload(at);
    if (const LootTable* kit = items_.loot().find("player_start")) {
        for (const ItemStack& stack : rollLoot(*kit, seed_)) inventory_.add(items_.db(), stack.item, stack.count);
    }
    placeStarterChest();
    newGame_ = true;
    playSeconds_ = 0.0;
    autosaveTicks_ = 0;
    currentSlot_.reset();
    villagers_.update(seed_, at, characters_.db(), ground_);
    creatures_.update(seed_, at, creatureData_.db(), ground_);
    updateSettlement();
    hud_.toast("A new world: seed " + std::to_string(seed_), {}, Pal::Black);
    menu_.slotsDirty = true;
    engine::logInfo("new game: world seed %u", seed_);
}

// A save's name when the player gives none: the settlement they're in, the nearest one, or
// the wilds.
std::string RpgApp::autoSaveName() const {
    if (currentSettlement_) return currentSettlement_->name;
    const Vec3 p = player_.body().position;
    SettlementPtr nearest;
    float best = 1e9f;
    for (const SettlementPtr& s : settlementsNear(seed_, p.x, p.z, 900.0f)) {
        const float d = engine::length(engine::Vec2{p.x, p.z} - s->center);
        if (d < best) best = d, nearest = s;
    }
    return nearest ? "Near " + nearest->name : std::string("The wilds");
}

// The slots as the Save and Load screens show them: headers, who played, thumbnails.
void RpgApp::refreshSlots() {
    menu_.slots = slots_.list();
    std::vector<engine::Rgba8> pixels;
    int layers = 0;
    const int tile = kThumbWidth;  // square layers, the picture at the top
    for (SlotSummary& s : menu_.slots) {
        if (!s.exists || s.damaged) continue;
        const RaceDef* race = characters_.db().race(s.race);
        const OutfitDef* outfit = characters_.db().outfit(s.outfit);
        s.who = (race ? race->name : s.race) + (outfit ? " " + outfit->name : std::string());
        engine::Image picture = engine::loadPng(slots_.thumbnailPath(s.ref));
        if (picture.empty()) continue;
        if (picture.width != kThumbWidth || picture.height != kThumbHeight) picture = thumbnailOf(picture);
        pixels.resize(static_cast<std::size_t>((layers + 1) * tile * tile), engine::Rgba8{0, 0, 0, 0});
        for (int y = 0; y < kThumbHeight; ++y) {
            for (int x = 0; x < kThumbWidth; ++x) {
                pixels[static_cast<std::size_t>((layers * tile + y) * tile + x)] = picture.at(x, y);
            }
        }
        s.thumbLayer = layers++;
    }
    if (layers > 0) {
        menu_.thumbs.upload(tile, layers, pixels.data(), engine::TextureFilter::Pixel);
    } else {
        menu_.thumbs.destroy();
    }
    menu_.slotsDirty = false;
}

// A thumbnail of the game now: the menu's frozen moment, or the world rendered without its
// UI and read back (a few ms: saves only).
engine::Image RpgApp::takeThumbnail(engine::AppContext& ctx) {
    if (menu_.isOpen() && !menu_.shot.empty()) return menu_.shot;
    const int w = ctx.window.pixelWidth(), h = ctx.window.pixelHeight();
    if (view_ != View::World || ctx.window.minimized() || w <= 0 || h <= 0) return {};
    const std::string status = ctx.status;
    gl::Viewport(0, 0, w, h);
    hideWorldUi_ = true;
    renderWorld(ctx, menu_.isOpen() ? menu_.alpha : 1.0f);
    hideWorldUi_ = false;
    ctx.status = status;
    return thumbnailOf(engine::readFrame(w, h));
}

}  // namespace rpg
