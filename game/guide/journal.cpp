// RpgApp's side of the Guide and the character editor (like game/start_options.cpp and
// game/save/game_state.cpp, these are RpgApp members): opening them, the pause while one is
// open, watching the game for what the Guide unlocks, drawing them.

#include <algorithm>
#include <array>
#include <cmath>

#include "engine/core/log.h"
#include "engine/platform/input.h"
#include "engine/platform/time.h"
#include "engine/platform/window.h"
#include "game/rpg_app.h"
#include "game/ui/ui_style.h"

namespace rpg {
namespace {

constexpr const char* kGuidePath = RPGLITE_ASSET_DIR "/data/guide.txt";
constexpr float kCycleSeconds = 1.6f;  // --ui character:cycle: a race this long
constexpr double kNightHour = 21.0;
constexpr double kDawnHour = 6.0;
constexpr float kRainShows = 0.3f;     // rain this strong counts as rain
constexpr int kSlowTicks = 10;         // the slower checks: six times a second
constexpr std::array<std::string_view, 6> kWindowNames = {"inventory", "chest", "crafting", "trade", "skills", "forge"};

// The clock went past `hour` (of some day) between `before` and `now` (total hours).
bool crossed(double before, double now, double hour) {
    return std::floor((now - hour) / 24.0) > std::floor((before - hour) / 24.0);
}

bool sameLook(const Appearance& a, const Appearance& b) {
    return a.race == b.race && a.outfit == b.outfit && a.hairStyle == b.hairStyle && a.hairColor == b.hairColor &&
           a.skin == b.skin && a.eyes == b.eyes && a.features == b.features && a.variation == b.variation;
}

}  // namespace

bool RpgApp::loadGuide() {
    if (!journal_.data.load(kGuidePath)) return false;  // the previous data stays
    for (const GuideEntry& e : journal_.data.db().entries()) {
        if (!e.icon.empty() && !items_.db().find(e.icon)) {
            engine::logError("%s: entry '%s' has icon '%s', which isn't in data/items.txt", kGuidePath, e.id.c_str(),
                             e.icon.c_str());
        }
    }
    journal_.watch = {};  // entries new to the data unlock quietly from what the game shows
    return true;
}

void RpgApp::openGuide(std::string_view entry) {
    if (view_ != View::World) return;
    if (windowOpen()) closeWindow();
    journal_.screen.open(journal_.data.db(), journal_.guide, entry);
}

void RpgApp::openCharacterEditor() {
    if (view_ != View::World) return;
    if (windowOpen()) closeWindow();
    journal_.editor.open(characters_.db(), playerAppearance_);
    journal_.cycleTimer = 0.0f;
}

bool RpgApp::guideUnread() const {
    return journal_.guide.anyUnread(journal_.data.db());
}

void RpgApp::closeJournal() {
    journal_.screen.close();
    journal_.editor.close();  // without Apply: the look stays as it was
}

void RpgApp::restoreGuide(const GuideState& state) {
    journal_.guide.restore(state);
    journal_.watch = {};  // the restored game is the new baseline (what it shows unlocks quietly)
}

void RpgApp::noteGuide(const GuideEvent& event, bool quiet) {
    for (const GuideEntry* e : journal_.guide.notify(journal_.data.db(), event)) {
        engine::logInfo("guide: unlocked '%s' (%s %s)", e->id.c_str(), std::string(guideEventName(event.kind)).c_str(),
                        event.subject.c_str());
        if (!quiet) hud_.toast("Guide: " + e->title, e->icon, Pal::Denim);
    }
}

// The start options that act on the Guide and the editor (--guide-unlock, --ui character:<race>),
// once, before the first look: from the first World tick (tickJournal), or from the pause menu's
// when the game starts in it (--ui pause), so its Guide button shows the dot.
void RpgApp::startJournal() {
    if (journal_.started) return;
    journal_.started = true;
    const GuideDb& db = journal_.data.db();
    for (std::size_t start = 0; start < options_.guideUnlock.size();) {
        std::size_t end = options_.guideUnlock.find(',', start);
        if (end == std::string::npos) end = options_.guideUnlock.size();
        const std::string id = options_.guideUnlock.substr(start, end - start);
        start = end + 1;
        if (id == "all") {
            for (const GuideEntry& e : db.entries()) journal_.guide.unlock(e.id);
        } else if (db.find(id)) {
            journal_.guide.unlock(id);
        } else {
            engine::logError("--guide-unlock: no entry '%s' in data/guide.txt", id.c_str());
        }
    }
    const std::string& race = options_.characterUi;
    if (journal_.editor.isOpen() && !race.empty() && race != "cycle") {
        if (characters_.db().race(race)) {
            Appearance look = journal_.editor.look();
            look.race = race;
            journal_.editor.setLook(characters_.db(), conformLook(characters_.db(), look, true));
        } else {
            engine::logError("--ui character: no race '%s' in data/characters.txt", race.c_str());
        }
    }
}

// Every World-view tick, before the world's (and instead of the pause menu's while one of them
// is open over it): their keys, then (while the Guide or the editor is open) their input instead
// of the world's tick.
bool RpgApp::tickJournal(engine::AppContext& ctx) {
    const engine::Input& input = ctx.input;
    const auto dt = static_cast<float>(ctx.tickSeconds);
    startJournal();
    const std::uint64_t watchStart = engine::nowNs();
    watchGuide();
    journal_.watchNs += static_cast<double>(engine::nowNs() - watchStart);
    ++journal_.watchTicks;

    // Their keys (bindable: Action::Guide, J; Action::Character, L), besides the pause menu's buttons.
    if (!windowOpen() && !menuOpen() && !freeCamera_ && player_.alive()) {
        if (bindings().pressed(input, Action::Guide)) {
            openGuide();
        } else if (bindings().pressed(input, Action::Character)) {
            openCharacterEditor();
        }
        if (journal_.open()) {  // the key that opened it doesn't also close it
            syncCursor(ctx);
            return true;
        }
    }
    if (!journal_.open()) return false;

    // Paused: the world holds still (as with --freeze-after); only these windows run.
    prevTime_ = time_;
    prevClockHours_ = clock_.totalHours();
    const float density = ctx.window.pixelDensity();
    const ui::Canvas canvas = ui::Canvas::forWindow(ctx.window.pixelWidth(), ctx.window.pixelHeight());
    const engine::Vec2 mouse{input.mouseX() * density, input.mouseY() * density};
    if (journal_.screen.isOpen()) {
        const GuideScreen::Context c{journal_.data.db(), journal_.guide, items_, canvas, mouse,
                                     bindings().pressed(input, Action::Guide)};
        if (journal_.screen.handleInput(input, c)) closeJournal();
    } else if (journal_.editor.isOpen()) {
        const CharacterDb& db = characters_.db();
        const CharacterEditor::Context c{db, canvas, mouse, &materials_.textures(),
                                         [this](std::string_view name) { return materials_.layerOf(name); },
                                         bindings().pressed(input, Action::Character)};
        switch (journal_.editor.handleInput(input, c)) {
            case CharacterEditor::Action::Apply: {
                const Appearance look = journal_.editor.look();
                closeJournal();
                if (!sameLook(look, playerAppearance_)) {
                    setPlayerAppearance(look);  // equipment (Appearance::equipment) comes along untouched
                    hud_.toast("A new look!", {}, Pal::Black);
                }
                break;
            }
            case CharacterEditor::Action::Cancel: closeJournal(); break;
            case CharacterEditor::Action::None: break;
        }
        if (journal_.editor.isOpen() && options_.characterUi == "cycle") {  // a clip of every race
            journal_.cycleTimer += dt;
            if (journal_.cycleTimer >= kCycleSeconds) {
                journal_.cycleTimer -= kCycleSeconds;
                journal_.editor.step(db, 0, 1);
            }
        }
        journal_.editor.tick(dt);
    }
    syncCursor(ctx);
    return true;
}

// What changed since the last tick, told to the Guide. The first look after a start, a load
// or a reload only takes a snapshot: what the game already shows unlocks quietly.
void RpgApp::watchGuide() {
    GuideWatch& w = journal_.watch;
    const bool quiet = !w.synced;
    const auto note = [&](GuideEvent e) { noteGuide(e, quiet); };
    if (quiet) note({GuideEventKind::Start, {}, {}});

    // What changes slowly (or stays a while: bodies lie for seconds, talks last) is looked at
    // a few times a second; edges that pass quickly (rolls, finishers) every tick.
    const bool slow = quiet || ++w.ticks % kSlowTicks == 0;
    // Items: more of one than before was obtained (picked up, given, crafted, bought...).
    if (slow) {
        std::unordered_map<std::string, int>& items = w.nextItems;
        items.clear();
        for (const ItemStack& s : inventory_.slots.slots()) {
            if (!s.empty()) items[s.item] += s.count;
        }
        for (const auto& [id, n] : items) {
            const auto before = w.items.find(id);
            const int had = before == w.items.end() ? 0 : before->second;
            if (n <= had) continue;
            int quality = kMinQuality;
            for (const ItemStack& s : inventory_.slots.slots()) {
                if (s.item == id) quality = std::max(quality, s.quality);
            }
            const ItemDef* def = items_.db().find(id);
            GuideEvent e{GuideEventKind::Obtain, id, def ? std::string(categoryName(def->category)) : std::string(), quality,
                         n - had};
            if (def) e.also = std::string(weaponClassName(def->weapon));
            note(e);
        }
        std::swap(w.items, items);
    }
    // The item in hand.
    if (const ItemStack& hand = inventory_.selectedStack(); hand.item != w.hand) {
        if (!hand.empty()) {
            const ItemDef* def = items_.db().find(hand.item);
            GuideEvent e{GuideEventKind::Hold, hand.item, def ? std::string(categoryName(def->category)) : std::string()};
            if (def) e.also = std::string(weaponClassName(def->weapon));
            note(e);
        }
        w.hand = hand.empty() ? std::string() : hand.item;
    }
    // Armor and accessories put on (game/equipment): a slot holding something new.
    w.worn.resize(static_cast<std::size_t>(kEquipSlots));
    for (int i = 0; i < kEquipSlots; ++i) {
        const ItemStack& s = equipment_.slots[i];
        std::string& had = w.worn[static_cast<std::size_t>(i)];
        if (s.empty() ? had.empty() : had == s.item) continue;
        if (!s.empty()) {
            const auto slot = static_cast<EquipSlot>(i);
            GuideEvent e{GuideEventKind::Equip, s.item, std::string(equipSlotName(slot)), s.quality};
            e.also = isAccessory(slot) ? "accessory" : "armor";
            note(e);
        }
        had = s.empty() ? std::string() : s.item;
    }
    // Skill levels.
    for (const SkillDef& def : skills_.db().skills()) {
        if (!slow) break;
        const int level = playerSkills_.level(skills_.db(), def.id);
        int& had = w.skills[def.id];
        if (level > had) note({GuideEventKind::Skill, def.id, guideSubject(def.group), level});
        had = level;
    }
    // Forging: techniques known (they only grow), pieces finished.
    if (forging_.known().size() != w.known.size()) {
        for (const std::string& id : forging_.known()) {
            if (w.known.contains(id)) continue;
            const TechniqueDef* t = forging_.db().technique(id);
            note({GuideEventKind::Learn, id, t && t->rank >= 3 ? "book" : "trick"});
        }
        w.known = forging_.known();
    }
    const bool forged = forging_.outcome().has_value();
    if (forged && !w.forged) {
        const ItemStack& made = forging_.outcome()->made;
        const ItemDef* def = items_.db().find(made.item);
        // Weapons and tools answer to their class, armor to its slot (and all to "armor").
        const bool armor = def && def->weapon == WeaponClass::None && def->equip.wearable();
        GuideEvent e{GuideEventKind::Forge, made.item,
                     armor ? std::string(equipSlotName(*def->equip.slot))
                           : (def ? std::string(weaponClassName(def->weapon)) : std::string()),
                     made.quality};
        if (def) e.also = std::string(categoryName(def->category));
        note(e);
    }
    w.forged = forged;
    // Stations the player set down.
    if (world_.placedProps().size() != w.placed.size()) {
        std::unordered_set<std::uint64_t> placed;
        for (const auto& [id, prop] : world_.placedProps()) {
            placed.insert(id);
            if (w.placed.contains(id)) continue;
            if (const std::optional<Station> station = stationOfProp(prop.kind)) {
                note({GuideEventKind::Place, std::string(stationId(*station))});
            }
        }
        w.placed = std::move(placed);
    }
    // Fighting: finishers, rolls, guards, defeat.
    const ComboView combo = combat_.combo();
    if (!combo.finisher.empty() && combo.finisherAge < w.finisherAge) {
        const ItemDef* hand = handItem();
        const bool weapon = hand && hand->weapon != WeaponClass::None;
        note({GuideEventKind::Finisher, guideSubject(combo.finisher),
              weapon ? std::string(weaponClassName(hand->weapon)) : std::string("unarmed")});
    }
    w.finisherAge = combo.finisherAge;
    const bool dodging = combat_.runner().dodging(), guarding = combat_.guarding();
    if (dodging && !w.dodging) note({GuideEventKind::Dodge});
    if (guarding && !w.guarding) note({GuideEventKind::Guard});
    w.dodging = dodging;
    w.guarding = guarding;
    if (!player_.alive() && w.alive_) note({GuideEventKind::Defeat});
    w.alive_ = player_.alive();
    // Creatures that were alive and now lie dead were killed (those gone from view weren't).
    if (slow) {
        std::unordered_map<std::uint64_t, int>& alive = w.nextAlive;
        alive.clear();
        for (const auto& c : creatures_.all()) {
            if (c->alive()) alive.emplace(c->id, c->species);
        }
        const auto defs = creatureData_.db().species();
        for (const auto& [id, species] : w.alive) {
            if (alive.contains(id)) continue;
            const Creature* c = creatures_.find(id);
            if (!c || c->alive() || species < 0 || species >= static_cast<int>(defs.size())) continue;
            const CreatureDef& def = defs[static_cast<std::size_t>(species)];
            note({GuideEventKind::Kill, def.id, def.kind == CreatureKind::Monster ? "monster" : "animal"});
        }
        std::swap(w.alive, alive);
    }
    // Settlements and their people.
    const std::uint64_t here = currentSettlement_ ? currentSettlement_->id : 0;
    if (here != 0 && here != w.settlement) {
        note({GuideEventKind::Enter, std::string(settlementKindName(currentSettlement_->kind)),
              guideSubject(currentSettlement_->name)});
    }
    w.settlement = here;
    if (slow) {
        std::unordered_set<std::uint64_t>& talking = w.nextTalking;
        talking.clear();
        for (const auto& v : villagers_.all()) {
            if (!v->talking()) continue;
            talking.insert(v->resident.id);
            if (!w.talking.contains(v->resident.id)) note({GuideEventKind::Talk, v->resident.role});
        }
        std::swap(w.talking, talking);
    }
    // Meals, coins and trades.
    if (meals_ != w.meals) {
        const ItemDef* food = items_.db().find(eating_.item());
        if (!quiet) note({GuideEventKind::Eat, eating_.item(), food ? std::string(categoryName(food->category)) : std::string()});
        w.meals = meals_;
    }
    if (const int coins = trading_.coins(); coins != w.coins) {
        if (!quiet && screen_.mode() == InventoryScreen::Mode::Trade) {
            note({GuideEventKind::Trade, coins < w.coins ? "buy" : "sell"});
        }
        note({GuideEventKind::Coins, {}, {}, coins});
        w.coins = coins;
    }
    // Windows opened.
    int windows = 0;
    switch (screen_.mode()) {
        case InventoryScreen::Mode::Inventory: windows |= 1; break;
        case InventoryScreen::Mode::Chest: windows |= 2; break;
        case InventoryScreen::Mode::Crafting: windows |= 4; break;
        case InventoryScreen::Mode::Trade: windows |= 8; break;
        case InventoryScreen::Mode::Closed: break;
    }
    if (skillsScreen_.isOpen()) windows |= 16;
    if (forgeScreen_.isOpen()) windows |= 32;
    for (std::size_t i = 0; i < kWindowNames.size(); ++i) {
        const int bit = 1 << i;
        if ((windows & bit) && !(w.windows & bit)) note({GuideEventKind::Open, std::string(kWindowNames[i])});
    }
    w.windows = windows;
    // The day: night falling, dawn, rain.
    const double hours = clock_.totalHours();
    if (quiet) {
        if (const float hour = clock_.hour(); hour >= kNightHour || hour < kDawnHour) note({GuideEventKind::Night});
    } else {
        if (crossed(w.hours, hours, kNightHour)) note({GuideEventKind::Night});
        if (crossed(w.hours, hours, kDawnHour)) note({GuideEventKind::Dawn});
    }
    w.hours = hours;
    const bool raining = rainAt(seed_, hours, weather_) > kRainShows;
    if (raining && !w.raining) note({GuideEventKind::Rain});
    w.raining = raining;
    w.synced = true;
}

// --- drawing -------------------------------------------------------------------------------------

void RpgApp::drawJournal(engine::AppContext& ctx, engine::UiBatch& batch, const ui::Canvas& canvas) {
    const float density = ctx.window.pixelDensity();
    const engine::Vec2 mouse{ctx.input.mouseX() * density, ctx.input.mouseY() * density};
    // The paused world, dimmed.
    batch.rect({0.0f, 0.0f, static_cast<float>(canvas.pixelWidth), static_cast<float>(canvas.pixelHeight)},
               ui::rgba(Pal::Black, 0.35f));
    if (journal_.screen.isOpen()) {
        const std::string key = bindings().label(Action::Guide);
        journal_.screen.draw(batch, {journal_.data.db(), journal_.guide, items_, canvas, mouse, false, key});
    } else if (journal_.editor.isOpen()) {
        journal_.editor.drawPanel(batch, {characters_.db(), canvas, mouse, &materials_.textures(),
                                          [this](std::string_view name) { return materials_.layerOf(name); }});
    }
}

// After the UI: the figure on the editor's stage, then the words over it.
void RpgApp::renderEditorPreview(engine::AppContext& ctx) {
    const int width = ctx.window.pixelWidth(), height = ctx.window.pixelHeight();
    const float density = ctx.window.pixelDensity();
    const CharacterEditor::Context c{characters_.db(), ui::Canvas::forWindow(width, height),
                                     {ctx.input.mouseX() * density, ctx.input.mouseY() * density}, &materials_.textures(),
                                     [this](std::string_view name) { return materials_.layerOf(name); }};
    const LightingSettings lighting = defaultLighting(linearLighting_);
    journal_.editor.drawPreview(renderer_.characters(), c, lighting, journal_.alpha);
    ui_.begin();
    journal_.editor.drawOverlay(ui_.batch(), c);
    ui_.render(width, height);
}

}  // namespace rpg
