#pragma once

#include <array>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "game/palette.h"

namespace rpg {

// --- what data/characters.txt describes -------------------------------------------------------
//
// A character's look is assembled from parts: a race (body proportions, skin, eyes, hair
// colors, features such as ears, horns, tails and wings), a hair style, and an outfit (a
// class's base clothes, or a villager role's). The shapes behind every kind below are
// built in C++ (character_builder.cpp); the data file picks and parameterizes them.

// How a part is painted: a palette color, a material from data/materials.txt, or the
// character's own skin or hair. Written in the data file as a Pal name ("Rose"), a
// material name ("cloth_sky"), "skin" or "hair".
struct Dye {
    enum class Kind : std::uint8_t { Color, Material, Skin, Hair };
    Kind kind = Kind::Color;
    Pal color = Pal::Stone;
    std::string material;

    static Dye ofColor(Pal c) { return {Kind::Color, c, {}}; }
    static Dye ofMaterial(std::string name) { return {Kind::Material, Pal::Stone, std::move(name)}; }
    static Dye skin() { return {Kind::Skin, Pal::Stone, {}}; }
    static Dye hair() { return {Kind::Hair, Pal::Stone, {}}; }
    bool operator==(const Dye&) const = default;
};
std::optional<Dye> parseDye(std::string_view word);

// --- races ---------------------------------------------------------------------------------

enum class FeatureKind : std::uint8_t { Ears, Horns, Tail, Wings, Tusks, Beard, Count };
// The shape of a feature, per kind (see kFeatureShapes for the names).
enum class EarShape : std::uint8_t { Round, Pointed, Cat, Fox, Bunny, Goat };
enum class HornShape : std::uint8_t { Nubs, Swept, Curved, Antlers };
enum class TailShape : std::uint8_t { Cat, Fox, Lizard, Bunny };
enum class WingShape : std::uint8_t { Dragon, Fairy };
enum class TuskShape : std::uint8_t { Small, Long };
enum class BeardShape : std::uint8_t { Full, Short, Braided };

std::string_view featureKindName(FeatureKind kind);
// The shape names for a feature kind, in enum order: ears round|pointed|cat|fox|bunny|goat...
std::span<const std::string_view> featureShapes(FeatureKind kind);

struct Feature {
    FeatureKind kind = FeatureKind::Ears;
    int shape = 0;          // EarShape, HornShape... by kind
    float size = 1.0f;      // scale of the shape
    float chance = 1.0f;    // how many of the race have it (beards: 0.6...)
    Dye paint = Dye::skin();
    Dye accent = Dye::ofColor(Pal::Pink);  // inner ear, tail tip, wing membrane
};

struct RaceDef {
    std::string id;
    std::string name;
    float height = 1.45f;  // meters, top of the head (the figure is scaled to fit)
    // Proportions, relative to a human: head size, torso width and height, leg and arm
    // length, and limb thickness.
    float head = 1.0f;
    float torsoWidth = 1.0f;
    float torsoHeight = 1.0f;
    float legs = 1.0f;
    float arms = 1.0f;
    float limbs = 1.0f;
    float weight = 1.0f;  // how common villagers of this race are
    std::vector<Pal> skins;
    std::vector<Pal> eyes;
    std::vector<Pal> blush;  // cheeks (one per skin, or one for all)
    std::vector<std::string> hairColors;  // materials (hair_brown...)
    std::vector<std::string> hairStyles;  // hair style ids; empty: every style
    std::vector<Feature> features;
};

// --- hair --------------------------------------------------------------------------------

enum class HairPieceKind : std::uint8_t {
    Cap,       // the round mass of hair around the head: the face pokes out of its front
    Tuft,      // a small lock on top
    Fringe,    // bangs over the forehead
    Bob,       // side masses down to the jaw
    Long,      // a mass falling down the back to the shoulders
    Ponytail,  // tied at the back, swaying
    Bun,       // a ball on top
    Spikes,    // cones all over
    Braids,    // two braids hanging behind the shoulders
    Pigtails,  // two bunches at the sides
    Mohawk,    // a crest front to back
    Count
};
std::string_view hairPieceName(HairPieceKind kind);

struct HairPiece {
    HairPieceKind kind = HairPieceKind::Cap;
    float size = 1.0f;
    float length = 1.0f;
    int count = 0;  // spikes; 0 = default
};

struct HairStyleDef {
    std::string id;
    std::string name;
    std::vector<HairPiece> pieces;
};

// --- outfits -----------------------------------------------------------------------------

// Equipment slots. Outfits fill them with pieces; equipped items replace pieces (game/equipment).
enum class Slot : std::uint8_t { Head, Chest, Legs, Feet, Hands, Back, Count };
inline constexpr std::size_t kSlotCount = static_cast<std::size_t>(Slot::Count);
std::string_view slotName(Slot slot);

enum class PieceKind : std::uint8_t {
    None,
    // chest
    Shirt, Tunic, Robe, Vest, Padded, Dress, Apron,
    // legs
    Pants, Shorts, Skirt,
    // feet
    Shoes, Boots,
    // hands
    Gloves,
    // head
    Hood, WizardHat, Cap, Bandana, Helmet, StrawHat, Circlet,
    // back
    Cape, Cloak, Quiver, Backpack,
    Count
};
std::string_view pieceKindName(PieceKind kind);
Slot pieceSlot(PieceKind kind);  // the slot a kind belongs in (None: Chest)

// One piece of clothing. Each paint is a list of options; a villager's look picks one
// (Appearance::variation), the player gets the first.
struct OutfitPiece {
    PieceKind kind = PieceKind::None;
    std::vector<Dye> main;    // the cloth
    std::vector<Dye> trim;    // belt, collar, cuffs, hem, brim; vest: the shirt under it
    std::vector<Dye> accent;  // sash, apron, gem, feather, shoulder pads
    float chance = 1.0f;        // villagers: how often they wear it at all
    float length = 1.0f;        // robes, capes, skirts, hoods: longer or shorter
};

// What a class or villager role wears with nothing equipped. Several pieces for one slot
// are alternatives (villagers pick one).
struct OutfitDef {
    std::string id;
    std::string name;
    bool role = false;  // a villager role, not a playable class
    std::array<std::vector<OutfitPiece>, kSlotCount> slots;
};

// --- the database --------------------------------------------------------------------------

class CharacterDb {
public:
    // Parses the format documented at the top of data/characters.txt. Each bad line adds
    // one message to `errors` ("line 12: ..."); false if there were any (`out` is then
    // incomplete).
    static bool parse(std::string_view text, CharacterDb& out, std::vector<std::string>& errors);

    const RaceDef* race(std::string_view id) const;
    const HairStyleDef* hairStyle(std::string_view id) const;
    const OutfitDef* outfit(std::string_view id) const;  // classes and roles

    std::span<const RaceDef> races() const { return races_; }
    std::span<const HairStyleDef> hairStyles() const { return hairStyles_; }
    std::span<const OutfitDef> outfits() const { return outfits_; }
    std::vector<const OutfitDef*> classes() const;
    std::vector<const OutfitDef*> roles() const;
    bool empty() const { return races_.empty(); }

    // Every material the data refers to (hair colors and outfit paints), for checking
    // them against data/materials.txt.
    std::vector<std::string> materials() const;

    // The flat color of brows for a hair color (a material): its `haircolor` line, else Umber.
    Pal browColor(std::string_view hairMaterial) const;

    // For tests and code-made data.
    void addRace(RaceDef race) { races_.push_back(std::move(race)); }
    void addHairStyle(HairStyleDef style) { hairStyles_.push_back(std::move(style)); }
    void addOutfit(OutfitDef outfit) { outfits_.push_back(std::move(outfit)); }
    void setBrowColor(std::string hairMaterial, Pal color);

private:
    friend class CharacterParser;
    std::vector<RaceDef> races_;
    std::vector<HairStyleDef> hairStyles_;
    std::vector<OutfitDef> outfits_;
    std::vector<std::pair<std::string, Pal>> brows_;  // hair material -> brow color
};

// The game's character data: data/characters.txt. F5 reloads it.
class Characters {
public:
    // On any error it logs every problem, keeps the previous data and returns false.
    bool load(const std::string& path);
    const CharacterDb& db() const { return db_; }

private:
    CharacterDb db_;
};

}  // namespace rpg
