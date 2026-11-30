#include "game/menu/settings.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>

#include "engine/core/text.h"

namespace rpg {
namespace {

constexpr int kMinSensitivity = 10, kMaxSensitivity = 300, kSensitivityStep = 10;
constexpr float kMinDistance = 2.5f, kMaxDistance = 18.0f, kDistanceStep = 0.5f;
constexpr std::array<int, 6> kAutosaveChoices = {0, 1, 3, 5, 10, 15};
constexpr int kMaxCursorSize = 6;

constexpr Setting kGameplay[] = {Setting::MouseSensitivity, Setting::InvertY,       Setting::CameraDistance,
                                 Setting::AlwaysRun,        Setting::DamageNumbers, Setting::ShiftHint,
                                 Setting::PauseOnFocusLoss, Setting::Autosave};
constexpr Setting kVideo[] = {Setting::Fullscreen, Setting::Vsync, Setting::UiScale, Setting::CursorSize};
constexpr Setting kInterface[] = {Setting::Toasts, Setting::LargePrompts, Setting::HealthBars, Setting::ItemNames};

std::string onOff(bool on) {
    return on ? "On" : "Off";
}

std::string number(float value) {
    char text[32];
    std::snprintf(text, sizeof(text), "%g", static_cast<double>(value));
    return text;
}

// The bool a toggle setting stands for (null: not a toggle).
bool* toggleOf(GameSettings& g, Setting s) {
    switch (s) {
        case Setting::InvertY: return &g.invertY;
        case Setting::AlwaysRun: return &g.alwaysRun;
        case Setting::DamageNumbers: return &g.damageNumbers;
        case Setting::ShiftHint: return &g.shiftHint;
        case Setting::PauseOnFocusLoss: return &g.pauseOnFocusLoss;
        case Setting::Fullscreen: return &g.fullscreen;
        case Setting::Vsync: return &g.vsync;
        case Setting::Toasts: return &g.toasts;
        case Setting::LargePrompts: return &g.largePrompts;
        case Setting::HealthBars: return &g.healthBars;
        case Setting::ItemNames: return &g.itemNames;
        default: return nullptr;
    }
}

// Each line's key and its setting (the bools by their toggle).
struct Key {
    std::string_view name;
    Setting setting;
};
constexpr Key kKeys[] = {
    {"mouse_sensitivity", Setting::MouseSensitivity}, {"invert_y", Setting::InvertY},
    {"camera_distance", Setting::CameraDistance},     {"always_run", Setting::AlwaysRun},
    {"damage_numbers", Setting::DamageNumbers},       {"shift_hint", Setting::ShiftHint},
    {"pause_on_focus_loss", Setting::PauseOnFocusLoss}, {"autosave_minutes", Setting::Autosave},
    {"fullscreen", Setting::Fullscreen},              {"vsync", Setting::Vsync},
    {"ui_scale", Setting::UiScale},                   {"cursor_size", Setting::CursorSize},
    {"toasts", Setting::Toasts},                      {"large_prompts", Setting::LargePrompts},
    {"health_bars", Setting::HealthBars},             {"item_names", Setting::ItemNames},
};

std::string valueText(const GameSettings& g, Setting s) {
    GameSettings copy = g;
    if (bool* b = toggleOf(copy, s)) return *b ? "1" : "0";
    switch (s) {
        case Setting::MouseSensitivity: return std::to_string(g.mouseSensitivity);
        case Setting::CameraDistance: return number(g.cameraDistance);
        case Setting::Autosave: return std::to_string(g.autosaveMinutes);
        case Setting::UiScale: return std::to_string(g.uiScale);
        case Setting::CursorSize: return std::to_string(g.cursorSize);
        default: return "0";
    }
}

bool readValue(GameSettings& g, Setting s, std::string_view word) {
    if (bool* b = toggleOf(g, s)) {
        if (word != "0" && word != "1") return false;
        *b = word == "1";
        return true;
    }
    if (s == Setting::CameraDistance) {
        const std::optional<float> f = engine::parseFloat(word);
        if (!f || !std::isfinite(*f)) return false;
        g.cameraDistance = std::clamp(*f, kMinDistance, kMaxDistance);
        return true;
    }
    const std::optional<int> i = engine::parseInt(word);
    if (!i) return false;
    switch (s) {
        case Setting::MouseSensitivity: g.mouseSensitivity = std::clamp(*i, kMinSensitivity, kMaxSensitivity); break;
        case Setting::Autosave: g.autosaveMinutes = std::clamp(*i, 0, 60); break;
        case Setting::UiScale: g.uiScale = std::clamp(*i, 0, 12); break;
        case Setting::CursorSize: g.cursorSize = std::clamp(*i, 0, kMaxCursorSize); break;
        default: return false;
    }
    return true;
}

}  // namespace

std::string formatSettings(const GameSettings& g) {
    std::string out = std::string(kSettingsMagic) + " 1\n";
    out += "# rpglite settings, written by the game (Options in the pause menu changes them).\n";
    for (const Key& k : kKeys) out += std::string(k.name) + " " + valueText(g, k.setting) + "\n";
    out += "# controls: bind <action> <key> <second key> (- for none)\n";
    out += g.bindings.format();
    return out;
}

bool parseSettings(std::string_view text, GameSettings& out, std::vector<std::string>& errors) {
    GameSettings g;
    bool header = false;
    engine::forEachLine(text, [&](int number, std::string_view raw) {
        const std::string_view line = engine::trim(engine::stripComment(raw));
        if (line.empty()) return;
        const std::vector<std::string_view> words = engine::splitWords(line);
        if (!header) {
            header = words[0] == kSettingsMagic;
            if (!header) errors.push_back("line " + std::to_string(number) + ": not a settings file");
            return;
        }
        const auto fail = [&](const std::string& why) { errors.push_back("line " + std::to_string(number) + ": " + why); };
        if (words[0] == "bind") {
            std::string error;
            if (!g.bindings.parseLine(line.substr(4), error)) fail(error);
            return;
        }
        const auto key = std::find_if(std::begin(kKeys), std::end(kKeys), [&](const Key& k) { return k.name == words[0]; });
        if (key == std::end(kKeys)) return;  // a newer game's setting
        if (words.size() != 2 || !readValue(g, key->setting, words[1])) fail("bad '" + std::string(words[0]) + "'");
    });
    if (!header) return false;
    out = std::move(g);
    return true;
}

std::string_view tabName(OptionsTab tab) {
    switch (tab) {
        case OptionsTab::Controls: return "Controls";
        case OptionsTab::Gameplay: return "Gameplay";
        case OptionsTab::Video: return "Video";
        case OptionsTab::Interface: return "Interface";
        case OptionsTab::Count: break;
    }
    return "";
}

std::span<const Setting> settingsOn(OptionsTab tab) {
    switch (tab) {
        case OptionsTab::Gameplay: return kGameplay;
        case OptionsTab::Video: return kVideo;
        case OptionsTab::Interface: return kInterface;
        default: return {};
    }
}

std::string_view settingLabel(Setting s) {
    switch (s) {
        case Setting::MouseSensitivity: return "Mouse sensitivity";
        case Setting::InvertY: return "Invert mouse Y";
        case Setting::CameraDistance: return "Camera distance";
        case Setting::AlwaysRun: return "Always run";
        case Setting::DamageNumbers: return "Damage numbers";
        case Setting::ShiftHint: return "Tooltip Shift hint";
        case Setting::PauseOnFocusLoss: return "Pause when away";
        case Setting::Autosave: return "Autosave";
        case Setting::Fullscreen: return "Display";
        case Setting::Vsync: return "VSync";
        case Setting::UiScale: return "UI scale";
        case Setting::CursorSize: return "Cursor size";
        case Setting::Toasts: return "Messages";
        case Setting::LargePrompts: return "Prompt size";
        case Setting::HealthBars: return "Enemy health bars";
        case Setting::ItemNames: return "Item name on switch";
    }
    return "";
}

std::string_view settingHelp(Setting s) {
    switch (s) {
        case Setting::MouseSensitivity: return "How fast the mouse turns the camera.";
        case Setting::InvertY: return "Moving the mouse up looks down.";
        case Setting::CameraDistance: return "How far behind the player the camera sits (the wheel zooms in play).";
        case Setting::AlwaysRun: return "Move keys run and the run key walks. The always-run key toggles it in play.";
        case Setting::DamageNumbers: return "Numbers float up from every hit.";
        case Setting::ShiftHint: return "Item tooltips end with \"Hold Shift: details\".";
        case Setting::PauseOnFocusLoss: return "Switching to another window opens this menu.";
        case Setting::Autosave: return "How often the game saves itself to the Autosave slot.";
        case Setting::Fullscreen: return "Fullscreen at the desktop's resolution, or a window.";
        case Setting::Vsync: return "Waits for the screen between frames: no tearing, less heat.";
        case Setting::UiScale: return "The pixel size of windows and text. Auto: the largest that fits.";
        case Setting::CursorSize: return "The pixel size of the mouse cursor. Auto: one under the UI scale.";
        case Setting::Toasts: return "Pickups, XP and other messages at the bottom right.";
        case Setting::LargePrompts: return "Interaction prompts at the full UI size, or one size smaller.";
        case Setting::HealthBars: return "Health bars over creatures you fight.";
        case Setting::ItemNames: return "The item's name over the hotbar when the hand slot changes.";
    }
    return "";
}

std::string settingValue(const GameSettings& g, Setting s, int fitScale) {
    switch (s) {
        case Setting::MouseSensitivity: return std::to_string(g.mouseSensitivity) + "%";
        case Setting::CameraDistance: return number(g.cameraDistance) + " m";
        case Setting::Autosave: return g.autosaveMinutes == 0 ? "Off" : "Every " + std::to_string(g.autosaveMinutes) + " min";
        case Setting::Fullscreen: return g.fullscreen ? "Fullscreen" : "Window";
        case Setting::LargePrompts: return g.largePrompts ? "Large" : "Small";
        case Setting::UiScale:
            if (g.uiScale == 0) return "Auto (" + std::to_string(fitScale) + "x)";
            if (g.uiScale > fitScale) return std::to_string(g.uiScale) + "x (fits " + std::to_string(fitScale) + "x)";
            return std::to_string(g.uiScale) + "x";
        case Setting::CursorSize: {
            const int ui = g.uiScale > 0 ? std::min(g.uiScale, fitScale) : fitScale;
            if (g.cursorSize == 0) return "Auto (" + std::to_string(std::max(2, ui - 1)) + "x)";
            return std::to_string(g.cursorSize) + "x";
        }
        default: {
            GameSettings copy = g;
            const bool* b = toggleOf(copy, s);
            return b ? onOff(*b) : std::string();
        }
    }
}

bool stepSetting(GameSettings& g, Setting s, int direction, int fitScale) {
    if (bool* b = toggleOf(g, s)) {
        *b = !*b;
        return true;
    }
    const int d = direction < 0 ? -1 : 1;
    switch (s) {
        case Setting::MouseSensitivity: {
            const int v = std::clamp(g.mouseSensitivity + d * kSensitivityStep, kMinSensitivity, kMaxSensitivity);
            if (v == g.mouseSensitivity) return false;
            g.mouseSensitivity = v;
            return true;
        }
        case Setting::CameraDistance: {
            const float v = std::clamp(g.cameraDistance + static_cast<float>(d) * kDistanceStep, kMinDistance, kMaxDistance);
            if (v == g.cameraDistance) return false;
            g.cameraDistance = v;
            return true;
        }
        case Setting::Autosave: {
            auto it = std::find(kAutosaveChoices.begin(), kAutosaveChoices.end(), g.autosaveMinutes);
            auto i = it == kAutosaveChoices.end() ? 2 : static_cast<int>(it - kAutosaveChoices.begin());
            const int next = std::clamp(i + d, 0, static_cast<int>(kAutosaveChoices.size()) - 1);
            if (next == i && it != kAutosaveChoices.end()) return false;
            g.autosaveMinutes = kAutosaveChoices[static_cast<std::size_t>(next)];
            return true;
        }
        case Setting::UiScale: {
            const int v = std::clamp(g.uiScale + d, 0, std::max(1, fitScale));
            if (v == g.uiScale) return false;
            g.uiScale = v;
            return true;
        }
        case Setting::CursorSize: {
            const int v = std::clamp(g.cursorSize + d, 0, kMaxCursorSize);
            if (v == g.cursorSize) return false;
            g.cursorSize = v;
            return true;
        }
        default: return false;
    }
}

void resetTab(GameSettings& g, OptionsTab tab) {
    const GameSettings defaults;
    if (tab == OptionsTab::Controls) {
        g.bindings = defaults.bindings;
        return;
    }
    for (const Setting s : settingsOn(tab)) {
        GameSettings from = defaults;
        if (bool* b = toggleOf(g, s)) {
            *b = *toggleOf(from, s);
            continue;
        }
        switch (s) {
            case Setting::MouseSensitivity: g.mouseSensitivity = defaults.mouseSensitivity; break;
            case Setting::CameraDistance: g.cameraDistance = defaults.cameraDistance; break;
            case Setting::Autosave: g.autosaveMinutes = defaults.autosaveMinutes; break;
            case Setting::UiScale: g.uiScale = defaults.uiScale; break;
            case Setting::CursorSize: g.cursorSize = defaults.cursorSize; break;
            default: break;
        }
    }
}

}  // namespace rpg
