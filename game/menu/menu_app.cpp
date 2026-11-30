// The pause menu, its Options and the controls: RpgApp's side (members declared in
// rpg_app.h, like game/start_options.cpp). Opening and closing the menu (the World view's
// simulation stops meanwhile), its tick and drawing over the frozen world, the settings
// (settings.txt) and what they change, and --keys (scripted key presses for videos).

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <ctime>
#include <string_view>

#include "engine/core/file.h"
#include "engine/core/log.h"
#include "engine/gfx/gl.h"
#include "engine/math/hash.h"
#include "engine/platform/input.h"
#include "engine/platform/paths.h"
#include "engine/platform/screenshot.h"
#include "engine/platform/time.h"
#include "engine/platform/window.h"
#include "game/palette.h"
#include "game/rpg_app.h"

namespace rpg {
namespace {

std::vector<std::string> splitList(const std::string& list) {
    std::vector<std::string> out;
    for (std::size_t start = 0; start < list.size();) {
        std::size_t end = list.find(',', start);
        if (end == std::string::npos) end = list.size();
        out.push_back(list.substr(start, end - start));
        start = end + 1;
    }
    return out;
}

engine::Vec2 mousePixels(const engine::AppContext& ctx) {
    const float density = ctx.window.pixelDensity();
    return {ctx.input.mouseX() * density, ctx.input.mouseY() * density};
}

}  // namespace

// --- settings -------------------------------------------------------------------------------------

// settings.txt beside the saves (the user data directory), or in --save-dir; a test run
// without --save-dir keeps the defaults and never writes them.
void RpgApp::loadSettings(engine::AppContext& ctx) {
    settingsPath_.clear();
    if (!options_.saveDir.empty()) {
        settingsPath_ = options_.saveDir;
        if (settingsPath_.back() != '/' && settingsPath_.back() != '\\') settingsPath_ += '/';
        settingsPath_ += kSettingsFile;
    } else if (!options_.testRun) {
        const std::string user = engine::userDataDir("", "rpglite");
        if (!user.empty()) settingsPath_ = user + std::string(kSettingsFile);
    }
    if (settingsPath_.empty()) {
        engine::logInfo("settings: the defaults (a test run neither reads nor writes settings.txt; --save-dir <dir> "
                        "uses <dir>/settings.txt)");
    } else if (!engine::fileExists(settingsPath_)) {
        engine::logInfo("settings: none at %s yet: the defaults", settingsPath_.c_str());
    } else if (const std::optional<std::string> text = engine::readTextFile(settingsPath_)) {
        std::vector<std::string> errors;
        if (!parseSettings(*text, settings_, errors)) {
            engine::logError("settings: %s isn't a settings file: the defaults", settingsPath_.c_str());
        } else {
            engine::logInfo("settings: read %s", settingsPath_.c_str());
        }
        for (const std::string& e : errors) engine::logError("%s %s", settingsPath_.c_str(), e.c_str());
    }
    if (!options_.cameraSet) {
        follow_.distance = settings_.cameraDistance;
        prevFollow_ = follow_;
    }
    applySettings(ctx, GameSettings{}, true);
}

void RpgApp::saveSettings() {
    menu_.settingsDirty = false;
    if (settingsPath_.empty()) return;
    const std::size_t slash = settingsPath_.find_last_of("/\\");
    if (slash != std::string::npos && slash > 0) engine::makeDirectories(settingsPath_.substr(0, slash));
    std::string error;
    if (!engine::writeFileAtomic(settingsPath_, formatSettings(settings_), false, &error)) {
        engine::logError("settings: not saved: %s", error.c_str());
    }
}

// What the settings change, at once: the UI scale and cursor, combat numbers and bars, the
// controls help, autosaves; and on a change only (or at the start) the camera distance,
// always run, fullscreen and vsync.
void RpgApp::applySettings(engine::AppContext& ctx, const GameSettings& before, bool atStart) {
    ui::setScaleSetting(settings_.uiScale);
    cursorScale_ = 0;  // the cursor is made again at its size
    combatView_.setShown(settings_.damageNumbers, settings_.healthBars);
    controlsHelp_ = controlsHelp(settings_.bindings);
    if (!options_.autosaveSet) options_.autosaveSeconds = static_cast<float>(settings_.autosaveMinutes) * 60.0f;
    if (atStart || settings_.alwaysRun != before.alwaysRun) alwaysRun_ = settings_.alwaysRun;
    if (!atStart && settings_.cameraDistance != before.cameraDistance) {
        follow_.distance = prevFollow_.distance = settings_.cameraDistance;
    }
    if (!ctx.window.background() && (atStart ? settings_.fullscreen : settings_.fullscreen != before.fullscreen)) {
        ctx.window.setFullscreen(settings_.fullscreen);
    }
    if (atStart ? !settings_.vsync : settings_.vsync != before.vsync) ctx.window.setVsync(settings_.vsync && !options_.noVsync);
    if (!atStart && settings_.uiScale != before.uiScale) menu_.backdropWidth = 0;  // its pixels follow the scale
}

// --- opening and closing ------------------------------------------------------------------------

void RpgApp::openMenu(GameMenu::Page page) {
    if (view_ != View::World) return;
    if (windowOpen()) closeWindow();
    holdTarget_.reset();
    if (!menu_.isOpen()) {
        menu_.time = 0.0f;
        menu_.alpha = lastAlpha_;  // the world stays exactly as the last frame showed it
        menu_.backdropWidth = 0;   // rendered again at that moment
        menu_.shot = {};
        menu_.pause.reset();
    }
    showMenuPage(page);
}

void RpgApp::closeMenu() {
    if (menu_.settingsDirty) saveSettings();
    menu_.page = GameMenu::Page::Closed;
    menu_.backdrop.destroy();
    menu_.backdropWidth = 0;
    cursorWanted_ = true;  // back in the game: the mouse turns the camera again
}

void RpgApp::showMenuPage(GameMenu::Page page) {
    if (menu_.page == GameMenu::Page::Options && page != GameMenu::Page::Options && menu_.settingsDirty) saveSettings();
    menu_.page = page;
    switch (page) {
        case GameMenu::Page::Options: menu_.options.open(menu_.options.tab()); break;
        case GameMenu::Page::Save:
            menu_.saves.open(SaveScreen::Mode::Save, currentSlot_);
            menu_.slotsDirty = true;
            break;
        case GameMenu::Page::Load:
            menu_.saves.open(SaveScreen::Mode::Load, currentSlot_ ? *currentSlot_ : SlotRef::autosave());
            menu_.slotsDirty = true;
            break;
        case GameMenu::Page::Pause:
        case GameMenu::Page::Closed: break;
    }
}

// The window lost the focus: the mouse is let go (a click takes it back without attacking),
// and with "Pause when away" the menu opens. Test runs ignore it.
void RpgApp::tickFocus(engine::AppContext& ctx) {
    if (menu_.textInput && !menu_.isOpen()) {
        ctx.window.stopTextInput();
        menu_.textInput = false;
    }
    if (!ctx.input.focusLost() || options_.testRun || ctx.window.background()) return;
    cursorWanted_ = false;
    if (settings_.pauseOnFocusLoss && !windowOpen()) openMenu();
}

// --- the menu's tick ---------------------------------------------------------------------------------

void RpgApp::tickMenu(engine::AppContext& ctx) {
    const engine::Input& input = ctx.input;
    const auto dt = static_cast<float>(ctx.tickSeconds);
    menu_.time += dt;
    hud_.tick(dt, inventory_);  // toasts fade
    pollSaves();
    const ui::Canvas canvas = ui::Canvas::forWindow(ctx.window.pixelWidth(), ctx.window.pixelHeight());
    const engine::Vec2 mouse = mousePixels(ctx);

    switch (menu_.page) {
        case GameMenu::Page::Closed: break;
        case GameMenu::Page::Pause: {
            if (!input.pressed(engine::Key::Escape) && bindings().pressed(input, Action::Pause)) {  // its second key
                closeMenu();
                break;
            }
            const std::optional<PauseMenu::Item> item = menu_.pause.handleInput(input, canvas, mouse);
            if (!item) break;
            switch (*item) {
                case PauseMenu::Item::Resume: closeMenu(); break;
                case PauseMenu::Item::Guide: openGuide(); break;
                case PauseMenu::Item::Character: openCharacterEditor(); break;
                case PauseMenu::Item::Save: showMenuPage(GameMenu::Page::Save); break;
                case PauseMenu::Item::Load: showMenuPage(GameMenu::Page::Load); break;
                case PauseMenu::Item::Options: showMenuPage(GameMenu::Page::Options); break;
                case PauseMenu::Item::Quit: ctx.quitRequested = true; break;  // saves on the way out
                case PauseMenu::Item::Count: break;
            }
            break;
        }
        case GameMenu::Page::Options: {
            const GameSettings before = settings_;
            const int fit = engine::uiScaleToFit(canvas.pixelWidth, canvas.pixelHeight, ui::kDesignWidth, ui::kDesignHeight);
            const OptionsScreen::Result r = menu_.options.handleInput(input, settings_, {canvas, mouse, fit, menu_.time});
            if (!(settings_ == before)) {
                applySettings(ctx, before, false);
                menu_.settingsDirty = true;
            }
            if (r == OptionsScreen::Result::Back) {
                showMenuPage(GameMenu::Page::Pause);
                menu_.pause.reset(PauseMenu::Item::Options);
            }
            break;
        }
        case GameMenu::Page::Save:
        case GameMenu::Page::Load: {
            if (menu_.slotsDirty) refreshSlots();
            SaveScreen::Context sc{canvas, mouse, menu_.time};
            sc.slots = &menu_.slots;
            sc.thumbs = &menu_.thumbs;
            sc.enabled = slots_.enabled();
            sc.autoName = autoSaveName();
            sc.now = static_cast<std::int64_t>(std::time(nullptr));
            const std::uint64_t ns = engine::nowNs();
            sc.randomSeed = engine::hashCombine(static_cast<std::uint32_t>(ns), static_cast<std::uint32_t>(ns >> 32)) % 1000000000u;
            sc.typed = input.text();
            const SaveScreen::Request request = menu_.saves.handleInput(input, sc);
            const bool saving = menu_.page == GameMenu::Page::Save;
            switch (request.kind) {
                case SaveScreen::Request::Kind::None: break;
                case SaveScreen::Request::Kind::Back:
                    showMenuPage(GameMenu::Page::Pause);
                    menu_.pause.reset(saving ? PauseMenu::Item::Save : PauseMenu::Item::Load);
                    break;
                case SaveScreen::Request::Kind::Save: saveGame(ctx, request.slot, request.name); break;
                case SaveScreen::Request::Kind::Load:
                    if (loadSlot(request.slot)) closeMenu();
                    break;
                case SaveScreen::Request::Kind::NewGame:
                    newGame(request.seed);
                    closeMenu();
                    break;
            }
            break;
        }
    }
    // A text field (a save's name, a seed) takes typed text.
    const bool typing = (menu_.page == GameMenu::Page::Save || menu_.page == GameMenu::Page::Load) && menu_.saves.typing();
    if (typing != menu_.textInput) {
        if (typing) {
            ctx.window.startTextInput();
        } else {
            ctx.window.stopTextInput();
        }
        menu_.textInput = typing;
    }
}

// --- drawing -------------------------------------------------------------------------------------------

// The world as it froze, rendered once without its UI and read back: pixelated for the
// menu's backdrop, and a thumbnail for saves made from the menu.
void RpgApp::captureBackdrop(engine::AppContext& ctx) {
    const int w = ctx.window.pixelWidth(), h = ctx.window.pixelHeight();
    const std::string status = ctx.status;
    gl::Viewport(0, 0, w, h);
    hideWorldUi_ = true;
    renderWorld(ctx, menu_.alpha);
    hideWorldUi_ = false;
    ctx.status = status;
    const engine::Image frame = engine::readFrame(w, h);
    if (menu_.shot.empty()) menu_.shot = thumbnailOf(frame);
    const ui::Canvas canvas = ui::Canvas::forWindow(w, h);
    const int pixel = std::max(2, canvas.scale * 2);  // screen pixels per backdrop pixel
    const engine::Image small = engine::downscale(frame, std::max(1, (w + pixel - 1) / pixel), std::max(1, (h + pixel - 1) / pixel));
    const int size = std::max(small.width, small.height);
    std::vector<engine::Rgba8> square(static_cast<std::size_t>(size * size));
    for (int y = 0; y < small.height; ++y) {
        std::copy_n(small.pixels.begin() + y * small.width, small.width, square.begin() + y * size);
    }
    menu_.backdrop.upload(size, 1, square.data(), engine::TextureFilter::Pixel);
    menu_.backdropU = static_cast<float>(small.width) / static_cast<float>(size);
    menu_.backdropV = static_cast<float>(small.height) / static_cast<float>(size);
    menu_.backdropDrawW = static_cast<float>(small.width * pixel);
    menu_.backdropDrawH = static_cast<float>(small.height * pixel);
    menu_.backdropWidth = w;
    menu_.backdropHeight = h;
}

void RpgApp::renderMenu(engine::AppContext& ctx) {
    const int w = ctx.window.pixelWidth(), h = ctx.window.pixelHeight();
    if (menu_.backdropWidth != w || menu_.backdropHeight != h) captureBackdrop(ctx);
    const engine::Vec3 ink = engine::toVec3(color(Pal::Black));
    gl::ClearColor(ink.x, ink.y, ink.z, 1.0f);
    gl::Clear(gl::COLOR_BUFFER_BIT | gl::DEPTH_BUFFER_BIT);

    ui_.begin();
    engine::UiBatch& batch = ui_.batch();
    const ui::Canvas canvas = ui::Canvas::forWindow(w, h);
    const engine::Vec2 mouse = mousePixels(ctx);
    batch.image(&menu_.backdrop, 0, {0.0f, 0.0f, menu_.backdropDrawW, menu_.backdropDrawH}, {255, 255, 255, 255},
                {0.0f, 0.0f, menu_.backdropU, menu_.backdropV});
    batch.rect({0.0f, 0.0f, static_cast<float>(w), static_cast<float>(h)}, ui::rgba(Pal::Black, 0.3f));
    const std::string place = autoSaveName();
    const std::string when = dayTimeText(clock_.totalHours()) + " - World " + std::to_string(seed_);
    switch (menu_.page) {
        case GameMenu::Page::Closed: break;
        case GameMenu::Page::Pause: menu_.pause.draw(batch, canvas, place + PauseMenu::kNewline + when, guideUnread()); break;
        case GameMenu::Page::Options: {
            const int fit = engine::uiScaleToFit(w, h, ui::kDesignWidth, ui::kDesignHeight);
            menu_.options.draw(batch, settings_, {canvas, mouse, fit, menu_.time});
            break;
        }
        case GameMenu::Page::Save:
        case GameMenu::Page::Load: {
            SaveScreen::Context sc{canvas, mouse, menu_.time};
            sc.slots = &menu_.slots;
            sc.thumbs = &menu_.thumbs;
            sc.enabled = slots_.enabled();
            sc.now = static_cast<std::int64_t>(std::time(nullptr));
            menu_.saves.draw(batch, sc);
            break;
        }
    }
    // Toasts ("Saved to Slot 2", "coming soon") over it all.
    const std::optional<Interactable> none;
    const engine::Mat4 identity;
    Hud::View view{items_, inventory_, none, identity};
    view.showHotbar = false;
    view.showPrompt = false;
    view.coins = -1;
    view.showItemName = false;
    hud_.draw(batch, canvas, view);
    ui_.render(w, h);
    ctx.status = "Paused  |  " + place + ", " + when + "  |  arrows / mouse, Enter, Esc back";
}

// --- start options and scripts ------------------------------------------------------------------------

// --ui pause|options[:<tab>]|save|load: the menu open at start, on that page.
void RpgApp::applyMenuOptions(engine::AppContext& ctx) {
    (void)ctx;
    switch (options_.window) {
        case StartWindow::Pause: openMenu(); break;
        case StartWindow::Options: {
            for (int t = 0; t < static_cast<int>(OptionsTab::Count); ++t) {
                std::string name(tabName(static_cast<OptionsTab>(t)));
                std::transform(name.begin(), name.end(), name.begin(), [](char c) { return static_cast<char>(std::tolower(c)); });
                if (name == options_.optionsTab) menu_.options.open(static_cast<OptionsTab>(t));
            }
            openMenu(GameMenu::Page::Options);
            break;
        }
        case StartWindow::SaveSlots: openMenu(GameMenu::Page::Save); break;
        case StartWindow::LoadSlots: openMenu(GameMenu::Page::Load); break;
        default: break;
    }
}

// --keys <step>,...: key presses for videos and checks, a step every --keys-step seconds: a
// key (Down, Enter, Escape, F, MouseLeft... as in settings.txt), wait:<seconds>,
// type:<text>, point:<x>:<y> (the mouse to that UI pixel), click (the left button).
void RpgApp::tickInputScript(engine::AppContext& ctx) {
    if (options_.keys.empty()) return;
    engine::Input& in = ctx.input;
    if (script_.heldKey >= 0) {
        in.setKey(static_cast<engine::Key>(script_.heldKey), false);
        script_.heldKey = -1;
    }
    if (script_.clickHeld) {
        in.setButton(engine::MouseButton::Left, false);
        script_.clickHeld = false;
    }
    if (script_.wait > 0.0f) {
        script_.wait -= static_cast<float>(ctx.tickSeconds);
        return;
    }
    const std::vector<std::string> steps = splitList(options_.keys);
    if (script_.step >= steps.size()) return;
    const std::string step = steps[script_.step++];
    script_.wait = options_.keysStep;
    if (step.starts_with("wait:")) {
        script_.wait = std::strtof(step.c_str() + 5, nullptr);
    } else if (step.starts_with("type:")) {
        in.addText(std::string_view(step).substr(5));
    } else if (step.starts_with("point:")) {
        float x = 0.0f, y = 0.0f;
        if (std::sscanf(step.c_str() + 6, "%f:%f", &x, &y) == 2) {
            const ui::Canvas c = ui::Canvas::forWindow(ctx.window.pixelWidth(), ctx.window.pixelHeight());
            const float density = ctx.window.pixelDensity();
            in.setMousePosition((c.px(x) + 0.5f * c.px(1.0f)) / density, (c.px(y) + 0.5f * c.px(1.0f)) / density);
        }
    } else if (step == "click") {
        in.setButton(engine::MouseButton::Left, true);
        script_.clickHeld = true;
    } else if (const std::optional<Binding> b = bindingFromToken(step); b && !b->empty()) {
        if (b->device == Binding::Device::Key) {
            in.setKey(static_cast<engine::Key>(b->code), true);
            script_.heldKey = b->code;
        } else {
            in.setButton(static_cast<engine::MouseButton>(b->code), true);
            script_.clickHeld = b->code == static_cast<std::uint16_t>(engine::MouseButton::Left);
        }
    } else {
        engine::logError("--keys: unknown step '%s'", step.c_str());
    }
}

}  // namespace rpg
