// The pause menu's Guide and Character buttons: RpgApp hooks that the guide and the
// character editor will replace (only these two definitions). The pause menu stays open
// around them; a screen of their own can call closeMenu() if it takes over.

#include "game/palette.h"
#include "game/rpg_app.h"

namespace rpg {

void RpgApp::openGuide() {
    hud_.toast("The guide is coming soon", {}, Pal::Violet);
}

void RpgApp::openCharacterEditor() {
    hud_.toast("The character editor is coming soon", {}, Pal::Violet);
}

}  // namespace rpg
