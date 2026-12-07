#include "game/creatures/creature_db.h"

#include <algorithm>
#include <atomic>
#include <cctype>
#include <utility>

#include "engine/core/file.h"
#include "engine/core/log.h"
#include "engine/core/text.h"
#include "engine/math/scalar.h"
#include "game/creatures/creature_genes.h"

namespace rpg {
namespace {

constexpr std::string_view kKinds[] = {"animal", "monster"};
constexpr std::string_view kCoatNames[] = {"plain", "fur", "feathers", "scales"};
static_assert(std::size(kCoatNames) == static_cast<std::size_t>(kCoats));
constexpr std::string_view kTempers[] = {"passive", "skittish", "neutral", "aggressive"};
constexpr std::string_view kGroups[] = {"alone", "herd", "flock", "pack"};
constexpr std::string_view kGrounds[] = {"grass", "dirt", "sand", "rock", "snow"};
constexpr std::string_view kSettlementKinds[] = {"hut", "village", "town"};
constexpr std::string_view kElementPartNames[] = {"speckles", "crescent", "disc", "rays", "arc"};
constexpr std::string_view kElementShapes[] = {"none", "flames", "feathers", "stone", "bolts", "fins"};
static_assert(std::size(kElementShapes) == static_cast<std::size_t>(ElementShape::Count));
static_assert(std::size(kElementPartNames) == kElementParts);
constexpr std::string_view kAuras[] = {"none", "embers", "snow", "sparks", "motes", "leaves", "dust", "drops", "steam", "gusts"};
static_assert(std::size(kAuras) == static_cast<std::size_t>(ElementAura::Count));
constexpr std::string_view kElementColors[] = {"main", "light", "dark"};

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

std::string joined(std::span<const std::string_view> names) {
    std::string out;
    for (const std::string_view n : names) out += (out.empty() ? "" : "|") + std::string(n);
    return out;
}

struct Params {
    std::vector<std::pair<std::string_view, std::string_view>> values;
    std::string badWord;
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

// "0.2-0.7" -> {0.2, 0.7}; "3" -> {3, 3}; "-5-10" -> {-5, 10}.
std::optional<Range> parseFloatRange(std::string_view text) {
    const std::size_t dash = text.size() > 1 ? text.find('-', 1) : std::string_view::npos;
    if (dash == std::string_view::npos) {
        const std::optional<float> v = engine::parseFloat(text);
        if (!v) return std::nullopt;
        return Range{*v, *v};
    }
    const std::optional<float> lo = engine::parseFloat(text.substr(0, dash));
    const std::optional<float> hi = engine::parseFloat(text.substr(dash + 1));
    if (!lo || !hi || *lo > *hi) return std::nullopt;
    return Range{*lo, *hi};
}

// The part a part follows when it isn't painted (-1: a fixed default color).
constexpr int kFallback[] = {
    -1,  // body: Stone
    0,   // belly -> body
    0,   // head -> body
    2,   // snout -> head
    0,   // legs -> body
    4,   // feet -> legs
    2,   // ears -> head
    -1,  // inner: Pink
    -1,  // horns: Cream
    0,   // tail -> body
    1,   // tip -> belly
    -1,  // spots: Umber
    -1,  // wool: Cream
    1,   // mane -> belly
    -1,  // crest: Rose
    0,   // wings -> body
    -1,  // eyes: Black
};
static_assert(std::size(kFallback) == kCreatureColors);

const ColorPicks& defaultPicks(CreatureColor part) {
    static const std::array<ColorPicks, kCreatureColors> kDefaults = [] {
        std::array<ColorPicks, kCreatureColors> out;
        for (std::size_t i = 0; i < kCreatureColors; ++i) {
            out[i] = {geneInfo(colorGene(static_cast<CreatureColor>(i))).neutral};
        }
        return out;
    }();
    return kDefaults[static_cast<std::size_t>(part)];
}

std::string lowered(std::string_view text) {
    std::string out(text);
    for (char& c : out) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return out;
}

void finalize(CreatureDef& c) {
    for (int k = 0; k < c.skeleton.limbs; ++k) {
        LimbPlan& l = c.skeleton.limb[static_cast<std::size_t>(k)];
        l.at = std::clamp(l.at, 0, c.skeleton.spine);
    }
    if (c.looks.empty()) c.looks.push_back({"", 1.0f, {}});
}

}  // namespace

std::string_view temperName(Temper temper) {
    const auto i = static_cast<std::size_t>(temper);
    return i < std::size(kTempers) ? kTempers[i] : "";
}

std::string_view elementPartName(ElementPart part) {
    const auto i = static_cast<std::size_t>(part);
    return i < kElementParts ? kElementPartNames[i] : "";
}

std::string_view coatName(Coat coat) {
    const auto i = static_cast<std::size_t>(coat);
    return i < std::size(kCoatNames) ? kCoatNames[i] : "";
}

std::string coatMaterial(std::string_view coat, Pal color) {
    if (coat.empty() || coat == "plain") return {};
    return std::string(coat) + "_" + lowered(kPalette[static_cast<std::size_t>(color)].name);
}

bool CreatureDef::fierce() const {
    int legs = 0;
    for (int k = 0; k < skeleton.limbs; ++k) legs += skeleton.limb[static_cast<std::size_t>(k)].kind == LimbKind::Leg ? 1 : 0;
    // (...or one of a kind that always shows its fangs.)
    const FamilyPart* teeth = part(CreaturePartKind::Tusks);
    const bool fanged = teeth && teeth->chance >= 1.0f && !teeth->styles.empty() && teeth->styles.front() == static_cast<std::uint8_t>(TuskStyle::Fangs);
    return legs >= 2 && (temper == Temper::Aggressive || fanged);
}

CreatureColor CreatureDef::colorSource(CreatureColor part, int look) const {
    const CreatureLook* l =
        look >= 0 && look < static_cast<int>(looks.size()) ? &looks[static_cast<std::size_t>(look)] : nullptr;
    auto k = static_cast<std::size_t>(part);
    while (true) {
        if ((l && !l->paints[k].empty()) || !paints[k].empty() || kFallback[k] < 0) return static_cast<CreatureColor>(k);
        k = static_cast<std::size_t>(kFallback[k]);
    }
}

const ColorPicks& CreatureDef::colors(CreatureColor part, int look) const {
    const auto k = static_cast<std::size_t>(colorSource(part, look));
    if (look >= 0 && look < static_cast<int>(looks.size()) && !looks[static_cast<std::size_t>(look)].paints[k].empty()) {
        return looks[static_cast<std::size_t>(look)].paints[k];
    }
    return paints[k].empty() ? defaultPicks(static_cast<CreatureColor>(k)) : paints[k];
}

float CreatureDef::menaceShare() const {
    if (menace >= 0.0f) return menace;
    if (settlements == SettlementRule::Near) return 0.0f;
    switch (temper) {
        case Temper::Aggressive: return 1.0f;
        case Temper::Neutral: return 0.8f;
        case Temper::Skittish: return 0.3f;
        default: return 0.2f;
    }
}

float WorldRules::fierceAt(float distance) const {
    const std::size_t n = std::min(fierce.size(), bands.size());
    if (n == 0) return 0.0f;
    for (std::size_t b = n; b-- > 0;) {
        if (distance < bands[b].from) continue;
        if (b + 1 >= n) return fierce[b];
        const float t = (distance - bands[b].from) / std::max(bands[b + 1].from - bands[b].from, 1.0f);
        return engine::lerp(fierce[b], fierce[b + 1], std::clamp(t, 0.0f, 1.0f));
    }
    return fierce[0];
}

const FamilyPart* CreatureDef::part(CreaturePartKind which) const {
    for (const FamilyPart& p : parts) {
        if (p.kind == which && !p.rare) return &p;
    }
    return nullptr;
}

// --- parser ------------------------------------------------------------------------------------

class CreatureParser {
public:
    CreatureParser(CreatureDb& out, std::vector<std::string>& errors) : out_(out), errors_(errors) {}

    void parseLine(int lineNumber, std::string_view raw) {
        line_ = lineNumber;
        const std::string_view text = engine::trim(engine::stripComment(raw));
        const std::vector<std::string_view> words = engine::splitWords(text);
        if (words.empty()) return;
        const std::string_view key = words[0];
        const std::string_view rest = engine::trim(text.substr(key.size()));

        if (key == "creature") return startCreature(words);
        if (key == "element") return startElement(words, false);
        if (key == "aspect") return startElement(words, true);
        if (key == "strength") return strength(words);
        if (key == "world") {
            block_ = Block::World;
            if (words.size() != 1) error("expected 'world' alone on its line");
            return;
        }
        if (block_ == Block::None) {
            return error("expected 'creature <id>', 'element <id>', 'aspect <id>', 'world' or 'strength ...', got '" + std::string(key) + "'");
        }
        if (block_ == Block::Element || block_ == Block::Aspect) return elementKey(key, rest, words);
        if (block_ == Block::World) return worldKey(key, words);
        creatureKey(key, rest, words);
    }

    void finish() {
        for (CreatureDef& c : out_.species_) {
            if (!c.hasBody) errors_.push_back("creature '" + c.id + "' has no 'spine' line");
            finalize(c);
        }
        // The world block's kinds name families, wherever those are defined.
        for (const KindRef& r : kinds_) {
            const int f = out_.indexOf(r.family);
            const std::string at = "line " + std::to_string(r.line) + ": ";
            if (f < 0) {
                errors_.push_back(at + "unknown creature '" + r.family + "'");
            } else if (out_.species_[static_cast<std::size_t>(f)].animal != AnimalKind::None) {
                errors_.push_back(at + "creature '" + r.family + "' has a kind already");
            } else {
                out_.species_[static_cast<std::size_t>(f)].animal = r.kind;
            }
        }
        // ...and so do the families a band always has an animal of.
        for (const BandRef& r : always_) {
            const int f = out_.indexOf(r.family);
            const std::string at = "line " + std::to_string(r.line) + ": ";
            if (f < 0) {
                errors_.push_back(at + "unknown creature '" + r.family + "'");
            } else if (out_.species_[static_cast<std::size_t>(f)].animal == AnimalKind::None) {
                errors_.push_back(at + "creature '" + r.family + "' has no kind (a `kind` line names the families animals are based on)");
            } else if (out_.species_[static_cast<std::size_t>(f)].settlements == SettlementRule::Near) {
                errors_.push_back(at + "creature '" + r.family + "' lives near settlements: no world animal is based on it");
            } else if (!out_.species_[static_cast<std::size_t>(f)].inRange(out_.world_.bands[r.band].from)) {
                errors_.push_back(at + "creature '" + r.family + "' doesn't live that near the spawn (its `range`)");
            } else {
                out_.world_.bands[r.band].always.push_back(f);
            }
        }
        for (const WorldBand& band : out_.world_.bands) {
            if (static_cast<int>(band.always.size()) > band.animals) {
                errors_.push_back("the band from " + shortNumber(band.from) + " m names more families than it has animals");
            }
        }
        std::stable_sort(out_.world_.bands.begin(), out_.world_.bands.end(),
                         [](const WorldBand& a, const WorldBand& b) { return a.from < b.from; });
        if (out_.species_.empty()) errors_.push_back("no creatures defined");
        // Names of other elements, now that all are known.
        for (const PendingRef& r : refs_) {
            std::vector<ElementDef>& list = r.aspect ? out_.aspects_ : out_.elements_;
            int found = -1;
            for (std::size_t i = 1; i < list.size(); ++i) {
                if (list[i].id == r.name) found = static_cast<int>(i);
            }
            const std::string what = r.aspect ? "aspect" : "element";
            if (found < 0) {
                errors_.push_back("line " + std::to_string(r.line) + ": unknown " + what + " '" + r.name + "'");
            } else if (found == static_cast<int>(r.owner) && r.kind != PendingRef::Affinity) {
                errors_.push_back("line " + std::to_string(r.line) + ": an " + what + " can't name itself");
            } else if (r.kind == PendingRef::From) {
                list[r.owner].from.push_back(found);
            } else if (r.kind == PendingRef::Strong) {
                list[r.owner].strong.push_back(found);
            } else {
                CreatureDef& c = out_.species_[r.owner];
                c.affinity.resize(out_.elements_.size(), 1.0f);
                c.affinity[static_cast<std::size_t>(found)] = r.factor;
            }
        }
        for (CreatureDef& c : out_.species_) {
            if (!c.affinity.empty()) c.affinity.resize(out_.elements_.size(), 1.0f);
        }
        // Hybrids are made of base elements, and no two of the same ones. Errors name the
        // line that says so.
        const auto lineOf = [&](bool aspect, std::size_t owner, PendingRef::Kind kind) {
            int line = 0;
            for (const PendingRef& r : refs_) {
                if (r.aspect == aspect && r.owner == owner && r.kind == kind) line = r.line;
            }
            return "line " + std::to_string(line) + ": ";
        };
        for (const bool aspects : {false, true}) {
            std::vector<ElementDef>& list = aspects ? out_.aspects_ : out_.elements_;
            for (std::size_t i = 1; i < list.size(); ++i) {
                ElementDef& e = list[i];
                e.bases.clear();
                const bool hybrid = std::any_of(refs_.begin(), refs_.end(), [&](const PendingRef& r) {
                    return r.aspect == aspects && r.owner == i && r.kind == PendingRef::From;
                });
                const std::string defined =
                    "line " + std::to_string(!aspects && i < elementLines_.size() ? elementLines_[i] : 0) + ": ";
                if (!hybrid) {
                    e.bases.push_back(static_cast<int>(i));
                    // A base element is carried by parts: it says how it shapes them.
                    if (!aspects && e.shape == ElementShape::None) {
                        errors_.push_back(defined + "element '" + e.id + "' needs a shape (" + joined(std::span(kElementShapes).subspan(1)) + ")");
                    }
                    continue;
                }
                if (!aspects && e.shape != ElementShape::None) {
                    errors_.push_back(defined + "element '" + e.id + "' is a hybrid: its parents' parts have their shapes");
                }
                const std::string at = lineOf(aspects, i, PendingRef::From);
                std::sort(e.from.begin(), e.from.end());
                if (e.from.size() < 2 || std::adjacent_find(e.from.begin(), e.from.end()) != e.from.end()) {
                    errors_.push_back(at + "'" + e.id + "' must be made from two or more different ones");
                }
                for (const int parent : e.from) {
                    if (list[static_cast<std::size_t>(parent)].hybrid()) {
                        errors_.push_back(at + "'" + e.id + "' is made from '" + list[static_cast<std::size_t>(parent)].id +
                                          "', which is itself a hybrid");
                    }
                }
                if (!aspects && !e.strong.empty()) {
                    errors_.push_back(lineOf(aspects, i, PendingRef::Strong) + "element '" + e.id +
                                      "' is a hybrid: its strengths are its parents'");
                }
                e.bases = e.from;
                if (e.bases.empty()) e.bases.push_back(static_cast<int>(i));  // (an error: reported above)
                for (std::size_t j = 1; j < i; ++j) {
                    if (!e.from.empty() && list[j].from == e.from) {
                        errors_.push_back(at + "'" + e.id + "' and '" + list[j].id + "' are made from the same ones");
                    }
                }
            }
        }
        out_.buildFactors();
        // Two families whose ids hash alike couldn't be told apart in a genome.
        for (std::size_t i = 0; i < out_.species_.size(); ++i) {
            for (std::size_t j = i + 1; j < out_.species_.size(); ++j) {
                if (out_.species_[i].key() == out_.species_[j].key()) {
                    errors_.push_back("creatures '" + out_.species_[i].id + "' and '" + out_.species_[j].id +
                                      "' have the same family key: rename one");
                }
            }
        }
    }

private:
    enum class Block : std::uint8_t { None, Creature, Element, Aspect, World };
    struct KindRef {
        int line = 0;
        AnimalKind kind = AnimalKind::None;
        std::string family;
    };
    std::vector<KindRef> kinds_;
    struct BandRef {
        int line = 0;
        std::size_t band = 0;  // as the bands were read (they are sorted after these are resolved)
        std::string family;
    };
    std::vector<BandRef> always_;

    // --- each world's own animals ---
    void worldKey(std::string_view key, const std::vector<std::string_view>& words) {
        WorldRules& w = out_.world_;
        if (key == "kind") {
            if (words.size() < 3) return error("expected 'kind mammal|bird|reptile <creature> ...'");
            AnimalKind kind = AnimalKind::None;
            for (const AnimalKind k : {AnimalKind::Mammal, AnimalKind::Bird, AnimalKind::Reptile}) {
                if (words[1] == animalKindName(k)) kind = k;
            }
            if (kind == AnimalKind::None) return error("unknown kind '" + std::string(words[1]) + "' (mammal bird reptile)");
            for (std::size_t i = 2; i < words.size(); ++i) kinds_.push_back({line_, kind, std::string(words[i])});
        } else if (key == "band") {
            WorldBand band;
            float count = 0.0f;
            if (words.size() < 4) return error("expected 'band <from meters> <wild 0..2> <animals> [<creature> ...]'");
            if (!number(words[1], 0.0f, 100000.0f, band.from, "a distance") || !number(words[2], 0.0f, 2.0f, band.wild, "a wildness") ||
                !number(words[3], 0.0f, 64.0f, count, "a count")) {
                return;
            }
            band.animals = static_cast<int>(count);
            for (std::size_t i = 4; i < words.size(); ++i) always_.push_back({line_, w.bands.size(), std::string(words[i])});
            w.bands.push_back(band);
        } else if (key == "share") {
            if (words.size() != 4) return error("expected 'share <at the spawn> <far out> <by meters>'");
            if (number(words[1], 0.0f, 1.0f, w.shareNear, "a share") && number(words[2], 0.0f, 1.0f, w.shareFar, "a share")) {
                number(words[3], 1.0f, 100000.0f, w.shareBy, "a distance");
            }
        } else if (key == "mix") {
            if (words.size() != 2) return error("expected 'mix <wild 0..2>'");
            number(words[1], 0.0f, 2.0f, w.mixFrom, "a wildness");
        } else if (key == "recolor") {
            if (words.size() != 2) return error("expected 'recolor <chance 0..1>'");
            number(words[1], 0.0f, 1.0f, w.recolor, "a chance");
        } else if (key == "chaos") {
            if (words.size() != 3) return error("expected 'chaos <from meters> <share>'");
            if (number(words[1], 0.0f, 1000000.0f, w.chaosFrom, "a distance")) number(words[2], 0.0f, 1.0f, w.chaosShare, "a share");
        } else if (key == "fierce") {
            if (words.size() < 2) return error("expected 'fierce <0..1 at each band's start> ...'");
            w.fierce.clear();
            for (std::size_t i = 1; i < words.size(); ++i) {
                float at = 0.0f;
                if (!number(words[i], 0.0f, 1.0f, at, "a fierceness")) return;
                w.fierce.push_back(at);
            }
        } else {
            error("unknown world key '" + std::string(key) + "' (kind band share mix recolor chaos fierce)");
        }
    }

    void error(const std::string& message) { errors_.push_back("line " + std::to_string(line_) + ": " + message); }

    static std::string shortNumber(float v) {
        std::string s = std::to_string(v);
        while (!s.empty() && s.back() == '0') s.pop_back();
        if (!s.empty() && s.back() == '.') s.pop_back();
        return s;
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

    bool range(std::string_view text, float lo, float hi, float& outLo, float& outHi, const std::string& what) {
        const auto r = parseFloatRange(text);
        if (!r || r->lo < lo || r->hi > hi) {
            error("expected " + what + " as <min>-<max> within " + shortNumber(lo) + "-" + shortNumber(hi) + ", got '" +
                  std::string(text) + "'");
            return false;
        }
        outLo = r->lo, outHi = r->hi;
        return true;
    }

    template <std::size_t N, typename Set>
    void word(const std::vector<std::string_view>& words, const std::string_view (&names)[N], const char* key, Set set) {
        if (words.size() != 2) return error(std::string("expected '") + key + " " + joined(names) + "'");
        const int i = indexOf(names, words[1]);
        if (i < 0) return error("unknown " + std::string(key) + " '" + std::string(words[1]) + "' (" + joined(names) + ")");
        set(i);
    }

    CreatureDef& creature() { return out_.species_.back(); }
    ElementDef& element() { return (block_ == Block::Aspect ? out_.aspects_ : out_.elements_)[elementIndex_]; }

    void startCreature(const std::vector<std::string_view>& words) {
        block_ = Block::None;
        if (words.size() != 2) return error("expected 'creature <id>'");
        const std::string id(words[1]);
        if (id.find('.') != std::string::npos) return error("a creature id can't contain '.' (genome words use it)");
        if (out_.find(id)) return error("creature '" + id + "' is defined twice");
        CreatureDef c;
        c.id = id;
        c.name = id;
        out_.species_.push_back(std::move(c));
        block_ = Block::Creature;
    }

    void startElement(const std::vector<std::string_view>& words, bool aspect) {
        block_ = Block::None;
        const std::string what = aspect ? "aspect" : "element";
        if (words.size() != 2) return error("expected '" + what + " <id>'");
        const std::string id(words[1]);
        std::vector<std::string>& seen = aspect ? aspectsSeen_ : elementsSeen_;
        if (std::find(seen.begin(), seen.end(), id) != seen.end()) return error(what + " '" + id + "' is defined twice");
        seen.push_back(id);
        std::vector<ElementDef>& list = aspect ? out_.aspects_ : out_.elements_;
        const int known = aspect ? out_.aspectIndex(id) : out_.elementIndex(id);  // "plain" and "none" are always there
        if (known >= 0) {
            elementIndex_ = static_cast<std::size_t>(known);
        } else {
            if (list.size() >= static_cast<std::size_t>(kGeneLevels)) return error("too many " + what + "s (64 at most)");
            ElementDef e;
            e.id = id;
            e.name = id;
            list.push_back(std::move(e));
            elementIndex_ = list.size() - 1;
        }
        if (!aspect) {
            elementLines_.resize(std::max(elementLines_.size(), elementIndex_ + 1), 0);
            elementLines_[elementIndex_] = line_;
        }
        block_ = aspect ? Block::Aspect : Block::Element;
    }

    void strength(const std::vector<std::string_view>& words) {
        block_ = Block::None;
        const Params p = splitParams(std::span(words).subspan(1));
        if (!p.badWord.empty() || p.values.empty()) return error("expected 'strength [strong=<factor>] [weak=<factor>]'");
        for (const auto& [k, v] : p.values) {
            if (k == "strong") {
                if (!number(v, 1.0f, 4.0f, out_.strongFactor_, "a factor")) return;
            } else if (k == "weak") {
                if (!number(v, 0.1f, 1.0f, out_.weakFactor_, "a factor")) return;
            } else {
                return error("unknown strength key '" + std::string(k) + "' (strong weak)");
            }
        }
    }

    // Names of other elements (or aspects), looked up when the whole file is read.
    void refs(const std::vector<std::string_view>& words, int kind, const char* usage) {
        if (words.size() < 2) return error(usage);
        if (elementIndex_ == 0) return error(std::string("'") + std::string(words[0]) + "' isn't for the plain element");
        for (std::size_t i = 1; i < words.size(); ++i) {
            refs_.push_back({line_, block_ == Block::Aspect, static_cast<PendingRef::Kind>(kind), elementIndex_, std::string(words[i]), 1.0f});
        }
    }

    // --- elements ---
    void elementKey(std::string_view key, std::string_view rest, const std::vector<std::string_view>& words) {
        ElementDef& e = element();
        if (key == "name") {
            if (rest.empty()) return error("expected 'name <display name>'");
            e.name = std::string(rest);
        } else if (key == "colors") {
            const Params p = splitParams(std::span(words).subspan(1));
            if (!p.badWord.empty() || p.values.empty()) return error("expected 'colors [main=<color>] [light=<color>] [dark=<color>]'");
            for (const auto& [k, v] : p.values) {
                const int which = indexOf(kElementColors, k);
                if (which < 0) return error("unknown element color '" + std::string(k) + "' (main light dark)");
                const std::optional<Pal> color = findPal(v);
                if (!color) return error("unknown palette color '" + std::string(v) + "' (see game/palette.h)");
                e.colors[static_cast<std::size_t>(which)] = *color;
            }
        } else if (key == "shape" && block_ == Block::Element) {
            const int shape = words.size() == 2 ? indexOf(kElementShapes, words[1]) : -1;
            if (shape < 0) return error("expected 'shape " + joined(kElementShapes) + "'");
            e.shape = static_cast<ElementShape>(shape);
        } else if ((key == "accent" || key == "parts") && block_ == Block::Element) {
            return error("'" + std::string(key) + "' is an aspect's; an element shows on the parts that carry it (shape)");
        } else if (key == "accent") {
            const Params p = splitParams(std::span(words).subspan(1));
            if (!p.badWord.empty() || p.values.empty()) return error("expected 'accent <part>=main|light|dark ...'");
            for (const auto& [k, v] : p.values) {
                const std::optional<CreatureColor> part = colorPart(k);
                if (!part) return;
                const int which = indexOf(kElementColors, v);
                if (which < 0) return error("expected main, light or dark, got '" + std::string(v) + "'");
                e.accent[static_cast<std::size_t>(*part)] = static_cast<std::int8_t>(which);
            }
        } else if (key == "parts") {
            const std::string usage = "expected 'parts <part>[=main|light|dark][:<size>] ...' (" + joined(kElementPartNames) + ")";
            if (words.size() < 2) return error(usage);
            e.parts.fill(-1);
            e.partSize.fill(1.0f);
            for (std::size_t i = 1; i < words.size(); ++i) {
                std::string_view word = words[i];
                float size = 1.0f;
                if (const std::size_t colon = word.find(':'); colon != std::string_view::npos) {
                    if (!number(word.substr(colon + 1), 0.3f, 2.0f, size, "a part's size")) return;
                    word = word.substr(0, colon);
                }
                const std::size_t eq = word.find('=');
                const std::string_view name = word.substr(0, eq);
                const int part = indexOf(kElementPartNames, name);
                if (part < 0) return error("unknown element part '" + std::string(name) + "' (" + joined(kElementPartNames) + ")");
                int which = 0;
                if (eq != std::string_view::npos) {
                    which = indexOf(kElementColors, word.substr(eq + 1));
                    if (which < 0) return error("expected main, light or dark, got '" + std::string(word.substr(eq + 1)) + "'");
                }
                e.parts[static_cast<std::size_t>(part)] = static_cast<std::int8_t>(which);
                e.partSize[static_cast<std::size_t>(part)] = size;
            }
        } else if (key == "from") {
            refs(words, PendingRef::From, "expected 'from <one> <another> ...'");
        } else if (key == "strong" && block_ == Block::Element) {
            refs(words, PendingRef::Strong, "expected 'strong <element> ...'");
        } else if (key == "aura") {
            if (words.size() < 2) return error("expected 'aura " + joined(kAuras) + " [rate=<per second>]'");
            const int aura = indexOf(kAuras, words[1]);
            if (aura < 0) return error("unknown aura '" + std::string(words[1]) + "' (" + joined(kAuras) + ")");
            e.aura = static_cast<ElementAura>(aura);
            const Params p = splitParams(std::span(words).subspan(2));
            if (!p.badWord.empty()) return error("expected rate=<per second>, got '" + p.badWord + "'");
            for (const auto& [k, v] : p.values) {
                if (k != "rate") return error("unknown aura key '" + std::string(k) + "' (rate)");
                if (!number(v, 0.0f, 20.0f, e.auraRate, "a rate")) return;
            }
        } else if (key == "lean") {
            const Params p = splitParams(std::span(words).subspan(1));
            if (!p.badWord.empty() || p.values.empty()) return error("expected 'lean [health=..] [attack=..] [speed=..] [defense=..]'");
            for (const auto& [k, v] : p.values) {
                float* stat = k == "health" ? &e.health : k == "attack" ? &e.attack : k == "speed" ? &e.speed : k == "defense" ? &e.defense : nullptr;
                if (!stat) return error("unknown stat '" + std::string(k) + "' (health attack speed defense)");
                if (!number(v, 0.5f, 2.0f, *stat, "a factor")) return;
            }
        } else if (key == "habitat" && block_ == Block::Element) {
            Habitat h;
            if (habitat(words, h)) e.habitats.push_back(h);
        } else if (key == "weight" && block_ == Block::Element) {
            if (words.size() != 2) return error("expected 'weight <number>'");
            number(words[1], 0.0f, 1000.0f, e.weight, "a weight");
        } else if (key == "rare" && block_ == Block::Element) {
            if (words.size() != 2) return error("expected 'rare <chance>'");
            number(words[1], 0.0f, 0.2f, e.rare, "a chance");
        } else if (key == "names" && block_ == Block::Element) {
            if (words.size() < 2) return error("expected 'names <word> ...'");
            for (std::size_t i = 1; i < words.size(); ++i) e.names.emplace_back(words[i]);
        } else if (block_ == Block::Aspect) {
            error("unknown aspect key '" + std::string(key) + "' (name colors accent parts aura lean from)");
        } else {
            error("unknown element key '" + std::string(key) + "' (name colors accent parts aura lean from strong habitat weight rare names)");
        }
    }

    // --- creatures ---
    void creatureKey(std::string_view key, std::string_view rest, const std::vector<std::string_view>& words) {
        CreatureDef& c = creature();
        if (key == "name") {
            if (rest.empty()) return error("expected 'name <display name>'");
            c.name = std::string(rest);
        } else if (key == "kind") {
            word(words, kKinds, "kind", [&](int i) { c.kind = static_cast<CreatureKind>(i); });
        } else if (key == "spine") {
            spine(words);
        } else if (key == "head") {
            head(words);
        } else if (key == "tail") {
            tail(words);
        } else if (key == "legs" || key == "arms" || key == "wings") {
            limbs(words, key == "legs" ? LimbKind::Leg : key == "arms" ? LimbKind::Arm : LimbKind::Wing);
        } else if (key == "spread") {
            if (words.size() != 2) return error("expected 'spread <fraction>'");
            number(words[1], 0.0f, 0.4f, c.spread, "a spread");
        } else if (key == "vary") {
            if (words.size() != 2) return error("expected 'vary <min>-<max>'");
            const auto r = parseFloatRange(words[1]);
            if (!r || r->lo < 0.4f || r->hi > 2.7f) return error("expected 'vary <min>-<max>' within 0.4-2.7");
            c.varyMin = r->lo, c.varyMax = r->hi;
        } else if (key == "coat") {
            word(words, kCoatNames, "coat", [&](int i) { c.coat = static_cast<Coat>(i); });
        } else if (key == "paint") {
            if (words.size() < 2) return error("expected 'paint <part>=<color>[|<color>...] ...'");
            paints(std::span(words).subspan(1), c.paints);
        } else if (key == "look") {
            look(words);
        } else if (key == "feature" || key == "rare") {
            part(words, key == "rare");
        } else if (key == "elemental") {
            if (words.size() != 2) return error("expected 'elemental <chance>'");
            number(words[1], 0.0f, 1.0f, c.elemental, "a chance");
        } else if (key == "affinity") {
            const Params p = splitParams(std::span(words).subspan(1));
            if (!p.badWord.empty() || p.values.empty()) return error("expected 'affinity <element>=<factor> ...'");
            for (const auto& [k, v] : p.values) {
                float factor = 1.0f;
                if (!number(v, 0.0f, 100.0f, factor, "a factor")) return;
                refs_.push_back({line_, false, PendingRef::Affinity, out_.species_.size() - 1, std::string(k), factor});
            }
        } else if (key == "speed") {
            if (words.size() != 3) return error("expected 'speed <walk m/s> <run m/s>'");
            float walk = 0.0f, run = 0.0f;
            if (!number(words[1], 0.1f, 20.0f, walk, "a walking speed") || !number(words[2], 0.1f, 20.0f, run, "a running speed")) return;
            if (run < walk) return error("the running speed is below the walking speed");
            c.walkSpeed = walk, c.runSpeed = run;
        } else if (key == "health") {
            if (words.size() != 2) return error("expected 'health <points>'");
            number(words[1], 0.5f, 10000.0f, c.health, "a health");
        } else if (key == "attack") {
            attack(words);
        } else if (key == "temper") {
            word(words, kTempers, "temper", [&](int i) { c.temper = static_cast<Temper>(i); });
        } else if (key == "senses") {
            senses(words);
        } else if (key == "group") {
            group(words);
        } else if (key == "roam") {
            if (words.size() != 2) return error("expected 'roam <meters>'");
            number(words[1], 1.0f, 200.0f, c.roam, "a roaming distance");
        } else if (key == "habitat") {
            habitat(words, c.habitat);
        } else if (key == "settlements") {
            settlements(words);
        } else if (key == "weight") {
            if (words.size() != 2) return error("expected 'weight <number>'");
            number(words[1], 0.0f, 1000.0f, c.weight, "a weight");
        } else if (key == "range") {
            if (words.size() != 2 && words.size() != 3) return error("expected 'range <from meters> [<to meters>]'");
            float from = 0.0f, to = 0.0f;
            if (!number(words[1], 0.0f, 1000000.0f, from, "a distance")) return;
            if (words.size() == 3) {
                if (!number(words[2], 1.0f, 1000000.0f, to, "a distance")) return;
                if (to <= from) return error("expected 'range <from meters> [<to meters>]', the end past the start");
            }
            c.rangeFrom = from, c.rangeTo = to;
        } else if (key == "keeps") {
            if (words.size() < 2) return error("expected 'keeps <share 0..1> [<part> ...]'");
            if (!number(words[1], 0.0f, 1.0f, c.keeps, "a share")) return;
            c.keptParts = 0;
            for (std::size_t i = 2; i < words.size(); ++i) {
                int kind = -1;
                for (std::size_t k = 0; k < kCreaturePartKinds; ++k) {
                    if (creaturePartKindName(static_cast<CreaturePartKind>(k)) == words[i]) kind = static_cast<int>(k);
                }
                if (kind < 0) return error("unknown part '" + std::string(words[i]) + "'");
                c.keptParts = static_cast<std::uint16_t>(c.keptParts | (1u << kind));
            }
        } else if (key == "menace") {
            if (words.size() != 2) return error("expected 'menace <share 0..1>'");
            number(words[1], 0.0f, 1.0f, c.menace, "a share");
        } else if (key == "loot") {
            if (words.size() != 2) return error("expected 'loot <table>'");
            c.loot = std::string(words[1]);
        } else if (key == "solid" || key == "grazes" || key == "swims") {
            if (words.size() != 2 || (words[1] != "yes" && words[1] != "no")) {
                return error("expected '" + std::string(key) + " yes|no'");
            }
            if (key == "solid") c.solid = words[1] == "yes";
            if (key == "grazes") c.grazes = words[1] == "yes";
            if (key == "swims") c.swims = words[1] == "yes";
        } else {
            error("unknown creature key '" + std::string(key) +
                  "' (name kind body spread vary coat paint look feature rare elemental affinity speed health attack temper "
                  "senses group roam habitat settlements weight range keeps menace loot solid grazes swims)");
        }
    }

    // A part that takes a color, by its name (beak: the snout; cap: a mushroom's head; comb:
    // the crest).
    std::optional<CreatureColor> colorPart(std::string_view name) {
        if (name == "beak") return CreatureColor::Snout;
        if (name == "cap") return CreatureColor::Crest;
        if (name == "comb") return CreatureColor::Crest;
        for (std::size_t i = 0; i < kCreatureColors; ++i) {
            if (creatureColorName(static_cast<CreatureColor>(i)) == name) return static_cast<CreatureColor>(i);
        }
        std::string list;
        for (std::size_t i = 0; i < kCreatureColors; ++i) list += std::string(i ? " " : "") + std::string(creatureColorName(static_cast<CreatureColor>(i)));
        error("unknown part '" + std::string(name) + "' (" + list + "; beak = snout, cap and comb = crest)");
        return std::nullopt;
    }

    // "Cream|Sand|element.light" -> color genes. Empty after an error.
    ColorPicks colorPicks(std::string_view text) {
        ColorPicks picks;
        std::string_view options = text;
        while (!options.empty()) {
            const std::size_t bar = options.find('|');
            const std::string_view w = options.substr(0, bar);
            if (w == "element" || w == "element.main") {
                picks.push_back(kElementColor);
            } else if (w == "element.light") {
                picks.push_back(kElementColor + 1);
            } else if (w == "element.dark") {
                picks.push_back(kElementColor + 2);
            } else if (w == "aspect" || w == "aspect.main") {
                picks.push_back(kAspectColor);
            } else if (w == "aspect.light") {
                picks.push_back(kAspectColor + 1);
            } else if (w == "aspect.dark") {
                picks.push_back(kAspectColor + 2);
            } else if (const std::optional<Pal> color = findPal(w)) {
                picks.push_back(static_cast<std::uint8_t>(*color));
            } else {
                error("bad color '" + std::string(w) + "' (a palette color from game/palette.h, or element, element.light, element.dark)");
                return {};
            }
            options = bar == std::string_view::npos ? std::string_view{} : options.substr(bar + 1);
        }
        return picks;
    }

    // part=color words into `out`. False after an error.
    bool paints(std::span<const std::string_view> words, FamilyPaints& out) {
        const Params p = splitParams(words);
        if (!p.badWord.empty()) {
            error("expected <part>=<color>, got '" + p.badWord + "'");
            return false;
        }
        for (const auto& [k, v] : p.values) {
            const std::optional<CreatureColor> part = colorPart(k);
            if (!part) return false;
            ColorPicks picks = colorPicks(v);
            if (picks.empty()) return false;
            out[static_cast<std::size_t>(*part)] = std::move(picks);
        }
        return true;
    }

    // "0.12x0.14": half a width and half a height.
    bool section(std::string_view text, float& w, float& h) {
        const std::size_t x = text.find('x');
        const std::optional<float> a = x == std::string_view::npos ? std::nullopt : engine::parseFloat(text.substr(0, x));
        const std::optional<float> b = x == std::string_view::npos ? std::nullopt : engine::parseFloat(text.substr(x + 1));
        if (!a || !b || *a <= 0.0f || *b <= 0.0f || *a > 1.0f || *b > 1.0f) {
            error("expected a section as <half width>x<half height> in meters, got '" + std::string(text) + "'");
            return false;
        }
        w = *a, h = *b;
        return true;
    }
    // "0.1,0.2,0.05" into at most `most` numbers; false (with an error) if it isn't one.
    int list(std::string_view text, float lo, float hi, float* out, int most, const std::string& what) {
        int n = 0;
        while (!text.empty()) {
            const std::size_t comma = text.find(',');
            const std::string_view word = text.substr(0, comma);
            text = comma == std::string_view::npos ? std::string_view{} : text.substr(comma + 1);
            if (n >= most) {
                error("too many " + what + "s (at most " + std::to_string(most) + ")");
                return -1;
            }
            if (!number(word, lo, hi, out[n], "a " + what)) return -1;
            ++n;
        }
        return n;
    }

    // spine <rump section> <length>[/<bend>] <section> ...: the bones from the rump forward.
    void spine(const std::vector<std::string_view>& words) {
        const char* usage = "expected 'spine <w>x<h> <length>[/<bend>] <w>x<h> ...' (1 to 5 bones)";
        const std::size_t bones = words.size() >= 2 ? (words.size() - 2) / 2 : 0;
        if (words.size() < 4 || words.size() % 2 != 0 || bones > kMaxSpineBones) return error(usage);
        SkeletonPlan& p = creature().skeleton;
        if (!section(words[1], p.rumpWidth, p.rumpHeight)) return;
        for (std::size_t b = 0; b < bones; ++b) {
            SpineBonePlan& bone = p.bones[b];
            const std::string_view word = words[2 + 2 * b];
            const std::size_t slash = word.find('/');
            bone.bend = 0.0f;
            if (!number(word.substr(0, slash), 0.02f, 0.9f, bone.length, "a bone length")) return;
            if (slash != std::string_view::npos && !number(word.substr(slash + 1), -93.0f, 96.0f, bone.bend, "a bend")) return;
            if (!section(words[3 + 2 * b], bone.width, bone.height)) return;
        }
        // Bones it doesn't have yet lie dormant as copies of its last.
        for (std::size_t b = bones; b < kMaxSpineBones; ++b) p.bones[b] = {p.bones[bones - 1].length, 0.0f, p.bones[bones - 1].width, p.bones[bones - 1].height};
        p.spine = static_cast<int>(bones);
        creature().hasBody = true;
    }

    void head(const std::vector<std::string_view>& words) {
        const Params params = splitParams(std::span(words).subspan(1));
        if (!params.badWord.empty() || params.values.empty()) return error("expected 'head [bend=<deg>] [muzzle=<m>] [section=<w>x<h>] [nose=<f>] [set=<f>]'");
        SkeletonPlan& p = creature().skeleton;
        for (const auto& [k, v] : params.values) {
            if (k == "bend") {
                if (!number(v, -126.0f, 63.0f, p.headBend, "a bend")) return;
            } else if (k == "muzzle") {
                if (!number(v, 0.0f, 0.6f, p.muzzle, "a muzzle length")) return;
            } else if (k == "section") {
                if (!section(v, p.muzzleWidth, p.muzzleHeight)) return;
            } else if (k == "nose") {
                if (!number(v, 0.2f, 1.25f, p.nose, "a nose size")) return;
            } else if (k == "set") {
                if (!number(v, -0.9f, 0.675f, p.muzzleSet, "a muzzle set")) return;
            } else {
                return error("unknown head key '" + std::string(k) + "' (bend, muzzle, section, nose, set)");
            }
        }
    }

    void tail(const std::vector<std::string_view>& words) {
        const char* usage = "expected 'tail <bones 0-4> [length=<m>] [raise=<deg>] [curl=<deg>] [flat=<f>] [thick=<r>,<r>...]'";
        float bones = 0.0f;
        if (words.size() < 2 || !number(words[1], 0.0f, static_cast<float>(kMaxTailBones), bones, "a number of tail bones")) return error(usage);
        const Params params = splitParams(std::span(words).subspan(2));
        if (!params.badWord.empty()) return error(usage);
        SkeletonPlan& p = creature().skeleton;
        p.tail = static_cast<int>(bones);
        for (const auto& [k, v] : params.values) {
            if (k == "length") {
                if (!number(v, 0.03f, 1.6f, p.tailLength, "a tail length")) return;
            } else if (k == "raise") {
                if (!number(v, -90.0f, 99.0f, p.tailRaise, "a raise")) return;
            } else if (k == "curl") {
                if (!number(v, -62.0f, 64.0f, p.tailCurl, "a curl")) return;
            } else if (k == "flat") {
                if (!number(v, 0.25f, 4.0f, p.tailFlat, "a flatness")) return;
            } else if (k == "thick") {
                const int n = list(v, 0.005f, 0.35f, p.tailThick.data(), kMaxTailBones + 1, "tail thickness");
                if (n <= 0) return;
                for (int i = n; i <= kMaxTailBones; ++i) p.tailThick[static_cast<std::size_t>(i)] = p.tailThick[static_cast<std::size_t>(n - 1)];
            } else {
                return error("unknown tail key '" + std::string(k) + "' (length, raise, curl, flat, thick)");
            }
        }
    }

    // legs|arms|wings at=<joint> length=<m>,... [thick=<r>,...] [bend=<deg>,...] [side=] [set=] [rake=] [foot=]
    void limbs(const std::vector<std::string_view>& words, LimbKind kind) {
        const std::string usage = "expected '" + std::string(words[0]) +
                                  " at=<spine joint> length=<m>[,<m>[,<m>]] [thick=<r>,...] [bend=<deg>[,<deg>]] [side=<f>] [set=<f>] [rake=<deg>] [foot=<f>]'";
        const Params params = splitParams(std::span(words).subspan(1));
        if (!params.badWord.empty() || params.values.empty()) return error(usage);
        SkeletonPlan& p = creature().skeleton;
        if (p.limbs >= kMaxLimbPairs) return error("a creature has at most " + std::to_string(kMaxLimbPairs) + " pairs of limbs");
        LimbPlan l;
        l.kind = kind;
        l.bend = {0.0f, 0.0f};
        if (kind == LimbKind::Wing) l.set = 0.55f, l.foot = 0.0f;
        bool lengths = false;
        for (const auto& [k, v] : params.values) {
            float at = 0.0f;
            if (k == "at") {
                if (!number(v, 0.0f, static_cast<float>(kMaxSpineBones), at, "a spine joint")) return;
                l.at = static_cast<int>(at);
            } else if (k == "length") {
                const int n = list(v, 0.015f, 0.9f, l.length.data(), kMaxLimbSegments, "segment length");
                if (n <= 0) return;
                l.segments = n, lengths = true;
            } else if (k == "thick") {
                const int n = list(v, 0.006f, 0.35f, l.thick.data(), kMaxLimbSegments + 1, "thickness");
                if (n <= 0) return;
                for (int i = n; i <= kMaxLimbSegments; ++i) l.thick[static_cast<std::size_t>(i)] = l.thick[static_cast<std::size_t>(n - 1)];
            } else if (k == "bend") {
                if (list(v, -124.0f, 128.0f, l.bend.data(), kMaxLimbSegments - 1, "bend") <= 0) return;
            } else if (k == "side") {
                if (!number(v, 0.0f, 1.26f, l.side, "a side")) return;
            } else if (k == "set") {
                if (!number(v, -0.96f, 0.93f, l.set, "a set")) return;
            } else if (k == "rake") {
                if (!number(v, -62.0f, 64.0f, l.rake, "a rake")) return;
            } else if (k == "foot") {
                if (!number(v, 0.0f, 2.52f, l.foot, "a foot size")) return;
            } else {
                return error("unknown limb key '" + std::string(k) + "' (at, length, thick, bend, side, set, rake, foot)");
            }
        }
        if (!lengths) return error(usage);
        p.limb[static_cast<std::size_t>(p.limbs++)] = l;
    }

    void look(const std::vector<std::string_view>& words) {
        if (words.size() < 2) return error("expected 'look <name> [weight=N] [<part>=<color> ...]'");
        CreatureLook l;
        l.name = std::string(words[1]);
        std::vector<std::string_view> paintWords;
        for (std::size_t i = 2; i < words.size(); ++i) {
            if (words[i].starts_with("weight=")) {
                if (!number(words[i].substr(7), 0.0f, 1000.0f, l.weight, "a weight")) return;
            } else {
                paintWords.push_back(words[i]);
            }
        }
        if (!paints(paintWords, l.paints)) return;
        creature().looks.push_back(std::move(l));
    }

    void part(const std::vector<std::string_view>& words, bool rare) {
        const std::string usage = std::string("expected '") + (rare ? "rare" : "feature") +
                                  " <part> <style>[|<style>...] [size=<s>|<min>-<max>] " + (rare ? "chance=<c>'" : "[chance=<c>]'");
        if (words.size() < 3) return error(usage);
        int kind = -1;
        for (std::size_t i = 0; i < kCreaturePartKinds; ++i) {
            if (creaturePartKindName(static_cast<CreaturePartKind>(i)) == words[1]) kind = static_cast<int>(i);
        }
        if (kind < 0) {
            std::string list;
            for (std::size_t i = 0; i < kCreaturePartKinds; ++i) list += std::string(i ? " " : "") + std::string(creaturePartKindName(static_cast<CreaturePartKind>(i)));
            return error("unknown part '" + std::string(words[1]) + "' (" + list + ")");
        }
        FamilyPart f;
        f.kind = static_cast<CreaturePartKind>(kind);
        f.rare = rare;
        std::string_view options = words[2];
        while (!options.empty()) {
            const std::size_t bar = options.find('|');
            const std::string_view w = options.substr(0, bar);
            const std::optional<int> style = creaturePartStyle(f.kind, w);
            if (!style || (*style == 0 && f.kind != CreaturePartKind::Nose)) {
                return error("unknown " + std::string(words[1]) + " style '" + std::string(w) + "' (" +
                             joined(creaturePartStyles(f.kind)) + ")");
            }
            f.styles.push_back(static_cast<std::uint8_t>(*style));
            options = bar == std::string_view::npos ? std::string_view{} : options.substr(bar + 1);
        }
        bool hasChance = false, hasSize = false;
        const Params p = splitParams(std::span(words).subspan(3));
        if (!p.badWord.empty()) return error("expected key=value, got '" + p.badWord + "'");
        for (const auto& [k, v] : p.values) {
            if (k == "size") {
                const std::optional<Range> r = parseFloatRange(v);
                if (!r || r->lo < 0.42f || r->hi > 2.4f) return error("expected a size (or <min>-<max>) between 0.42 and 2.4, got '" + std::string(v) + "'");
                // One number: individuals stray a little around it.
                f.size = r->lo != r->hi ? *r : Range{std::max(0.42f, r->lo * 0.9f), std::min(2.4f, r->lo * 1.12f)};
                hasSize = true;
            } else if (k == "chance") {
                if (!number(v, 0.0f, 1.0f, f.chance, "a chance")) return;
                hasChance = true;
            } else {
                return error("unknown part key '" + std::string(k) + "' (size chance)");
            }
        }
        if (!hasSize) f.size = {0.9f, 1.12f};
        if (rare && !hasChance) return error(usage);
        CreatureDef& c = creature();
        if (!rare && c.part(f.kind)) return error("feature '" + std::string(words[1]) + "' is given twice (several styles: a|b; a rare one: 'rare')");
        c.parts.push_back(std::move(f));
    }

    void attack(const std::vector<std::string_view>& words) {
        CreatureAttackDef& a = creature().attack;
        const Params p = splitParams(std::span(words).subspan(1));
        if (!p.badWord.empty() || p.values.empty()) {
            return error("expected 'attack [damage=..] [range=..] [cooldown=..] [windup=..] [knockback=..]'");
        }
        for (const auto& [k, v] : p.values) {
            if (k == "damage") {
                if (!number(v, 0.0f, 10000.0f, a.damage, "a damage")) return;
            } else if (k == "range") {
                if (!number(v, 0.1f, 10.0f, a.range, "a range")) return;
            } else if (k == "cooldown") {
                if (!number(v, 0.1f, 30.0f, a.cooldown, "a cooldown")) return;
            } else if (k == "windup") {
                if (!number(v, 0.05f, 5.0f, a.windup, "a wind-up")) return;
            } else if (k == "knockback") {
                if (!number(v, 0.0f, 30.0f, a.knockback, "a knockback")) return;
            } else {
                return error("unknown attack key '" + std::string(k) + "' (damage range cooldown windup knockback)");
            }
        }
    }

    void senses(const std::vector<std::string_view>& words) {
        CreatureDef& c = creature();
        const Params p = splitParams(std::span(words).subspan(1));
        if (!p.badWord.empty() || p.values.empty()) return error("expected 'senses [alert=..] [flee=..] [leash=..]'");
        for (const auto& [k, v] : p.values) {
            if (k == "alert") {
                if (!number(v, 0.0f, 200.0f, c.alert, "an alert radius")) return;
            } else if (k == "flee") {
                if (!number(v, 0.0f, 300.0f, c.flee, "a flee distance")) return;
            } else if (k == "leash") {
                if (!number(v, 1.0f, 500.0f, c.leash, "a leash")) return;
            } else {
                return error("unknown senses key '" + std::string(k) + "' (alert flee leash)");
            }
        }
    }

    void group(const std::vector<std::string_view>& words) {
        if (words.size() != 3) return error("expected 'group " + joined(kGroups) + " <n>|<min>-<max>'");
        const int kind = indexOf(kGroups, words[1]);
        if (kind < 0) return error("unknown group '" + std::string(words[1]) + "' (" + joined(kGroups) + ")");
        const std::optional<std::pair<int, int>> r = engine::parseRange(words[2]);
        if (!r || r->first < 1 || r->second > 16) return error("expected a group size within 1-16, got '" + std::string(words[2]) + "'");
        CreatureDef& c = creature();
        c.group = static_cast<GroupKind>(kind);
        c.groupMin = r->first, c.groupMax = r->second;
    }

    // False after an error.
    bool habitat(const std::vector<std::string_view>& words, Habitat& h) {
        const Params p = splitParams(std::span(words).subspan(1));
        if (!p.badWord.empty() || p.values.empty()) {
            error("expected 'habitat [ground=a|b] [forest=..] [region=..] [meadow=..] [cold=..] [shore=..] [blossom=..] "
                  "[water=..] [height=..]'");
            return false;
        }
        for (const auto& [k, v] : p.values) {
            if (k == "ground") {
                h.grounds = 0;
                std::string_view options = v;
                while (!options.empty()) {
                    const std::size_t bar = options.find('|');
                    const std::string_view g = options.substr(0, bar);
                    const int i = indexOf(kGrounds, g);
                    if (i < 0) {
                        error("unknown ground '" + std::string(g) + "' (" + joined(kGrounds) + ")");
                        return false;
                    }
                    h.grounds |= static_cast<std::uint8_t>(1u << i);
                    options = bar == std::string_view::npos ? std::string_view{} : options.substr(bar + 1);
                }
            } else if (k == "forest") {
                if (!range(v, 0.0f, 1.0f, h.forestMin, h.forestMax, "a forest range")) return false;
            } else if (k == "region") {
                if (!range(v, 0.0f, 1.0f, h.regionMin, h.regionMax, "a forest region range")) return false;
            } else if (k == "meadow") {
                if (!range(v, 0.0f, 1.0f, h.meadowMin, h.meadowMax, "a meadow range")) return false;
            } else if (k == "cold") {
                if (!range(v, 0.0f, 1.0f, h.coldMin, h.coldMax, "a cold range")) return false;
            } else if (k == "shore") {
                if (!range(v, 0.0f, 1.0f, h.shoreMin, h.shoreMax, "a shore range")) return false;
            } else if (k == "blossom") {
                if (!range(v, 0.0f, 1.0f, h.blossomMin, h.blossomMax, "a blossom range")) return false;
            } else if (k == "water") {
                if (!number(v, 1.0f, 30.0f, h.water, "a distance to water")) return false;
            } else if (k == "height") {
                if (!range(v, 0.0f, 500.0f, h.heightMin, h.heightMax, "a height range")) return false;
            } else {
                error("unknown habitat key '" + std::string(k) + "' (ground forest region meadow cold shore blossom water height)");
                return false;
            }
        }
        return true;
    }

    void settlements(const std::vector<std::string_view>& words) {
        CreatureDef& c = creature();
        const char* usage = "expected 'settlements any', 'settlements near <meters> [hut] [village] [town]' or "
                            "'settlements away <meters>'";
        if (words.size() < 2) return error(usage);
        if (words[1] == "any") {
            if (words.size() != 2) return error(usage);
            c.settlements = SettlementRule::Any;
            return;
        }
        if ((words[1] != "near" && words[1] != "away") || words.size() < 3) return error(usage);
        if (!number(words[2], 0.0f, 2000.0f, c.settlementDistance, "a distance")) return;
        c.settlements = words[1] == "near" ? SettlementRule::Near : SettlementRule::Away;
        c.settlementKinds = 0x7;
        if (words.size() > 3) {
            if (c.settlements == SettlementRule::Away) return error(usage);
            c.settlementKinds = 0;
            for (std::size_t i = 3; i < words.size(); ++i) {
                const int kind = indexOf(kSettlementKinds, words[i]);
                if (kind < 0) return error("unknown settlement kind '" + std::string(words[i]) + "' (hut village town)");
                c.settlementKinds |= static_cast<std::uint8_t>(1u << kind);
            }
        }
    }

    struct PendingRef {
        enum Kind : std::uint8_t { From, Strong, Affinity };
        int line;
        bool aspect;
        Kind kind;
        std::size_t owner;  // the element, aspect or family that names it
        std::string name;
        float factor;
    };

    CreatureDb& out_;
    std::vector<std::string>& errors_;
    std::vector<PendingRef> refs_;
    std::vector<std::string> elementsSeen_, aspectsSeen_;
    std::size_t elementIndex_ = 0;
    std::vector<int> elementLines_;  // where each element's block starts
    Block block_ = Block::None;
    int line_ = 0;
};

// --- the database ---------------------------------------------------------------------------------

CreatureDb::CreatureDb() {
    ElementDef plain;
    plain.id = "plain";
    plain.name = "Plain";
    elements_.push_back(std::move(plain));
    ElementDef none;
    none.id = "none";
    none.name = "None";
    aspects_.push_back(std::move(none));
    buildFactors();
}

std::array<Pal, 3> ElementDef::partColors(ElementPart part) const {
    const int first = std::clamp<int>(parts[static_cast<std::size_t>(part)], 0, 2);
    switch (first) {
        case 1: return {colors[1], colors[0], colors[2]};
        case 2: return {colors[2], colors[0], colors[1]};
        default: return {colors[0], colors[1], colors[2]};
    }
}

void CreatureDb::buildFactors() {
    const std::size_t n = elements_.size();
    factors_.assign(n * n, 1.0f);
    // Whether any element `a` counts as is strong against any that `b` counts as.
    const auto beats = [&](const ElementDef& a, const ElementDef& b) {
        for (const int x : a.bases) {
            for (const int strong : elements_[static_cast<std::size_t>(x)].strong) {
                if (std::find(b.bases.begin(), b.bases.end(), strong) != b.bases.end()) return true;
            }
        }
        return false;
    };
    for (std::size_t a = 1; a < n; ++a) {
        for (std::size_t d = 1; d < n; ++d) {
            const bool strong = beats(elements_[a], elements_[d]), weak = beats(elements_[d], elements_[a]);
            factors_[a * n + d] = strong == weak ? 1.0f : (strong ? strongFactor_ : weakFactor_);
        }
    }
}

std::string_view animalKindName(AnimalKind kind) {
    switch (kind) {
        case AnimalKind::Mammal: return "mammal";
        case AnimalKind::Bird: return "bird";
        case AnimalKind::Reptile: return "reptile";
        case AnimalKind::None: break;
    }
    return "";
}

bool CreatureDb::parse(std::string_view text, CreatureDb& out, std::vector<std::string>& errors) {
    static std::atomic<std::uint32_t> stamps{0};
    out = CreatureDb{};
    out.stamp_ = ++stamps;
    const std::size_t before = errors.size();
    CreatureParser parser(out, errors);
    engine::forEachLine(text, [&](int number, std::string_view line) { parser.parseLine(number, line); });
    parser.finish();
    return errors.size() == before;
}

void CreatureDb::add(CreatureDef def) {
    finalize(def);
    species_.push_back(std::move(def));
}

const CreatureDef* CreatureDb::find(std::string_view id) const {
    const int i = indexOf(id);
    return i >= 0 ? &species_[static_cast<std::size_t>(i)] : nullptr;
}

int CreatureDb::indexOf(std::string_view id) const {
    for (std::size_t i = 0; i < species_.size(); ++i) {
        if (species_[i].id == id) return static_cast<int>(i);
    }
    return -1;
}

int CreatureDb::indexOfKey(std::uint32_t key) const {
    for (std::size_t i = 0; i < species_.size(); ++i) {
        if (species_[i].key() == key) return static_cast<int>(i);
    }
    return -1;
}

const ElementDef& CreatureDb::element(int index) const {
    return elements_[index >= 0 && index < static_cast<int>(elements_.size()) ? static_cast<std::size_t>(index) : 0];
}

int CreatureDb::elementIndex(std::string_view id) const {
    for (std::size_t i = 0; i < elements_.size(); ++i) {
        if (elements_[i].id == id) return static_cast<int>(i);
    }
    return -1;
}

bool CreatureDb::baseElement(int index) const {
    return index > 0 && index < static_cast<int>(elements_.size()) && !elements_[static_cast<std::size_t>(index)].hybrid();
}

int ElementMix::count(int element) const {
    for (int i = 0; i < kinds; ++i) {
        if (shares[static_cast<std::size_t>(i)].element == element) return shares[static_cast<std::size_t>(i)].parts;
    }
    return 0;
}

float ElementMix::affinity(const CreatureDb& db, int element) const {
    if (parts <= 0 || element <= 0 || element >= static_cast<int>(db.elements().size())) return 0.0f;
    const ElementDef& e = db.element(element);
    if (!e.hybrid()) return static_cast<float>(count(element)) / static_cast<float>(parts);
    int least = parts;
    for (const int parent : e.from) least = std::min(least, count(parent));
    return std::min(1.0f, static_cast<float>(least * static_cast<int>(e.from.size())) / static_cast<float>(parts));
}

ElementMix elementsOf(const CreatureDb& db, const Genome& genome) {
    ElementMix mix;
    // Bigger parts first: among elements with as many parts, the one met first is the main.
    constexpr ElementSlot kOrder[] = {ElementSlot::Coat, ElementSlot::Tail, ElementSlot::Wings, ElementSlot::Mane,
                                      ElementSlot::Horns, ElementSlot::Ears, ElementSlot::Crest, ElementSlot::Feet};
    static_assert(std::size(kOrder) == kElementSlots);
    for (const ElementSlot slot : kOrder) {
        if (!slotPresent(genome, slot)) continue;
        ++mix.parts;
        const int element = genome[slotGene(slot)];
        if (!db.baseElement(element)) continue;
        mix.slots[static_cast<std::size_t>(slot)] = static_cast<std::uint8_t>(element);
        ++mix.elemental;
        int at = 0;
        while (at < mix.kinds && mix.shares[static_cast<std::size_t>(at)].element != element) ++at;
        if (at == mix.kinds) mix.shares[static_cast<std::size_t>(mix.kinds++)].element = element;
        ++mix.shares[static_cast<std::size_t>(at)].parts;
    }
    std::stable_sort(mix.shares.begin(), mix.shares.begin() + mix.kinds,
                     [](const ElementMix::Share& a, const ElementMix::Share& b) { return a.parts > b.parts; });
    if (mix.kinds == 0) return mix;
    mix.named = mix.main();
    if (mix.kinds >= 2 && 2 * mix.shares[1].parts >= mix.shares[0].parts) {
        if (const int hybrid = db.hybridOf(mix.main(), mix.second()); hybrid > 0) mix.named = hybrid;
    }
    // An element made of more than two: a part of every one of them.
    std::size_t most = 2;
    const std::span<const ElementDef> elements = db.elements();
    for (std::size_t e = 1; e < elements.size(); ++e) {
        const std::vector<int>& from = elements[e].from;
        if (from.size() <= most) continue;
        if (std::all_of(from.begin(), from.end(), [&](int parent) { return mix.count(parent) > 0; })) {
            mix.named = static_cast<int>(e);
            most = from.size();
        }
    }
    return mix;
}

std::string elementLabel(const CreatureDb& db, const ElementMix& mix) {
    if (mix.kinds == 0) return {};
    std::string out = db.element(mix.named).name + " (";
    for (int i = 0; i < mix.kinds; ++i) {
        const ElementMix::Share& s = mix.shares[static_cast<std::size_t>(i)];
        if (i > 0) out += ", ";
        out += db.element(s.element).name + " " + std::to_string(s.parts);
    }
    return out + ")";
}

int CreatureDb::hybridOf(int a, int b) const {
    if (a == b) return -1;
    for (std::size_t i = 1; i < elements_.size(); ++i) {
        const std::vector<int>& from = elements_[i].from;
        if (from.size() == 2 && ((from[0] == a && from[1] == b) || (from[0] == b && from[1] == a))) return static_cast<int>(i);
    }
    return -1;
}

float CreatureDb::elementFactor(int attacker, int defender) const {
    const auto n = static_cast<int>(elements_.size());
    if (attacker <= 0 || defender <= 0 || attacker >= n || defender >= n) return 1.0f;
    return factors_[static_cast<std::size_t>(attacker) * static_cast<std::size_t>(n) + static_cast<std::size_t>(defender)];
}

const ElementDef& CreatureDb::aspect(int index) const {
    return aspects_[index >= 0 && index < static_cast<int>(aspects_.size()) ? static_cast<std::size_t>(index) : 0];
}

int CreatureDb::aspectIndex(std::string_view id) const {
    for (std::size_t i = 0; i < aspects_.size(); ++i) {
        if (aspects_[i].id == id) return static_cast<int>(i);
    }
    return -1;
}

std::string CreatureDb::genomeWord(const Genome& genome) const {
    const int family = indexOfKey(genome.family);
    return (family >= 0 ? species_[static_cast<std::size_t>(family)].id : std::string("unknown")) + "." + encodeGenes(genome);
}

std::optional<Genome> CreatureDb::parseGenome(std::string_view word, std::string* error) const {
    const auto fail = [&](std::string message) -> std::optional<Genome> {
        if (error) *error = std::move(message);
        return std::nullopt;
    };
    // ":<element>" and ":<aspect>" after the word: every part it has carries that element
    // (a hybrid's two in turn), under that aspect.
    const std::size_t plus = word.find(':');
    const std::string_view extras = plus == std::string_view::npos ? std::string_view{} : word.substr(plus + 1);
    word = word.substr(0, plus);
    // "@<gene>=<level>" after the genes: that gene set by name (as geneInfo names it), in turn;
    // "@<gene>~<value>" sets it to the level nearest a value on its own scale.
    const std::size_t sets = word.find('@');
    const std::string_view named = sets == std::string_view::npos ? std::string_view{} : word.substr(sets + 1);
    word = word.substr(0, sets);
    const std::size_t dot = word.find('.');
    const std::string_view id = word.substr(0, dot);
    const CreatureDef* def = find(id);
    if (!def) return fail("no creature '" + std::string(id) + "' in data/creatures.txt");
    Genome genome = baseGenome(*def);
    if (dot != std::string_view::npos) {
        Genome decoded;
        decoded.family = def->key();
        if (!decodeGenes(word.substr(dot + 1), decoded)) {
            return fail("'" + std::string(word.substr(dot + 1)) + "' isn't a genome: a character is out of its gene's range");
        }
        for (std::size_t i = 0; i < kElementSlots; ++i) {
            const int e = decoded[slotGene(static_cast<ElementSlot>(i))];
            if (e != 0 && !baseElement(e)) return fail("a part of the genome names an element that isn't one of this data's base elements");
        }
        if (decoded[Gene::Aspect] >= aspects_.size()) return fail("the genome names an aspect this data doesn't have");
        genome = decoded;
    }
    for (std::size_t at = 0; at < named.size();) {
        const std::size_t end = std::min(named.find('@', at), named.size());
        const std::string_view set = named.substr(at, end - at);
        at = end + 1;
        const std::size_t equals = set.find_first_of("=~");
        int level = -1;
        if (equals != std::string_view::npos && equals + 1 < set.size() && set[equals] == '=') {
            level = 0;
            for (const char ch : set.substr(equals + 1)) level = ch >= '0' && ch <= '9' && level >= 0 && level < 1000 ? level * 10 + (ch - '0') : -1;
        } else if (equals != std::string_view::npos && equals + 1 < set.size()) {
            const std::optional<Gene> gene = geneNamed(set.substr(0, equals));
            const std::optional<float> value = engine::parseFloat(set.substr(equals + 1));
            if (gene && value && geneInfo(*gene).kind == GeneKind::Scalar) level = geneLevel(*gene, *value);
        }
        if (level < 0 || !setGene(genome, set.substr(0, equals), level)) {
            return fail("'@" + std::string(set) + "' doesn't set a gene: @<gene>=<level> (a gene's name and one of its levels) or @<gene>~<value>");
        }
    }
    for (std::size_t at = 0; at < extras.size();) {
        const std::size_t end = std::min(extras.find(':', at), extras.size());
        const std::string_view extra = extras.substr(at, end - at);
        at = end + 1;
        if (const int e = elementIndex(extra); e > 0) {
            applyElement(genome, *this, e, static_cast<int>(kElementSlots), 3);
        } else if (const int a = aspectIndex(extra); a > 0) {
            genome[Gene::Aspect] = static_cast<std::uint8_t>(a);
        } else {
            return fail("'" + std::string(extra) + "' is neither an element nor an aspect of data/creatures.txt");
        }
    }
    return genome;
}

std::vector<std::string> CreatureDb::materials() const {
    std::vector<std::string> out;
    const auto add = [&](std::string_view coat, const ColorPicks& picks) {
        for (const std::uint8_t pick : picks) {
            if (pick < static_cast<std::uint8_t>(Pal::Count)) {
                out.push_back(coatMaterial(coat, static_cast<Pal>(pick)));
            } else if (pick >= kAspectColor) {  // an aspect's color: any aspect's
                for (const ElementDef& e : aspects_) out.push_back(coatMaterial(coat, e.colors[(pick - kAspectColor) % 3]));
            } else {  // an element's color: any element's
                for (const ElementDef& e : elements_) out.push_back(coatMaterial(coat, e.colors[(pick - kElementColor) % 3]));
            }
        }
    };
    for (const CreatureDef& c : species_) {
        for (int look = 0; look < static_cast<int>(c.looks.size()); ++look) {
            if (c.coat != Coat::Plain) {
                for (const CreatureColor part : {CreatureColor::Body, CreatureColor::Head, CreatureColor::Legs, CreatureColor::Ears,
                                                 CreatureColor::Tail, CreatureColor::Mane, CreatureColor::Wings}) {
                    add(coatName(c.coat), c.colors(part, look));
                }
            }
            for (const FamilyPart& p : c.parts) {
                if (p.kind == CreaturePartKind::Wool) add("wool", c.colors(CreatureColor::Wool, look));
            }
        }
    }
    std::sort(out.begin(), out.end());
    out.erase(std::unique(out.begin(), out.end()), out.end());
    return out;
}

Genome baseGenome(const CreatureDef& def) {
    Genome g;
    g.family = def.key();
    g.set(Gene::Size, 0.5f * (def.varyMin + def.varyMax));
    setSkeleton(g, def.skeleton);
    g[Gene::Nose] = static_cast<std::uint8_t>(NoseStyle::Button);
    for (const FamilyPart& p : def.parts) {
        if (p.rare || p.chance < 0.5f || p.styles.empty()) continue;
        g[partStyleGene(p.kind)] = p.styles.front();
        g.set(partSizeGene(p.kind), p.size.mid());
    }
    g[Gene::Coat] = static_cast<std::uint8_t>(def.coat);
    g[Gene::Pattern] = static_cast<std::uint8_t>(engine::hashString(def.id) & 63u);
    if (hasLimb(g, LimbKind::Wing) && g[Gene::Wings] == 0) g[Gene::Wings] = static_cast<std::uint8_t>(WingStyle::Feather);
    g[Gene::Blush] = def.fierce() ? 0 : 1;
    for (std::size_t c = 0; c < kCreatureColors; ++c) {
        const auto part = static_cast<CreatureColor>(c);
        g[colorGene(part)] = def.colors(part, 0).front();
    }
    return g;
}

bool CreatureData::load(const std::string& path) {
    const std::optional<std::string> text = engine::readTextFile(path);
    if (!text) return false;
    CreatureDb db;
    std::vector<std::string> errors;
    if (!CreatureDb::parse(*text, db, errors)) {
        for (const std::string& e : errors) engine::logError("%s %s", path.c_str(), e.c_str());
        engine::logError("creatures not reloaded: fix the errors above and press F5");
        return false;
    }
    engine::logInfo("creatures: %d families, %d elements, %d aspects", static_cast<int>(db.size()),
                    static_cast<int>(db.elements().size()) - 1, static_cast<int>(db.aspects().size()) - 1);
    db_ = std::move(db);
    return true;
}

}  // namespace rpg
