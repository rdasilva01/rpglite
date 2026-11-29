#pragma once

#include <algorithm>

namespace rpg {

// The player's health, stamina and mana. Pure.
//
// Stamina pays for attacks, dodges and sprinting, and comes back quickly after a short
// pause; spending the last of it exhausts the player (no attacks, dodges or sprint) until
// it's back to kRecoverShare. Mana pays for spells and comes back slowly.
struct PlayerVitals {
    static constexpr float kStaminaRegen = 32.0f;  // per second
    static constexpr float kStaminaDelay = 0.6f;   // seconds after spending before it regenerates
    static constexpr float kManaRegen = 6.0f;
    static constexpr float kManaDelay = 1.2f;
    static constexpr float kRecoverShare = 0.3f;   // exhaustion ends at this share of the max

    float health = 100.0f, maxHealth = 100.0f;
    float stamina = 100.0f, maxStamina = 100.0f;
    float mana = 100.0f, maxMana = 100.0f;
    float staminaWait = 0.0f;  // seconds before stamina regenerates
    float manaWait = 0.0f;
    bool exhausted = false;

    bool dead() const { return health <= 0.0f; }
    // Spends stamina for an action: false (nothing spent) while exhausted. Spending more
    // than is left empties it and exhausts the player.
    bool spendStamina(float amount) {
        if (amount <= 0.0f) return true;
        if (exhausted || stamina <= 0.0f) return false;
        stamina -= amount;
        staminaWait = kStaminaDelay;
        if (stamina <= 0.0f) {
            stamina = 0.0f;
            exhausted = true;
        }
        return true;
    }
    // Continuous drain (sprinting): false once there's none left.
    bool drainStamina(float amount) {
        if (exhausted) return false;
        stamina = std::max(0.0f, stamina - amount);
        staminaWait = std::max(staminaWait, kStaminaDelay * 0.5f);
        if (stamina <= 0.0f) exhausted = true;
        return !exhausted;
    }
    // Spells need all of their cost.
    bool spendMana(float amount) {
        if (amount <= 0.0f) return true;
        if (mana < amount) return false;
        mana -= amount;
        manaWait = kManaDelay;
        return true;
    }
    // Returns the health actually lost.
    float damage(float amount) {
        if (amount <= 0.0f || dead()) return 0.0f;
        const float taken = std::min(health, amount);
        health -= taken;
        return taken;
    }
    void tick(float dt) {
        staminaWait = std::max(0.0f, staminaWait - dt);
        manaWait = std::max(0.0f, manaWait - dt);
        if (staminaWait <= 0.0f) stamina = std::min(maxStamina, stamina + kStaminaRegen * dt);
        if (manaWait <= 0.0f) mana = std::min(maxMana, mana + kManaRegen * dt);
        if (exhausted && stamina >= maxStamina * kRecoverShare) exhausted = false;
    }
    void restore() {
        health = maxHealth;
        stamina = maxStamina;
        mana = maxMana;
        staminaWait = manaWait = 0.0f;
        exhausted = false;
    }
};

// Defeat and coming back: Alive -> Falling (the body falls over) -> Defeated (the screen
// is dark, "You were defeated") -> Returning (moved to the respawn point, fading back in)
// -> Alive. Pure.
struct PlayerLife {
    enum class Stage { Alive, Falling, Defeated, Returning };
    enum class Event { None, Respawn, Revived };

    static constexpr float kFallSeconds = 1.3f;
    static constexpr float kDefeatedSeconds = 3.0f;
    static constexpr float kReturnSeconds = 1.2f;

    Stage stage = Stage::Alive;
    float timer = 0.0f;  // seconds into the stage

    bool alive() const { return stage == Stage::Alive; }
    void die() {
        if (stage != Stage::Alive) return;
        stage = Stage::Falling;
        timer = 0.0f;
    }
    // Respawn: on the tick to move the player and restore them (the screen is black).
    // Revived: on the tick control comes back.
    Event tick(float dt) {
        if (stage == Stage::Alive) return Event::None;
        timer += dt;
        switch (stage) {
            case Stage::Falling:
                if (timer >= kFallSeconds) {
                    stage = Stage::Defeated;
                    timer = 0.0f;
                }
                return Event::None;
            case Stage::Defeated:
                if (timer < kDefeatedSeconds) return Event::None;
                stage = Stage::Returning;
                timer = 0.0f;
                return Event::Respawn;
            case Stage::Returning:
                if (timer < kReturnSeconds) return Event::None;
                stage = Stage::Alive;
                timer = 0.0f;
                return Event::Revived;
            case Stage::Alive: break;
        }
        return Event::None;
    }
    // 0..1: how far the body has fallen (the death pose); 0 while alive or returning.
    float fall() const {
        if (stage == Stage::Falling) return std::min(1.0f, timer / (kFallSeconds * 0.55f));
        return stage == Stage::Defeated ? 1.0f : 0.0f;
    }
    // 0..1: how dark the screen is.
    float darkness() const {
        switch (stage) {
            case Stage::Alive: return 0.0f;
            case Stage::Falling: return 0.75f * std::clamp((timer - 0.5f) / (kFallSeconds - 0.5f), 0.0f, 1.0f);
            case Stage::Defeated: return 0.75f + 0.25f * std::clamp((timer - (kDefeatedSeconds - 0.6f)) / 0.6f, 0.0f, 1.0f);
            case Stage::Returning: return 1.0f - std::clamp(timer / kReturnSeconds, 0.0f, 1.0f);
        }
        return 0.0f;
    }
    // 0..1: the "You were defeated" text.
    float message() const {
        if (stage == Stage::Falling) return std::clamp((timer - 0.8f) / 0.5f, 0.0f, 1.0f);
        if (stage == Stage::Defeated) return 1.0f - std::clamp((timer - (kDefeatedSeconds - 0.5f)) / 0.5f, 0.0f, 1.0f);
        return 0.0f;
    }
};

}  // namespace rpg
