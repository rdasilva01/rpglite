#pragma once

#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "engine/math/mat4.h"
#include "engine/ui/ui_batch.h"
#include "game/items/inventory.h"
#include "game/palette.h"
#include "game/play/interaction.h"
#include "game/ui/ui_style.h"

namespace rpg {

class ItemDb;
class Items;

// The in-game overlay: hotbar, health bar, the interaction prompt above its target,
// pickup toasts and the name of the item in hand. State that animates (toasts, the
// health bar's trail) advances in tick(); draw() only reads.
class Hud {
public:
    // --- hooks for other systems ----------------------------------------------------
    // The health bar. Combat calls this whenever health changes (or every tick); a drop
    // leaves a pale trailing segment that catches up after a moment.
    void setHealth(float current, float max);
    float health() const { return health_; }
    float maxHealth() const { return maxHealth_; }
    // Stamina and mana bars, to the right above the hotbar. Stamina shows while it isn't
    // full (and blinks while exhausted); mana while it isn't full or `manaInUse` (a staff
    // in hand).
    void setStamina(float current, float max, bool exhausted);
    void setMana(float current, float max, bool manaInUse);
    // A short message in the bottom-right corner that fades after a few seconds, with an
    // optional item icon.
    void toast(std::string text, std::string iconItem = {}, Pal textColor = Pal::Black);
    // "+3 Stick" with its icon ("+1 Fine Iron Sword", in the quality's color). Pickups of the
    // same item and quality in quick succession add up.
    void itemToast(std::string_view item, int count, const ItemDb& db, int quality = 0);
    // "+25 Woodcutting" with the skill's icon, in Violet. XP for the same skill in quick
    // succession adds up.
    void xpToast(std::string_view skill, std::string_view name, float xp, std::string icon);
    // "+24 coins" (Forest) or "-38 coins" (Umber) with the coin's icon; changes in quick
    // succession add up. The wallet beside the hotbar glints for a moment.
    void coinToast(int delta);

    void tick(float dt, const PlayerInventory& inventory);

    struct View {
        const Items& items;
        const PlayerInventory& inventory;
        const std::optional<Interactable>& target;
        const engine::Mat4& viewProj;  // to place the prompt above its target
        bool showHotbar = true;        // false while a window shows its own
        bool showPrompt = true;
        bool cursorReleased = false;   // explains how to get back into the game
        float toastBottom = 0.0f;      // toasts stack up from here (pixels); 0: the bottom margin
        float holdProgress = 0.0f;     // 0..1 how long E has been held on a target with a hold action
        std::string hint{};            // a line over the hotbar about the item in hand (placing a station)
        Pal hintColor = Pal::Cream;
        int coins = -1;                // the wallet, left of the hotbar (-1: hidden)
        // The combo indicator above the hotbar: three pips filling with the chain so far
        // ("LH": a light pip and a heavy one), fading as its window runs out, and the last
        // finisher's name popping up over them.
        std::string combo{};
        float comboOpen = 0.0f;        // 0..1
        std::string finisher{};
        float finisherAge = 1e9f;      // seconds since it struck
        // Options (Interface): toasts shown, prompts at the full UI scale, the hand item's
        // name on a change; the controls help's lines (null: the built-in ones).
        bool showToasts = true;
        bool largePrompt = false;
        bool showItemName = true;
        const std::vector<std::string>* controls = nullptr;
        std::string interactKey = "E";  // the prompt's key (the Interact binding)
    };
    static constexpr float kFinisherSeconds = 1.4f;
    void draw(engine::UiBatch& batch, const ui::Canvas& canvas, const View& view) const;

    static constexpr float kToastSeconds = 3.0f;

private:
    struct Toast {
        std::string text;
        std::string icon;  // item id
        Pal color = Pal::Black;
        std::string item;  // for merging item toasts (XP toasts: "xp:" + the skill)
        int count = 0;
        float value = 0.0f;  // XP so far (XP toasts)
        float age = 0.0f;
    };

    std::vector<Toast> toasts_;
    float health_ = 100.0f;
    float maxHealth_ = 100.0f;
    float trail_ = 100.0f;  // the health shown by the trailing segment
    float trailHold_ = 0.0f;
    float stamina_ = 100.0f, maxStamina_ = 100.0f;
    bool exhausted_ = false;
    float staminaShown_ = 0.0f;  // 0..1 fading in and out
    float mana_ = 100.0f, maxMana_ = 100.0f;
    bool manaInUse_ = false;
    float manaShown_ = 0.0f;
    float clock_ = 0.0f;  // seconds, for blinking
    float coinGlint_ = 0.0f;   // 1 when the wallet changed, fading
    std::string handItem_;     // the item in the selected hotbar slot, to show its name when it changes
    int handQuality_ = 0;
    int handSlot_ = -1;
    float handAge_ = 99.0f;
};

// Where a world point lands on the screen, in pixels (y down); nullopt if it's behind the
// camera.
std::optional<engine::Vec2> projectToScreen(const engine::Mat4& viewProj, engine::Vec3 point, int pixelWidth,
                                            int pixelHeight);

}  // namespace rpg
