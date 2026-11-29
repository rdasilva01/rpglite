#pragma once

#include <cstddef>
#include <string>
#include <vector>

#include "engine/gfx/image.h"
#include "engine/gfx/texture_array.h"
#include "game/menu/options_screen.h"
#include "game/menu/pause_menu.h"
#include "game/menu/save_screen.h"
#include "game/menu/save_slots.h"

namespace rpg {

// The pause menu's state, held by RpgApp (its logic is in game/menu/menu_app.cpp and
// menu_saves.cpp, RpgApp members): which page is open, the screens, the save slots as last
// listed, and what's drawn behind: the world as it froze, pixelated.
struct GameMenu {
    enum class Page { Closed, Pause, Options, Save, Load };
    Page page = Page::Closed;
    bool isOpen() const { return page != Page::Closed; }

    PauseMenu pause;
    OptionsScreen options;
    SaveScreen saves;
    bool settingsDirty = false;  // changed in Options since settings.txt was written

    std::vector<SlotSummary> slots;  // as last listed (refreshSlots)
    bool slotsDirty = true;
    engine::TextureArray thumbs;     // their thumbnails, a layer each (SlotSummary::thumbLayer)

    // The world behind the menu: rendered once at the frozen moment, then shown pixelated.
    engine::TextureArray backdrop;
    int backdropWidth = 0, backdropHeight = 0;  // the window size it was made for (0: none yet)
    float backdropU = 1.0f, backdropV = 1.0f;   // the image's share of its square texture
    float backdropDrawW = 0.0f, backdropDrawH = 0.0f;  // drawn at whole pixels per texel (it may overhang)
    engine::Image shot;  // that moment as a slot thumbnail (saves made from the menu)

    float time = 0.0f;   // seconds open (blinking)
    float alpha = 1.0f;  // the render blend when it opened: the world stays exactly as it was
    bool textInput = false;
};

}  // namespace rpg
