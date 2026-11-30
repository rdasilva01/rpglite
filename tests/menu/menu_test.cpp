#include <doctest/doctest.h>

#include <chrono>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

#include "engine/core/file.h"
#include "engine/gfx/image.h"
#include "engine/platform/input.h"
#include "game/menu/options_screen.h"
#include "game/menu/pause_menu.h"
#include "game/menu/save_screen.h"
#include "game/menu/save_slots.h"
#include "game/menu/settings.h"
#include "game/save/save_game.h"

using namespace rpg;
namespace fs = std::filesystem;

namespace {

// A scratch directory for file tests, removed afterwards.
struct ScratchDir {
    fs::path path;
    explicit ScratchDir(const char* name) {
        const auto stamp = std::chrono::steady_clock::now().time_since_epoch().count();
        path = fs::temp_directory_path() / ("rpglite_menu_" + std::string(name) + "_" + std::to_string(stamp));
        fs::remove_all(path);
        fs::create_directories(path);
    }
    ~ScratchDir() {
        std::error_code ec;
        fs::remove_all(path, ec);
    }
    std::string dir() const {
        const std::u8string s = path.u8string();
        return {s.begin(), s.end()};
    }
};

SaveGame sampleGame(std::uint32_t seed, std::string name, std::int64_t savedAt) {
    SaveGame g;
    g.seed = seed;
    g.clock = 24.0 * 2 + 14.5;  // day 3, 14:30
    g.info = {std::move(name), savedAt, 3725.0};
    SavedPlayer p;
    p.look.race = "elf";
    p.look.outfit = "mage";
    g.player = p;
    g.inventory.add(ItemDb{}, "stick", 3);
    return g;
}

}  // namespace

// --- settings -----------------------------------------------------------------------------------------

TEST_CASE("settings: format and parse round-trip, controls included") {
    GameSettings s;
    s.mouseSensitivity = 140;
    s.invertY = true;
    s.cameraDistance = 6.5f;
    s.alwaysRun = true;
    s.damageNumbers = false;
    s.shiftHint = false;
    s.pauseOnFocusLoss = false;
    s.autosaveMinutes = 10;
    s.fullscreen = true;
    s.vsync = false;
    s.uiScale = 2;
    s.cursorSize = 4;
    s.toasts = false;
    s.largePrompts = true;
    s.healthBars = false;
    s.itemNames = false;
    s.bindings.rebind(Action::Jump, 0, Binding::key(engine::Key::E), Bindings::Resolve::Swap);
    GameSettings read;
    std::vector<std::string> errors;
    REQUIRE(parseSettings(formatSettings(s), read, errors));
    CHECK(errors.empty());
    CHECK(read == s);
    CHECK(formatSettings(read) == formatSettings(s));
}

TEST_CASE("settings: unknown keys are skipped, bad lines keep their defaults, odd values are clamped") {
    const std::string text = "rpglite-settings 1\n"
                             "# a comment\n"
                             "mouse_sensitivity 9000\n"
                             "invert_y maybe\n"
                             "a_newer_games_setting 7\n"
                             "camera_distance 1\n"
                             "bind jump G\n"
                             "bind jump Flurb\n";
    GameSettings s;
    std::vector<std::string> errors;
    REQUIRE(parseSettings(text, s, errors));
    CHECK(errors.size() == 2);  // invert_y and the unknown key name
    CHECK(s.mouseSensitivity == 300);
    CHECK_FALSE(s.invertY);
    CHECK(s.cameraDistance == doctest::Approx(2.5f));
    CHECK(s.bindings.get(Action::Jump, 0) == Binding::key(engine::Key::G));
    GameSettings untouched;
    CHECK_FALSE(parseSettings("not settings\n", untouched, errors));
}

TEST_CASE("settings: every tab's rows step within their range and show a value") {
    for (int t = 0; t < static_cast<int>(OptionsTab::Count); ++t) {
        const auto tab = static_cast<OptionsTab>(t);
        CHECK_FALSE(tabName(tab).empty());
        for (const Setting row : settingsOn(tab)) {
            GameSettings s;
            CHECK_FALSE(settingLabel(row).empty());
            CHECK_FALSE(settingHelp(row).empty());
            const std::string first = settingValue(s, row, 3);
            CHECK_FALSE(first.empty());
            for (int i = 0; i < 40; ++i) stepSetting(s, row, +1, 3);
            for (int i = 0; i < 40; ++i) stepSetting(s, row, -1, 3);
            CHECK_FALSE(settingValue(s, row, 3).empty());
            resetTab(s, tab);
            CHECK(settingValue(s, row, 3) == first);
        }
    }
    GameSettings s;
    CHECK(settingValue(s, Setting::UiScale, 3) == "Auto (3x)");
    CHECK(stepSetting(s, Setting::UiScale, +1, 3));
    CHECK(settingValue(s, Setting::UiScale, 3) == "1x");
    s.uiScale = 3;
    CHECK_FALSE(stepSetting(s, Setting::UiScale, +1, 3));  // no bigger than fits
    CHECK(settingValue(s, Setting::Autosave, 3) == "Every 3 min");
    CHECK(stepSetting(s, Setting::Autosave, -1, 3));
    CHECK(stepSetting(s, Setting::Autosave, -1, 3));
    CHECK(settingValue(s, Setting::Autosave, 3) == "Off");
    CHECK(settingValue(s, Setting::MouseSensitivity, 3) == "100%");
    CHECK(stepSetting(s, Setting::InvertY, -1, 3));
    CHECK(s.invertY);
    s.bindings.clear(Action::Jump, 0);
    resetTab(s, OptionsTab::Controls);
    CHECK(s.bindings == Bindings::defaults());
}

// --- layouts --------------------------------------------------------------------------------------------

TEST_CASE("menu: the pause menu, options and save screens fit the smallest screen and every scale") {
    for (const auto [w, h] : {std::pair{1280, 720}, {1600, 900}, {1920, 1080}, {2560, 1440}, {1024, 768}, {800, 600}}) {
        const ui::Canvas c = ui::Canvas::forWindow(w, h);
        const engine::UiRect screen{0.0f, 0.0f, static_cast<float>(w), static_cast<float>(h)};
        const auto inside = [&](engine::UiRect r) {
            return r.x >= screen.x && r.y >= screen.y && r.right() <= screen.right() && r.bottom() <= screen.bottom();
        };
        const PauseMenu::Layout p = PauseMenu::layout(c);
        CHECK(inside(p.panel));
        for (const engine::UiRect& b : p.buttons) CHECK(b.bottom() <= p.panel.bottom());
        CHECK(p.hintY + c.px(9.0f) <= p.panel.bottom());
        // The Guide button's unread dot: inside it, clear of its centered label.
        const engine::UiRect guide = p.buttons[static_cast<std::size_t>(PauseMenu::Item::Guide)];
        const engine::UiRect dot = PauseMenu::guideDot(c, p);
        CHECK(dot.x >= guide.x);
        CHECK(dot.right() <= guide.right());
        CHECK(dot.y >= guide.y);
        CHECK(dot.bottom() <= guide.bottom());
        CHECK(dot.x > guide.x + guide.w * 0.5f + c.px(20.0f));

        const OptionsScreen::Layout o = OptionsScreen::layout(c);
        CHECK(inside(o.panel));
        CHECK(o.visibleRows >= static_cast<int>(settingsOn(OptionsTab::Gameplay).size()));  // only Controls scrolls
        CHECK(o.body.bottom() <= o.help.y);
        CHECK(o.help.bottom() <= o.back.y);
        CHECK(o.reset.right() < o.back.x);

        for (const auto mode : {SaveScreen::Mode::Save, SaveScreen::Mode::Load}) {
            const SaveScreen::Layout s = SaveScreen::layout(c, mode);
            CHECK(inside(s.panel));
            CHECK(s.visibleRows >= 2);
            CHECK(s.grid.bottom() <= s.help.y);
            const engine::UiRect card = SaveScreen::cardRect(s, c, 0, 0);
            CHECK(card.w >= c.px(180.0f));  // room for the thumbnail and the text
        }
    }
}

TEST_CASE("menu: the pause menu moves with the arrows and chooses with Enter; Esc resumes") {
    PauseMenu menu;
    menu.reset();
    const ui::Canvas c = ui::Canvas::forWindow(1600, 900);
    engine::Input input;
    input.setKey(engine::Key::Down, true);
    CHECK_FALSE(menu.handleInput(input, c, {0.0f, 0.0f}));
    CHECK(menu.focus() == PauseMenu::Item::Guide);
    input.endTick();
    input.setKey(engine::Key::Down, false);
    input.setKey(engine::Key::Up, true);
    menu.handleInput(input, c, {0.0f, 0.0f});
    input.setKey(engine::Key::Up, false);
    input.endTick();
    input.setKey(engine::Key::Up, true);
    menu.handleInput(input, c, {0.0f, 0.0f});  // wraps around to the last
    CHECK(menu.focus() == PauseMenu::Item::Quit);
    input.setKey(engine::Key::Up, false);
    input.endTick();
    input.setKey(engine::Key::Return, true);
    CHECK(menu.handleInput(input, c, {0.0f, 0.0f}) == PauseMenu::Item::Quit);
    input.setKey(engine::Key::Return, false);
    input.endTick();
    input.setKey(engine::Key::Escape, true);
    CHECK(menu.handleInput(input, c, {0.0f, 0.0f}) == PauseMenu::Item::Resume);
}

TEST_CASE("menu: options rebinds a key through capture, and a taken one asks first") {
    OptionsScreen screen;
    screen.open(OptionsTab::Controls);
    GameSettings settings;
    const OptionsScreen::Context ctx{ui::Canvas::forWindow(1600, 900), {-1.0f, -1.0f}, 3, 0.0f};
    engine::Input input;
    const auto press = [&](engine::Key key) {
        input.setKey(key, true);
        const OptionsScreen::Result r = screen.handleInput(input, settings, ctx);
        input.endTick();
        input.setKey(key, false);
        input.endTick();
        return r;
    };
    screen.beginCapture(Action::Jump, 0);
    CHECK(screen.capturing());
    screen.handleInput(input, settings, ctx);  // the tick it started in
    CHECK(press(engine::Key::G) == OptionsScreen::Result::Changed);
    CHECK_FALSE(screen.capturing());
    CHECK(settings.bindings.get(Action::Jump, 0) == Binding::key(engine::Key::G));

    // E is Interact's: a question, then Swap (Enter on its first button).
    screen.beginCapture(Action::Jump, 0);
    screen.handleInput(input, settings, ctx);
    CHECK(press(engine::Key::E) == OptionsScreen::Result::None);
    CHECK(screen.conflictOpen());
    CHECK(press(engine::Key::Return) == OptionsScreen::Result::Changed);
    CHECK(settings.bindings.get(Action::Jump, 0) == Binding::key(engine::Key::E));
    CHECK(settings.bindings.get(Action::Interact, 0) == Binding::key(engine::Key::G));

    // A debug key is refused and the capture goes on; Esc cancels it.
    screen.beginCapture(Action::Jump, 1);
    screen.handleInput(input, settings, ctx);
    CHECK(press(engine::Key::F1) == OptionsScreen::Result::None);
    CHECK(screen.capturing());
    press(engine::Key::Escape);
    CHECK_FALSE(screen.capturing());
    CHECK(settings.bindings.get(Action::Jump, 1).empty());
    CHECK(settings.bindings.conflicts().empty());
}

TEST_CASE("menu: the save question takes a typed name over the suggestion, Backspace clears it") {
    SaveScreen screen;
    screen.open(SaveScreen::Mode::Save);
    std::vector<SlotSummary> slots(kManualSlots);
    for (int i = 0; i < kManualSlots; ++i) slots[static_cast<std::size_t>(i)].ref = SlotRef::manual(i + 1);
    SaveScreen::Context ctx{ui::Canvas::forWindow(1600, 900), {-1.0f, -1.0f}, 0.0f};
    ctx.slots = &slots;
    ctx.autoName = "Brindlemoor";
    engine::Input input;
    const auto enter = [&] {
        input.setKey(engine::Key::Return, true);
        const SaveScreen::Request r = screen.handleInput(input, ctx);
        input.endTick();
        input.setKey(engine::Key::Return, false);
        input.endTick();
        return r;
    };
    // Typed: replaces the suggestion.
    screen.choose(ctx, 1);
    CHECK(screen.typing());
    ctx.typed = "My camp";
    CHECK(screen.handleInput(input, ctx).kind == SaveScreen::Request::Kind::None);
    ctx.typed = {};
    SaveScreen::Request r = enter();
    CHECK(r.kind == SaveScreen::Request::Kind::Save);
    CHECK(r.slot == SlotRef::manual(2));
    CHECK(r.name == "My camp");
    // Nothing typed: the suggestion.
    screen.choose(ctx, 0);
    r = enter();
    CHECK(r.name == "Brindlemoor");
    // Cleared with Backspace: the suggestion again (a save always has a name).
    screen.choose(ctx, 0);
    input.setKey(engine::Key::Backspace, true);
    screen.handleInput(input, ctx);
    input.setKey(engine::Key::Backspace, false);
    input.endTick();
    r = enter();
    CHECK(r.kind == SaveScreen::Request::Kind::Save);
    CHECK(r.name == "Brindlemoor");
    // Esc backs out of the screen.
    input.setKey(engine::Key::Escape, true);
    CHECK(screen.handleInput(input, ctx).kind == SaveScreen::Request::Kind::Back);
}

// --- save slots ----------------------------------------------------------------------------------------

TEST_CASE("save slots: file names, tags and the texts the cards show") {
    CHECK(slotStem(SlotRef::manual(3)) == "slot_3");
    CHECK(slotStem(SlotRef::autosave()) == "autosave");
    CHECK(slotStem(SlotRef::quicksave()) == "quicksave");
    CHECK(slotStem(SlotRef::legacy(1337)) == "world_1337");
    CHECK(slotOfFile("slot_3.sav") == SlotRef::manual(3));
    CHECK(slotOfFile("world_42.sav") == SlotRef::legacy(42));
    CHECK(slotOfFile("autosave.sav") == SlotRef::autosave());
    CHECK_FALSE(slotOfFile("slot_9.sav"));
    CHECK_FALSE(slotOfFile("world_1337.sav.bak"));
    CHECK_FALSE(slotOfFile("settings.txt"));
    CHECK(slotTag(SlotRef::manual(2)) == "Slot 2");
    CHECK(slotTag(SlotRef::legacy(1)) == "Old save");
    CHECK(dayTimeText(24.0 * 2 + 14.5) == "Day 3, 14:30");
    CHECK(dayTimeText(10.0) == "Day 1, 10:00");
    CHECK(playTimeText(20.0) == "<1m");
    CHECK(playTimeText(12 * 60.0 + 5) == "12m");
    CHECK(playTimeText(3725.0) == "1h 2m");
    CHECK(savedAtText(0, 1000) == "");
    const std::int64_t now = 1764500000;
    CHECK(savedAtText(now - 60, now).starts_with("Today "));
    CHECK(savedAtText(now - 86400, now).starts_with("Yesterday "));
}

TEST_CASE("save slots: the info round-trips in [game], and the header reads without the rest") {
    const SaveGame g = sampleGame(4242, "Little Ashford by the river", 1764500000);
    const std::string text = formatSave(g);
    SaveGame full, header;
    std::string error;
    REQUIRE(parseSave(text, full, error));
    CHECK(full.info.name == g.info.name);
    CHECK(full.info.savedAt == g.info.savedAt);
    CHECK(full.info.playSeconds == g.info.playSeconds);
    REQUIRE(parseSaveHeader(text, header, error));
    CHECK(header.seed == 4242);
    CHECK(header.info.name == g.info.name);
    REQUIRE(header.clock);
    CHECK(*header.clock == *g.clock);
    REQUIRE(header.player);
    CHECK(header.player->look.race == "elf");
    CHECK(header.inventory.slots.count("stick") == 0);  // not read
    const SlotSummary s = summarize(SlotRef::manual(1), header);
    CHECK(s.exists);
    CHECK(s.name == g.info.name);
    CHECK(s.seed == 4242);
    CHECK(s.outfit == "mage");
    // An older save (no info): named after its world.
    SaveGame old = g;
    old.info = {};
    SaveGame oldHeader;
    REQUIRE(parseSaveHeader(formatSave(old), oldHeader, error));
    CHECK(summarize(SlotRef::legacy(4242), oldHeader).name == "World 4242");
}

TEST_CASE("save slots: newest save wins, by world when asked; old saves only without slots") {
    std::vector<SlotSummary> slots(4);
    slots[0].ref = SlotRef::manual(1), slots[0].exists = true, slots[0].seed = 7, slots[0].savedAt = 100;
    slots[1].ref = SlotRef::autosave(), slots[1].exists = true, slots[1].seed = 9, slots[1].savedAt = 300;
    slots[2].ref = SlotRef::quicksave(), slots[2].exists = true, slots[2].damaged = true, slots[2].savedAt = 900;
    slots[3].ref = SlotRef::legacy(1337), slots[3].exists = true, slots[3].seed = 1337;
    CHECK(newestSave(slots, std::nullopt, 1337)->ref == SlotRef::autosave());
    CHECK(newestSave(slots, 7u, 1337)->ref == SlotRef::manual(1));
    CHECK(newestSave(slots, 1337u, 1337)->ref == SlotRef::legacy(1337));
    CHECK_FALSE(newestSave(slots, 5u, 1337));
    slots[0].exists = slots[1].exists = false;
    CHECK(newestSave(slots, std::nullopt, 1337)->ref == SlotRef::legacy(1337));
    CHECK_FALSE(newestSave(slots, std::nullopt, 42));
}

TEST_CASE("save slots: saved on the worker, listed with headers, loaded, damaged ones set aside") {
    ScratchDir dir("store");
    SlotStore store;
    store.configure(dir.dir());
    REQUIRE(store.enabled());
    // An older version's save of world 1337 sits in the directory.
    {
        std::string error;
        REQUIRE(engine::writeFileAtomic(dir.dir() + "/world_1337.sav", formatSave(sampleGame(1337, "", 0)), false, &error));
    }
    engine::Image thumb;
    thumb.width = kThumbWidth;
    thumb.height = kThumbHeight;
    thumb.pixels.assign(static_cast<std::size_t>(kThumbWidth * kThumbHeight), engine::Rgba8{200, 100, 50, 255});
    store.save(SlotRef::manual(2), sampleGame(42, "Brindlemoor", 1764500000), thumb);
    store.flush();
    const std::optional<SlotStore::Written> done = store.poll();
    REQUIRE(done);
    CHECK(done->ok);
    CHECK(done->ref == SlotRef::manual(2));
    CHECK(engine::fileExists(store.thumbnailPath(SlotRef::manual(2))));

    const std::vector<SlotSummary> list = store.list();
    REQUIRE(list.size() == kManualSlots + 3);  // six manual, auto, quick, one old save
    int found = 0;
    for (const SlotSummary& s : list) {
        if (s.ref == SlotRef::manual(2)) {
            ++found;
            CHECK(s.exists);
            CHECK(s.name == "Brindlemoor");
            CHECK(s.seed == 42);
        } else if (s.ref == SlotRef::legacy(1337)) {
            ++found;
            CHECK(s.exists);
            CHECK(s.name == "World 1337");
        } else {
            CHECK_FALSE(s.exists);
        }
    }
    CHECK(found == 2);

    SaveGame loaded;
    CHECK(store.load(SlotRef::manual(2), loaded).status == SlotStore::Status::Loaded);
    CHECK(loaded.seed == 42);
    CHECK(loaded.inventory.slots.count("stick") == 3);
    CHECK(store.load(SlotRef::manual(5), loaded).status == SlotStore::Status::None);

    // Saved again (the first becomes .bak), then damaged: the backup loads.
    store.save(SlotRef::manual(2), sampleGame(42, "Second", 1764500100), {});
    store.flush();
    {
        std::ofstream out(fs::path(dir.path) / "slot_2.sav", std::ios::binary | std::ios::trunc);
        out << "rpglite-save 1\n[game]\nseed nonsense\nend\n";
    }
    SaveGame recovered;
    const SlotStore::LoadResult r = store.load(SlotRef::manual(2), recovered);
    CHECK(r.status == SlotStore::Status::Recovered);
    CHECK(recovered.info.name == "Brindlemoor");
    CHECK(engine::fileExists(r.asidePath));
}

TEST_CASE("images: a box-filter downscale and the thumbnail's crop") {
    engine::Image img;
    img.width = 4;
    img.height = 2;
    img.pixels = {{0, 0, 0, 255},   {100, 0, 0, 255}, {200, 0, 0, 255}, {200, 0, 0, 255},
                  {0, 100, 0, 255}, {100, 100, 0, 255}, {0, 0, 0, 255}, {0, 0, 0, 255}};
    const engine::Image half = engine::downscale(img, 2, 1);
    REQUIRE(half.pixels.size() == 2);
    CHECK(half.pixels[0].r == 50);
    CHECK(half.pixels[0].g == 50);
    CHECK(half.pixels[1].r == 100);
    engine::Image wide;
    wide.width = 320;
    wide.height = 100;
    wide.pixels.assign(320 * 100, engine::Rgba8{10, 20, 30, 255});
    const engine::Image crop = engine::cropToAspect(wide, 16.0f / 9.0f);
    CHECK(crop.height == 100);
    CHECK(crop.width == 178);
    const engine::Image t = thumbnailOf(wide);
    CHECK(t.width == kThumbWidth);
    CHECK(t.height == kThumbHeight);
    CHECK(t.pixels[0].b == 30);
}
