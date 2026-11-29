#include "game/creatures/creature_db.h"

#include <algorithm>
#include <utility>

#include "engine/core/file.h"
#include "engine/core/log.h"
#include "engine/core/text.h"

namespace rpg {
namespace {

constexpr std::string_view kKinds[] = {"animal", "monster"};
constexpr std::string_view kPlans[] = {"quadruped", "bird", "blob", "mushroom"};
constexpr std::string_view kGaits[] = {"walk", "hop", "waddle", "bounce"};
constexpr std::string_view kTempers[] = {"passive", "skittish", "neutral", "aggressive"};
constexpr std::string_view kGroups[] = {"alone", "herd", "flock", "pack"};
constexpr std::string_view kGrounds[] = {"grass", "dirt", "sand", "rock", "snow"};
constexpr std::string_view kSettlementKinds[] = {"hut", "village", "town"};

constexpr std::string_view kParts[] = {"body", "belly", "head", "snout", "legs", "feet", "ears", "inner", "horns",
                                       "tail", "spots", "wool", "mane", "eyes", "beak", "comb", "cap"};
static_assert(std::size(kParts) == kCreaturePartCount);

constexpr std::string_view kFeatureKinds[] = {"ears", "horns", "tail", "wool", "spots", "comb", "beard", "mane", "nose"};
static_assert(std::size(kFeatureKinds) == static_cast<std::size_t>(CreatureFeatureKind::Count));
constexpr std::string_view kEarShapes[] = {"round", "pointed", "long", "floppy"};
constexpr std::string_view kHornShapes[] = {"nubs", "curled", "antlers", "swept", "tusks"};
constexpr std::string_view kTailShapes[] = {"puff", "bushy", "thin", "curly", "short", "fan"};
constexpr std::string_view kWoolShapes[] = {"puffs"};
constexpr std::string_view kSpotShapes[] = {"patches", "dots"};
constexpr std::string_view kCombShapes[] = {"crest"};
constexpr std::string_view kBeardShapes[] = {"tuft"};
constexpr std::string_view kManeShapes[] = {"ruff"};
constexpr std::string_view kNoseShapes[] = {"button", "pig", "beak", "bill"};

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

// "0.2-0.7" -> {0.2, 0.7}; "3" -> {3, 3}. No negative numbers.
std::optional<std::pair<float, float>> parseFloatRange(std::string_view text) {
    const std::size_t dash = text.find('-', 1);
    if (dash == std::string_view::npos) {
        const std::optional<float> v = engine::parseFloat(text);
        if (!v) return std::nullopt;
        return std::pair{*v, *v};
    }
    const std::optional<float> lo = engine::parseFloat(text.substr(0, dash));
    const std::optional<float> hi = engine::parseFloat(text.substr(dash + 1));
    if (!lo || !hi || *lo > *hi) return std::nullopt;
    return std::pair{*lo, *hi};
}

// The part a part falls back to when it isn't painted (-1: a fixed default color).
constexpr int kFallback[] = {
    -1,  // body
    0,   // belly -> body
    0,   // head -> body
    2,   // snout -> head
    0,   // legs -> body
    4,   // feet -> legs
    2,   // ears -> head
    -1,  // inner: Pink
    -1,  // horns: Cream
    0,   // tail -> body
    -1,  // spots: Umber
    -1,  // wool: Cream
    1,   // mane -> belly
    -1,  // eyes: Black
    -1,  // beak: Ochre
    -1,  // comb: Rose
    -1,  // cap: Rose
};
static_assert(std::size(kFallback) == kCreaturePartCount);

Pal defaultColor(CreaturePart part) {
    switch (part) {
        case CreaturePart::Inner: return Pal::Pink;
        case CreaturePart::Horns: return Pal::Cream;
        case CreaturePart::Spots: return Pal::Umber;
        case CreaturePart::Wool: return Pal::Cream;
        case CreaturePart::Eyes: return Pal::Black;
        case CreaturePart::Beak: return Pal::Ochre;
        case CreaturePart::Comb: return Pal::Rose;
        case CreaturePart::Cap: return Pal::Rose;
        default: return Pal::Stone;
    }
}

}  // namespace

std::string_view bodyPlanName(BodyPlan plan) {
    const auto i = static_cast<std::size_t>(plan);
    return i < std::size(kPlans) ? kPlans[i] : "";
}

std::string_view temperName(Temper temper) {
    const auto i = static_cast<std::size_t>(temper);
    return i < std::size(kTempers) ? kTempers[i] : "";
}

std::string_view creaturePartName(CreaturePart part) {
    const auto i = static_cast<std::size_t>(part);
    return i < kCreaturePartCount ? kParts[i] : "";
}

std::string_view creatureFeatureName(CreatureFeatureKind kind) {
    const auto i = static_cast<std::size_t>(kind);
    return i < std::size(kFeatureKinds) ? kFeatureKinds[i] : "";
}

std::span<const std::string_view> creatureFeatureShapes(CreatureFeatureKind kind) {
    switch (kind) {
        case CreatureFeatureKind::Ears: return kEarShapes;
        case CreatureFeatureKind::Horns: return kHornShapes;
        case CreatureFeatureKind::Tail: return kTailShapes;
        case CreatureFeatureKind::Wool: return kWoolShapes;
        case CreatureFeatureKind::Spots: return kSpotShapes;
        case CreatureFeatureKind::Comb: return kCombShapes;
        case CreatureFeatureKind::Beard: return kBeardShapes;
        case CreatureFeatureKind::Mane: return kManeShapes;
        case CreatureFeatureKind::Nose: return kNoseShapes;
        case CreatureFeatureKind::Count: break;
    }
    return {};
}

BodyParams defaultBodyParams(BodyPlan plan) {
    BodyParams p;
    switch (plan) {
        case BodyPlan::Quadruped: break;
        case BodyPlan::Bird:
            p.length = 0.38f, p.height = 0.34f, p.width = 0.3f, p.legs = 0.11f, p.thickness = 0.022f;
            p.head = 0.13f, p.neck = 0.05f, p.slope = 70.0f, p.tilt = 18.0f;
            break;
        case BodyPlan::Blob:
            p.length = 0.62f, p.height = 0.5f, p.width = 0.62f, p.legs = 0.0f, p.head = 0.0f, p.neck = 0.0f;
            break;
        case BodyPlan::Mushroom:
            p.length = 0.3f, p.height = 0.32f, p.width = 0.3f, p.legs = 0.06f, p.thickness = 0.06f;
            p.head = 0.3f, p.neck = 0.0f;
            break;
    }
    return p;
}

Dye CreatureDef::paint(CreaturePart part, int look) const {
    const CreatureLook* l =
        look >= 0 && look < static_cast<int>(looks.size()) ? &looks[static_cast<std::size_t>(look)] : nullptr;
    int i = static_cast<int>(part);
    while (i >= 0) {
        const auto k = static_cast<std::size_t>(i);
        if (l && l->paints[k]) return *l->paints[k];
        if (paints[k]) return *paints[k];
        if (kFallback[k] < 0) return Dye::ofColor(defaultColor(static_cast<CreaturePart>(k)));
        i = kFallback[k];
    }
    return Dye::ofColor(Pal::Stone);
}

const CreatureFeature* CreatureDef::feature(CreatureFeatureKind which) const {
    for (const CreatureFeature& f : features) {
        if (f.kind == which) return &f;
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

        if (key == "creature") return start(words);
        if (!open_) return error("expected 'creature <id>', got '" + std::string(key) + "'");
        CreatureDef& c = out_.species_.back();
        if (key == "name") {
            if (rest.empty()) return error("expected 'name <display name>'");
            c.name = std::string(rest);
        } else if (key == "kind") {
            word(words, kKinds, "kind", [&](int i) { c.kind = static_cast<CreatureKind>(i); });
        } else if (key == "body") {
            body(words);
        } else if (key == "size") {
            if (words.size() != 2) return error("expected 'size <scale>'");
            number(words[1], 0.1f, 6.0f, c.size, "a size");
        } else if (key == "vary") {
            if (words.size() != 2) return error("expected 'vary <min>-<max>'");
            const auto r = parseFloatRange(words[1]);
            if (!r || r->first < 0.3f || r->second > 3.0f) return error("expected 'vary <min>-<max>' within 0.3-3");
            c.varyMin = r->first, c.varyMax = r->second;
        } else if (key == "paint") {
            if (words.size() < 2) return error("expected 'paint <part>=<paint> ...'");
            paints(std::span(words).subspan(1), c.paints);
        } else if (key == "look") {
            look(words);
        } else if (key == "feature") {
            feature(words);
        } else if (key == "gait") {
            word(words, kGaits, "gait", [&](int i) { c.gait = static_cast<Gait>(i); });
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
            habitat(words);
        } else if (key == "settlements") {
            settlements(words);
        } else if (key == "weight") {
            if (words.size() != 2) return error("expected 'weight <number>'");
            number(words[1], 0.0f, 1000.0f, c.weight, "a weight");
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
                  "' (name kind body size vary paint look feature gait speed health attack temper senses group roam "
                  "habitat settlements weight loot solid grazes swims)");
        }
    }

    void finish() {
        for (CreatureDef& c : out_.species_) {
            if (!c.hasBody) errors_.push_back("creature '" + c.id + "' has no 'body' line");
            if (c.looks.empty()) c.looks.push_back({"", 1.0f, {}});
        }
        if (out_.species_.empty()) errors_.push_back("no creatures defined");
    }

private:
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
        if (!r || r->first < lo || r->second > hi) {
            error("expected " + what + " as <min>-<max> within " + shortNumber(lo) + "-" + shortNumber(hi) + ", got '" +
                  std::string(text) + "'");
            return false;
        }
        outLo = r->first, outHi = r->second;
        return true;
    }

    template <std::size_t N, typename Set>
    void word(const std::vector<std::string_view>& words, const std::string_view (&names)[N], const char* key, Set set) {
        if (words.size() != 2) return error(std::string("expected '") + key + " " + joined(names) + "'");
        const int i = indexOf(names, words[1]);
        if (i < 0) return error("unknown " + std::string(key) + " '" + std::string(words[1]) + "' (" + joined(names) + ")");
        set(i);
    }

    void start(const std::vector<std::string_view>& words) {
        open_ = false;
        if (words.size() != 2) return error("expected 'creature <id>'");
        const std::string id(words[1]);
        if (out_.find(id)) return error("creature '" + id + "' is defined twice");
        CreatureDef c;
        c.id = id;
        c.name = id;
        out_.species_.push_back(std::move(c));
        open_ = true;
    }

    std::optional<Dye> creaturePaint(std::string_view word) {
        std::optional<Dye> paint = parseDye(word);
        if (!paint || paint->kind == Dye::Kind::Skin || paint->kind == Dye::Kind::Hair) {
            error("bad paint '" + std::string(word) + "' (a palette color or a material)");
            return std::nullopt;
        }
        return paint;
    }

    // part=paint words into `out`. False after an error.
    bool paints(std::span<const std::string_view> words, CreaturePaints& out) {
        const Params p = splitParams(words);
        if (!p.badWord.empty()) {
            error("expected <part>=<paint>, got '" + p.badWord + "'");
            return false;
        }
        for (const auto& [k, v] : p.values) {
            const int part = indexOf(kParts, k);
            if (part < 0) {
                error("unknown part '" + std::string(k) + "' (" + joined(kParts) + ")");
                return false;
            }
            const std::optional<Dye> paint = creaturePaint(v);
            if (!paint) return false;
            out[static_cast<std::size_t>(part)] = *paint;
        }
        return true;
    }

    void body(const std::vector<std::string_view>& words) {
        if (words.size() < 2) return error("expected 'body " + joined(kPlans) + " [key=value ...]'");
        const int plan = indexOf(kPlans, words[1]);
        if (plan < 0) return error("unknown body plan '" + std::string(words[1]) + "' (" + joined(kPlans) + ")");
        CreatureDef& c = out_.species_.back();
        c.plan = static_cast<BodyPlan>(plan);
        c.body = defaultBodyParams(c.plan);
        c.hasBody = true;
        const Params p = splitParams(std::span(words).subspan(2));
        if (!p.badWord.empty()) return error("expected key=value, got '" + p.badWord + "'");
        for (const auto& [k, v] : p.values) {
            BodyParams& b = c.body;
            struct Key {
                std::string_view name;
                float* value;
                float lo, hi;
            };
            const Key keys[] = {{"length", &b.length, 0.05f, 4.0f},    {"height", &b.height, 0.05f, 4.0f},
                                {"width", &b.width, 0.05f, 4.0f},      {"legs", &b.legs, 0.0f, 3.0f},
                                {"thickness", &b.thickness, 0.005f, 0.5f}, {"head", &b.head, 0.0f, 1.5f},
                                {"neck", &b.neck, 0.0f, 2.0f},         {"slope", &b.slope, -30.0f, 90.0f},
                                {"snout", &b.snout, 0.0f, 3.0f},       {"tilt", &b.tilt, -45.0f, 60.0f},
                                {"feet", &b.feet, 0.3f, 4.0f}};
            const Key* found = nullptr;
            for (const Key& key : keys) {
                if (key.name == k) found = &key;
            }
            if (!found) {
                return error("unknown body key '" + std::string(k) +
                             "' (length height width legs thickness head neck slope snout tilt feet)");
            }
            if (!number(v, found->lo, found->hi, *found->value, "a " + std::string(k))) return;
        }
    }

    void look(const std::vector<std::string_view>& words) {
        if (words.size() < 2) return error("expected 'look <name> [weight=N] [<part>=<paint> ...]'");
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
        out_.species_.back().looks.push_back(std::move(l));
    }

    void feature(const std::vector<std::string_view>& words) {
        if (words.size() < 3) return error("expected 'feature <kind> <shape> [size=..] [chance=..] [paint=..]'");
        const int kind = indexOf(kFeatureKinds, words[1]);
        if (kind < 0) return error("unknown feature '" + std::string(words[1]) + "' (" + joined(kFeatureKinds) + ")");
        CreatureFeature f;
        f.kind = static_cast<CreatureFeatureKind>(kind);
        const std::span<const std::string_view> shapes = creatureFeatureShapes(f.kind);
        const auto shape = std::find(shapes.begin(), shapes.end(), words[2]);
        if (shape == shapes.end()) {
            std::string list;
            for (const std::string_view s : shapes) list += (list.empty() ? "" : "|") + std::string(s);
            return error("unknown " + std::string(words[1]) + " shape '" + std::string(words[2]) + "' (" + list + ")");
        }
        f.shape = static_cast<int>(shape - shapes.begin());
        const Params p = splitParams(std::span(words).subspan(3));
        if (!p.badWord.empty()) return error("expected key=value, got '" + p.badWord + "'");
        for (const auto& [k, v] : p.values) {
            if (k == "size") {
                if (!number(v, 0.1f, 4.0f, f.size, "a size")) return;
            } else if (k == "chance") {
                if (!number(v, 0.0f, 1.0f, f.chance, "a chance")) return;
            } else if (k == "paint") {
                f.paint = creaturePaint(v);
                if (!f.paint) return;
            } else {
                return error("unknown feature key '" + std::string(k) + "' (size chance paint)");
            }
        }
        CreatureDef& c = out_.species_.back();
        if (c.feature(f.kind)) return error("feature '" + std::string(words[1]) + "' is given twice");
        c.features.push_back(std::move(f));
    }

    void attack(const std::vector<std::string_view>& words) {
        CreatureAttackDef& a = out_.species_.back().attack;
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
        CreatureDef& c = out_.species_.back();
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
        CreatureDef& c = out_.species_.back();
        c.group = static_cast<GroupKind>(kind);
        c.groupMin = r->first, c.groupMax = r->second;
    }

    void habitat(const std::vector<std::string_view>& words) {
        Habitat& h = out_.species_.back().habitat;
        const Params p = splitParams(std::span(words).subspan(1));
        if (!p.badWord.empty() || p.values.empty()) {
            return error("expected 'habitat [ground=a|b] [forest=..] [region=..] [meadow=..] [cold=..] [shore=..] [water=..] [height=..]'");
        }
        for (const auto& [k, v] : p.values) {
            if (k == "ground") {
                h.grounds = 0;
                std::string_view options = v;
                while (!options.empty()) {
                    const std::size_t bar = options.find('|');
                    const std::string_view g = options.substr(0, bar);
                    const int i = indexOf(kGrounds, g);
                    if (i < 0) return error("unknown ground '" + std::string(g) + "' (" + joined(kGrounds) + ")");
                    h.grounds |= static_cast<std::uint8_t>(1u << i);
                    options = bar == std::string_view::npos ? std::string_view{} : options.substr(bar + 1);
                }
            } else if (k == "forest") {
                if (!range(v, 0.0f, 1.0f, h.forestMin, h.forestMax, "a forest range")) return;
            } else if (k == "region") {
                if (!range(v, 0.0f, 1.0f, h.regionMin, h.regionMax, "a forest region range")) return;
            } else if (k == "meadow") {
                if (!range(v, 0.0f, 1.0f, h.meadowMin, h.meadowMax, "a meadow range")) return;
            } else if (k == "cold") {
                if (!range(v, 0.0f, 1.0f, h.coldMin, h.coldMax, "a cold range")) return;
            } else if (k == "shore") {
                if (!range(v, 0.0f, 1.0f, h.shoreMin, h.shoreMax, "a shore range")) return;
            } else if (k == "water") {
                if (!number(v, 1.0f, 30.0f, h.water, "a distance to water")) return;
            } else if (k == "height") {
                if (!range(v, 0.0f, 500.0f, h.heightMin, h.heightMax, "a height range")) return;
            } else {
                return error("unknown habitat key '" + std::string(k) + "' (ground forest region meadow cold shore water height)");
            }
        }
    }

    void settlements(const std::vector<std::string_view>& words) {
        CreatureDef& c = out_.species_.back();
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

    CreatureDb& out_;
    std::vector<std::string>& errors_;
    bool open_ = false;
    int line_ = 0;
};

bool CreatureDb::parse(std::string_view text, CreatureDb& out, std::vector<std::string>& errors) {
    out = CreatureDb{};
    const std::size_t before = errors.size();
    CreatureParser parser(out, errors);
    engine::forEachLine(text, [&](int number, std::string_view line) { parser.parseLine(number, line); });
    parser.finish();
    return errors.size() == before;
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

std::vector<std::string> CreatureDb::materials() const {
    std::vector<std::string> out;
    const auto add = [&](const std::optional<Dye>& p) {
        if (p && p->kind == Dye::Kind::Material) out.push_back(p->material);
    };
    for (const CreatureDef& c : species_) {
        for (const auto& p : c.paints) add(p);
        for (const CreatureLook& l : c.looks) {
            for (const auto& p : l.paints) add(p);
        }
        for (const CreatureFeature& f : c.features) add(f.paint);
    }
    std::sort(out.begin(), out.end());
    out.erase(std::unique(out.begin(), out.end()), out.end());
    return out;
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
    engine::logInfo("creatures: %d species", static_cast<int>(db.size()));
    db_ = std::move(db);
    return true;
}

}  // namespace rpg
