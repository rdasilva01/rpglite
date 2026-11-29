#include "game/character/character_db.h"

#include <algorithm>
#include <utility>

#include "engine/core/file.h"
#include "engine/core/log.h"
#include "engine/core/text.h"

namespace rpg {
namespace {

constexpr std::string_view kFeatureKinds[] = {"ears", "horns", "tail", "wings", "tusks", "beard"};
constexpr std::string_view kEarShapes[] = {"round", "pointed", "cat", "fox", "bunny", "goat"};
constexpr std::string_view kHornShapes[] = {"nubs", "swept", "curved", "antlers"};
constexpr std::string_view kTailShapes[] = {"cat", "fox", "lizard", "bunny"};
constexpr std::string_view kWingShapes[] = {"dragon", "fairy"};
constexpr std::string_view kTuskShapes[] = {"small", "long"};
constexpr std::string_view kBeardShapes[] = {"full", "short", "braided"};

constexpr std::string_view kHairPieces[] = {"cap",   "tuft",  "fringe", "bob",      "long",  "ponytail",
                                            "bun",   "spikes", "braids", "pigtails", "mohawk"};
static_assert(std::size(kHairPieces) == static_cast<std::size_t>(HairPieceKind::Count));

constexpr std::string_view kSlotNames[] = {"head", "chest", "legs", "feet", "hands", "back"};
static_assert(std::size(kSlotNames) == kSlotCount);

struct PieceInfo {
    std::string_view name;
    Slot slot;
};
constexpr PieceInfo kPieces[] = {
    {"none", Slot::Chest},
    {"shirt", Slot::Chest},     {"tunic", Slot::Chest},     {"robe", Slot::Chest},   {"vest", Slot::Chest},
    {"padded", Slot::Chest},    {"dress", Slot::Chest},     {"apron", Slot::Chest},
    {"pants", Slot::Legs},      {"shorts", Slot::Legs},     {"skirt", Slot::Legs},
    {"shoes", Slot::Feet},      {"boots", Slot::Feet},
    {"gloves", Slot::Hands},
    {"hood", Slot::Head},       {"wizard_hat", Slot::Head}, {"cap", Slot::Head},     {"bandana", Slot::Head},
    {"helmet", Slot::Head},     {"straw_hat", Slot::Head},  {"circlet", Slot::Head},
    {"cape", Slot::Back},       {"cloak", Slot::Back},      {"quiver", Slot::Back},  {"backpack", Slot::Back},
};
static_assert(std::size(kPieces) == static_cast<std::size_t>(PieceKind::Count));

template <std::size_t N>
int indexOf(const std::string_view (&names)[N], std::string_view word) {
    for (std::size_t i = 0; i < N; ++i) {
        if (names[i] == word) return static_cast<int>(i);
    }
    return -1;
}

template <std::size_t N>
std::string joined(const std::string_view (&names)[N]) {
    std::string out;
    for (std::size_t i = 0; i < N; ++i) {
        if (i > 0) out += '|';
        out += names[i];
    }
    return out;
}

std::optional<Pal> parsePal(std::string_view word) {
    for (std::size_t i = 0; i < kPalette.size(); ++i) {
        if (kPalette[i].name == word) return static_cast<Pal>(i);
    }
    return std::nullopt;
}

// "key=value" words after the first one or two.
struct Params {
    std::vector<std::pair<std::string_view, std::string_view>> values;
    std::string badWord;  // a word without '='
};
Params splitParams(std::span<const std::string_view> words) {
    Params p;
    for (const std::string_view w : words) {
        const std::size_t eq = w.find('=');
        if (eq == std::string_view::npos || eq == 0 || eq + 1 == w.size()) {
            if (p.badWord.empty()) p.badWord = std::string(w);
            continue;
        }
        p.values.emplace_back(w.substr(0, eq), w.substr(eq + 1));
    }
    return p;
}

}  // namespace

class CharacterParser {
public:
    CharacterParser(CharacterDb& out, std::vector<std::string>& errors) : out_(out), errors_(errors) {}

    void parseLine(int lineNumber, std::string_view raw) {
        line_ = lineNumber;
        const std::string_view text = engine::trim(engine::stripComment(raw));
        const std::vector<std::string_view> words = engine::splitWords(text);
        if (words.empty()) return;
        const std::string_view key = words[0];
        const std::string_view rest = engine::trim(text.substr(key.size()));

        if (key == "haircolor") return hairColor(words);
        if (key == "race") return start(words, Block::Race);
        if (key == "hairstyle") return start(words, Block::HairStyle);
        if (key == "class") return start(words, Block::Class);
        if (key == "role") return start(words, Block::Role);
        if (block_ == Block::None) return error("expected 'race', 'hairstyle', 'class' or 'role', got '" + std::string(key) + "'");
        if (key == "name") {
            if (rest.empty()) return error("expected 'name <display name>'");
            return setName(std::string(rest));
        }
        switch (block_) {
            case Block::Race: return raceKey(key, words);
            case Block::HairStyle: return hairKey(key, words);
            case Block::Class:
            case Block::Role: return outfitKey(key, words);
            case Block::None: break;
        }
    }

    void finish() {
        // Hair styles named by races must exist.
        for (const auto& [line, race, style] : styleRefs_) {
            if (!out_.hairStyle(style)) {
                errors_.push_back("line " + std::to_string(line) + ": race '" + race + "' names hair style '" + style +
                                  "', which isn't defined");
            }
        }
        for (const RaceDef& race : out_.races()) {
            const auto missing = [&](const char* what) {
                errors_.push_back("race '" + race.id + "' has no " + what);
            };
            if (race.skins.empty()) missing("skin colors ('skin <Pal> ...')");
            if (race.eyes.empty()) missing("eye colors ('eyes <Pal> ...')");
            if (race.hairColors.empty()) missing("hair colors ('hair <material> ...')");
        }
        if (out_.races().empty()) errors_.push_back("no races defined");
        if (out_.hairStyles().empty()) errors_.push_back("no hair styles defined");
        if (out_.classes().empty()) errors_.push_back("no classes defined");
    }

private:
    enum class Block { None, Race, HairStyle, Class, Role };

    void error(const std::string& message) { errors_.push_back("line " + std::to_string(line_) + ": " + message); }

    bool idTaken(std::string_view id, Block block) const {
        if (block == Block::Race) return out_.race(id) != nullptr;
        if (block == Block::HairStyle) return out_.hairStyle(id) != nullptr;
        return out_.outfit(id) != nullptr;
    }

    // haircolor <material> brows=<color>
    void hairColor(const std::vector<std::string_view>& words) {
        if (words.size() != 3) return error("expected 'haircolor <material> brows=<color>'");
        const Params params = splitParams(std::span(words).subspan(2));
        if (!params.badWord.empty()) return error("expected key=value, got '" + params.badWord + "'");
        for (const auto& [k, v] : params.values) {
            if (k != "brows") return error("haircolor has no '" + std::string(k) + "' (has: brows)");
            const std::optional<Pal> color = parsePal(v);
            if (!color) return error("unknown palette color '" + std::string(v) + "'");
            out_.setBrowColor(std::string(words[1]), *color);
        }
    }

    void start(const std::vector<std::string_view>& words, Block block) {
        block_ = Block::None;
        static constexpr const char* kWords[] = {"", "race", "hairstyle", "class", "role"};
        const char* word = kWords[static_cast<int>(block)];
        if (words.size() != 2) return error(std::string("expected '") + word + " <id>'");
        const std::string id(words[1]);
        if (idTaken(id, block)) return error(std::string(word) + " '" + id + "' is defined twice");
        block_ = block;
        if (block == Block::Race) {
            RaceDef race;
            race.id = id;
            race.name = id;
            out_.addRace(std::move(race));
        } else if (block == Block::HairStyle) {
            out_.addHairStyle({id, id, {}});
        } else {
            OutfitDef outfit;
            outfit.id = id;
            outfit.name = id;
            outfit.role = block == Block::Role;
            out_.addOutfit(std::move(outfit));
        }
    }

    // The block being filled is always the last one added of its kind.
    RaceDef& race() { return out_.races_.back(); }
    HairStyleDef& style() { return out_.hairStyles_.back(); }
    OutfitDef& outfit() { return out_.outfits_.back(); }

    void setName(std::string name) {
        if (block_ == Block::Race) race().name = std::move(name);
        if (block_ == Block::HairStyle) style().name = std::move(name);
        if (block_ == Block::Class || block_ == Block::Role) outfit().name = std::move(name);
    }

    bool number(std::string_view text, float lo, float hi, float& out, const std::string& what) {
        const std::optional<float> v = engine::parseFloat(text);
        if (!v || *v < lo || *v > hi) {
            error("expected " + what + " between " + shortNumber(lo) + " and " + shortNumber(hi) + ", got '" +
                  std::string(text) + "'");
            return false;
        }
        out = *v;
        return true;
    }
    static std::string shortNumber(float v) {
        std::string s = std::to_string(v);
        while (!s.empty() && s.back() == '0') s.pop_back();
        if (!s.empty() && s.back() == '.') s.pop_back();
        return s;
    }

    void palList(const std::vector<std::string_view>& words, std::vector<Pal>& out, const char* key) {
        if (words.size() < 2) return error(std::string("expected '") + key + " <palette color> ...'");
        out.clear();
        for (std::size_t i = 1; i < words.size(); ++i) {
            const std::optional<Pal> pal = parsePal(words[i]);
            if (!pal) return error("unknown color '" + std::string(words[i]) + "' (see game/palette.h)");
            out.push_back(*pal);
        }
    }

    void raceKey(std::string_view key, const std::vector<std::string_view>& words) {
        RaceDef& r = race();
        if (key == "height") {
            float h = 0.0f;
            if (words.size() != 2) return error("expected 'height <meters>'");
            if (number(words[1], 0.5f, 3.0f, h, "a height")) r.height = h;
        } else if (key == "weight") {
            float w = 0.0f;
            if (words.size() != 2) return error("expected 'weight <number>'");
            if (number(words[1], 0.0f, 100.0f, w, "a weight")) r.weight = w;
        } else if (key == "proportions") {
            const Params p = splitParams(std::span(words).subspan(1));
            if (!p.badWord.empty()) return error("expected key=value, got '" + p.badWord + "'");
            for (const auto& [k, v] : p.values) {
                float* target = k == "head" ? &r.head
                                : k == "width" ? &r.torsoWidth
                                : k == "torso" ? &r.torsoHeight
                                : k == "legs"  ? &r.legs
                                : k == "arms"  ? &r.arms
                                : k == "limbs" ? &r.limbs
                                               : nullptr;
                if (!target) return error("unknown proportion '" + std::string(k) + "' (head width torso legs arms limbs)");
                if (!number(v, 0.4f, 2.0f, *target, "a proportion")) return;
            }
        } else if (key == "skin") {
            palList(words, r.skins, "skin");
        } else if (key == "eyes") {
            palList(words, r.eyes, "eyes");
        } else if (key == "blush") {
            palList(words, r.blush, "blush");
        } else if (key == "hair") {
            if (words.size() < 2) return error("expected 'hair <material> ...'");
            r.hairColors.assign(words.begin() + 1, words.end());
        } else if (key == "styles") {
            if (words.size() < 2) return error("expected 'styles <hair style id> ...'");
            r.hairStyles.assign(words.begin() + 1, words.end());
            for (const std::string& s : r.hairStyles) styleRefs_.push_back({line_, r.id, s});
        } else if (key == "feature") {
            feature(words);
        } else {
            error("unknown race key '" + std::string(key) + "' (name height proportions weight skin eyes blush hair styles feature)");
        }
    }

    void feature(const std::vector<std::string_view>& words) {
        if (words.size() < 3) return error("expected 'feature <kind> <shape> [size=..] [chance=..] [paint=..] [accent=..]'");
        const int kind = indexOf(kFeatureKinds, words[1]);
        if (kind < 0) return error("unknown feature '" + std::string(words[1]) + "' (" + joined(kFeatureKinds) + ")");
        Feature f;
        f.kind = static_cast<FeatureKind>(kind);
        const std::span<const std::string_view> shapes = featureShapes(f.kind);
        const auto shape = std::find(shapes.begin(), shapes.end(), words[2]);
        if (shape == shapes.end()) {
            std::string list;
            for (const std::string_view s : shapes) list += (list.empty() ? "" : "|") + std::string(s);
            return error("unknown " + std::string(words[1]) + " shape '" + std::string(words[2]) + "' (" + list + ")");
        }
        f.shape = static_cast<int>(shape - shapes.begin());
        if (f.kind == FeatureKind::Beard || f.kind == FeatureKind::Tusks) f.paint = f.kind == FeatureKind::Beard ? Dye::hair() : Dye::ofColor(Pal::Cream);
        if (f.kind == FeatureKind::Horns) f.paint = Dye::ofColor(Pal::Cream);
        if (f.kind == FeatureKind::Tail && f.shape == static_cast<int>(TailShape::Fox)) f.paint = Dye::hair();
        const Params p = splitParams(std::span(words).subspan(3));
        if (!p.badWord.empty()) return error("expected key=value, got '" + p.badWord + "'");
        for (const auto& [k, v] : p.values) {
            if (k == "size") {
                if (!number(v, 0.1f, 4.0f, f.size, "a size")) return;
            } else if (k == "chance") {
                if (!number(v, 0.0f, 1.0f, f.chance, "a chance")) return;
            } else if (k == "paint" || k == "accent") {
                const std::optional<Dye> paint = parseDye(v);
                if (!paint) return error("bad paint '" + std::string(v) + "'");
                (k == "paint" ? f.paint : f.accent) = *paint;
            } else {
                return error("unknown feature key '" + std::string(k) + "' (size chance paint accent)");
            }
        }
        race().features.push_back(std::move(f));
    }

    void hairKey(std::string_view key, const std::vector<std::string_view>& words) {
        if (key != "piece") return error("unknown hair style key '" + std::string(key) + "' (name piece)");
        if (words.size() < 2) return error("expected 'piece <kind> [size=..] [length=..] [count=..]'");
        const int kind = indexOf(kHairPieces, words[1]);
        if (kind < 0) return error("unknown hair piece '" + std::string(words[1]) + "' (" + joined(kHairPieces) + ")");
        HairPiece piece;
        piece.kind = static_cast<HairPieceKind>(kind);
        const Params p = splitParams(std::span(words).subspan(2));
        if (!p.badWord.empty()) return error("expected key=value, got '" + p.badWord + "'");
        for (const auto& [k, v] : p.values) {
            if (k == "size") {
                if (!number(v, 0.2f, 3.0f, piece.size, "a size")) return;
            } else if (k == "length") {
                if (!number(v, 0.2f, 3.0f, piece.length, "a length")) return;
            } else if (k == "count") {
                const std::optional<int> c = engine::parseInt(v);
                if (!c || *c < 1 || *c > 16) return error("expected count=1..16");
                piece.count = *c;
            } else {
                return error("unknown hair piece key '" + std::string(k) + "' (size length count)");
            }
        }
        style().pieces.push_back(piece);
    }

    void outfitKey(std::string_view key, const std::vector<std::string_view>& words) {
        const int slot = indexOf(kSlotNames, key);
        if (slot < 0) return error("unknown key '" + std::string(key) + "' (name " + joined(kSlotNames) + ")");
        if (words.size() < 2) return error("expected '" + std::string(key) + " <piece> [main=..] [trim=..] [accent=..] [chance=..] [length=..]'");
        OutfitPiece piece;
        int kind = -1;
        for (std::size_t i = 0; i < std::size(kPieces); ++i) {
            if (kPieces[i].name == words[1]) kind = static_cast<int>(i);
        }
        if (kind < 0) return error("unknown piece '" + std::string(words[1]) + "'");
        piece.kind = static_cast<PieceKind>(kind);
        if (piece.kind != PieceKind::None && pieceSlot(piece.kind) != static_cast<Slot>(slot)) {
            return error("'" + std::string(words[1]) + "' goes in the " + std::string(slotName(pieceSlot(piece.kind))) +
                         " slot, not " + std::string(key));
        }
        const Params p = splitParams(std::span(words).subspan(2));
        if (!p.badWord.empty()) return error("expected key=value, got '" + p.badWord + "'");
        for (const auto& [k, v] : p.values) {
            if (k == "main" || k == "trim" || k == "accent") {
                std::vector<Dye>& list = k == "main" ? piece.main : (k == "trim" ? piece.trim : piece.accent);
                std::string_view options = v;
                while (!options.empty()) {
                    const std::size_t bar = options.find('|');
                    const std::string_view word = options.substr(0, bar);
                    const std::optional<Dye> paint = parseDye(word);
                    if (!paint) return error("bad paint '" + std::string(word) + "' (a palette color, a material, skin or hair)");
                    list.push_back(*paint);
                    options = bar == std::string_view::npos ? std::string_view{} : options.substr(bar + 1);
                }
            } else if (k == "chance") {
                if (!number(v, 0.0f, 1.0f, piece.chance, "a chance")) return;
            } else if (k == "length") {
                if (!number(v, 0.2f, 3.0f, piece.length, "a length")) return;
            } else {
                return error("unknown piece key '" + std::string(k) + "' (main trim accent chance length)");
            }
        }
        outfit().slots[static_cast<std::size_t>(slot)].push_back(std::move(piece));
    }

    struct StyleRef {
        int line;
        std::string race;
        std::string style;
    };

    CharacterDb& out_;
    std::vector<std::string>& errors_;
    Block block_ = Block::None;
    int line_ = 0;
    std::vector<StyleRef> styleRefs_;
};

std::optional<Dye> parseDye(std::string_view word) {
    if (word.empty()) return std::nullopt;
    if (word == "skin") return Dye::skin();
    if (word == "hair") return Dye::hair();
    if (const std::optional<Pal> pal = parsePal(word)) return Dye::ofColor(*pal);
    // Material names are lowercase words; capitalized ones would be misspelled colors.
    if (word[0] < 'a' || word[0] > 'z') return std::nullopt;
    for (const char c : word) {
        if (!((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_')) return std::nullopt;
    }
    return Dye::ofMaterial(std::string(word));
}

std::string_view featureKindName(FeatureKind kind) {
    const auto i = static_cast<std::size_t>(kind);
    return i < std::size(kFeatureKinds) ? kFeatureKinds[i] : "";
}

std::span<const std::string_view> featureShapes(FeatureKind kind) {
    switch (kind) {
        case FeatureKind::Ears: return kEarShapes;
        case FeatureKind::Horns: return kHornShapes;
        case FeatureKind::Tail: return kTailShapes;
        case FeatureKind::Wings: return kWingShapes;
        case FeatureKind::Tusks: return kTuskShapes;
        case FeatureKind::Beard: return kBeardShapes;
        case FeatureKind::Count: break;
    }
    return {};
}

std::string_view hairPieceName(HairPieceKind kind) {
    const auto i = static_cast<std::size_t>(kind);
    return i < std::size(kHairPieces) ? kHairPieces[i] : "";
}

std::string_view slotName(Slot slot) {
    const auto i = static_cast<std::size_t>(slot);
    return i < kSlotCount ? kSlotNames[i] : "";
}

std::string_view pieceKindName(PieceKind kind) {
    const auto i = static_cast<std::size_t>(kind);
    return i < std::size(kPieces) ? kPieces[i].name : "";
}

Slot pieceSlot(PieceKind kind) {
    const auto i = static_cast<std::size_t>(kind);
    return i < std::size(kPieces) ? kPieces[i].slot : Slot::Chest;
}

bool CharacterDb::parse(std::string_view text, CharacterDb& out, std::vector<std::string>& errors) {
    out = CharacterDb{};
    const std::size_t before = errors.size();
    CharacterParser parser(out, errors);
    engine::forEachLine(text, [&](int number, std::string_view line) { parser.parseLine(number, line); });
    parser.finish();
    return errors.size() == before;
}

const RaceDef* CharacterDb::race(std::string_view id) const {
    for (const RaceDef& r : races_) {
        if (r.id == id) return &r;
    }
    return nullptr;
}

const HairStyleDef* CharacterDb::hairStyle(std::string_view id) const {
    for (const HairStyleDef& h : hairStyles_) {
        if (h.id == id) return &h;
    }
    return nullptr;
}

const OutfitDef* CharacterDb::outfit(std::string_view id) const {
    for (const OutfitDef& o : outfits_) {
        if (o.id == id) return &o;
    }
    return nullptr;
}

std::vector<const OutfitDef*> CharacterDb::classes() const {
    std::vector<const OutfitDef*> out;
    for (const OutfitDef& o : outfits_) {
        if (!o.role) out.push_back(&o);
    }
    return out;
}

std::vector<const OutfitDef*> CharacterDb::roles() const {
    std::vector<const OutfitDef*> out;
    for (const OutfitDef& o : outfits_) {
        if (o.role) out.push_back(&o);
    }
    return out;
}

Pal CharacterDb::browColor(std::string_view hairMaterial) const {
    for (const auto& [material, color] : brows_) {
        if (material == hairMaterial) return color;
    }
    return Pal::Umber;
}

void CharacterDb::setBrowColor(std::string hairMaterial, Pal color) {
    for (auto& [material, c] : brows_) {
        if (material == hairMaterial) {
            c = color;
            return;
        }
    }
    brows_.emplace_back(std::move(hairMaterial), color);
}

std::vector<std::string> CharacterDb::materials() const {
    std::vector<std::string> out;
    const auto add = [&](const Dye& p) {
        if (p.kind == Dye::Kind::Material) out.push_back(p.material);
    };
    for (const RaceDef& r : races_) {
        for (const std::string& h : r.hairColors) out.push_back(h);
        for (const Feature& f : r.features) {
            add(f.paint);
            add(f.accent);
        }
    }
    for (const OutfitDef& o : outfits_) {
        for (const auto& slot : o.slots) {
            for (const OutfitPiece& piece : slot) {
                for (const auto* list : {&piece.main, &piece.trim, &piece.accent}) {
                    for (const Dye& p : *list) add(p);
                }
            }
        }
    }
    std::sort(out.begin(), out.end());
    out.erase(std::unique(out.begin(), out.end()), out.end());
    return out;
}

bool Characters::load(const std::string& path) {
    const std::optional<std::string> text = engine::readTextFile(path);
    if (!text) return false;
    CharacterDb db;
    std::vector<std::string> errors;
    if (!CharacterDb::parse(*text, db, errors)) {
        for (const std::string& e : errors) engine::logError("%s %s", path.c_str(), e.c_str());
        engine::logError("characters not reloaded: fix the errors above and press F5");
        return false;
    }
    engine::logInfo("characters: %d races, %d hair styles, %d classes, %d roles", static_cast<int>(db.races().size()),
                    static_cast<int>(db.hairStyles().size()), static_cast<int>(db.classes().size()),
                    static_cast<int>(db.roles().size()));
    db_ = std::move(db);
    return true;
}

}  // namespace rpg
