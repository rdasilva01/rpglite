#pragma once

#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "game/menu/bindings.h"

namespace rpg {

// --- the player's settings (Options in the pause menu; settings.txt) ----------------------------
//
// Plain data with sensible defaults; each takes effect at once (RpgApp::applySettings). Saved
// as settings.txt in the user data directory (beside saves/), or in --save-dir; test runs
// without --save-dir use the defaults and never read or write it.
//
//   rpglite-settings 1
//   mouse_sensitivity 100        a key and its value per line ('#' starts a comment)
//   bind move_forward W Up       the controls (Bindings::format)
//
// Unknown keys are skipped and a bad line keeps its default (reported), so older and newer
// games read each other's files.

struct GameSettings {
    // Gameplay.
    int mouseSensitivity = 100;   // percent of the default mouse look speed (10-300)
    bool invertY = false;         // the mouse moved up looks down
    float cameraDistance = 4.5f;  // the follow camera's distance (2.5-18 m): set at once, and for new games
    bool alwaysRun = false;       // W runs and the run key walks (Caps Lock toggles it in play)
    bool damageNumbers = true;    // numbers float up from hits
    bool shiftHint = true;        // tooltips end with "Hold Shift: details"
    bool pauseOnFocusLoss = true; // switching to another window opens the pause menu
    int autosaveMinutes = 3;      // 0: off
    // Video.
    bool fullscreen = false;
    bool vsync = true;
    int uiScale = 0;     // 0: the largest whole scale that fits; else that scale (smaller if it doesn't fit)
    int cursorSize = 0;  // 0: one under the UI scale; else the cursor's pixel size
    // Interface.
    bool toasts = true;         // the messages at the bottom right while playing
    bool largePrompts = false;  // interaction prompts at the full UI scale instead of one smaller
    bool healthBars = true;     // health bars over creatures in a fight
    bool itemNames = true;      // the hand item's name when it changes
    // Controls.
    Bindings bindings = Bindings::defaults();

    bool operator==(const GameSettings&) const = default;
};

inline constexpr std::string_view kSettingsMagic = "rpglite-settings";
inline constexpr std::string_view kSettingsFile = "settings.txt";

std::string formatSettings(const GameSettings& settings);
// Reads settings.txt over the defaults. Bad lines are reported in `errors` and skipped; false
// only if the text isn't a settings file at all.
bool parseSettings(std::string_view text, GameSettings& out, std::vector<std::string>& errors);

// --- the Options screen's rows ---------------------------------------------------------------------

enum class OptionsTab { Controls, Gameplay, Video, Interface, Count };
std::string_view tabName(OptionsTab tab);

enum class Setting {
    MouseSensitivity,
    InvertY,
    CameraDistance,
    AlwaysRun,
    DamageNumbers,
    ShiftHint,
    PauseOnFocusLoss,
    Autosave,
    Fullscreen,
    Vsync,
    UiScale,
    CursorSize,
    Toasts,
    LargePrompts,
    HealthBars,
    ItemNames,
};

// The settings on a tab, in order (none on Controls: it lists the bindings).
std::span<const Setting> settingsOn(OptionsTab tab);
std::string_view settingLabel(Setting s);
std::string_view settingHelp(Setting s);
// The value as shown ("100%", "On", "Auto (3x)"); `fitScale` is the largest UI scale that fits.
std::string settingValue(const GameSettings& settings, Setting s, int fitScale);
// One step left (-1) or right (+1); toggles flip either way. False if it was already at an end.
bool stepSetting(GameSettings& settings, Setting s, int direction, int fitScale);
// Back to the defaults: one tab's settings (Controls: the bindings).
void resetTab(GameSettings& settings, OptionsTab tab);

}  // namespace rpg
