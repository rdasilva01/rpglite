#include "game/forging/forge_data.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <optional>

#include "engine/core/text.h"

namespace rpg {

// --- profiles -----------------------------------------------------------------------------------

ForgeProfile::ForgeProfile() {
    center.fill(static_cast<float>(kForgeRows) * 0.5f);
}

float ForgeProfile::mass() const {
    float m = 0.0f;
    for (const float t : thick) m += t;
    return m;
}

int ForgeProfile::first() const {
    for (int i = 0; i < kForgeColumns; ++i) {
        if (thick[static_cast<std::size_t>(i)] >= kMinThick) return i;
    }
    return -1;
}

int ForgeProfile::last() const {
    for (int i = kForgeColumns - 1; i >= 0; --i) {
        if (thick[static_cast<std::size_t>(i)] >= kMinThick) return i;
    }
    return -1;
}

float ForgeProfile::middle() const {
    float m = 0.0f, sum = 0.0f;
    for (int i = 0; i < kForgeColumns; ++i) {
        const float t = thick[static_cast<std::size_t>(i)];
        m += t;
        sum += t * (static_cast<float>(i) + 0.5f);
    }
    return m > 0.0f ? sum / m : static_cast<float>(kForgeColumns) * 0.5f;
}

bool ForgeProfile::filled(int column, int row) const {
    if (column < 0 || column >= kForgeColumns || row < 0 || row >= kForgeRows) return false;
    const auto c = static_cast<std::size_t>(column);
    const float t = thick[c];
    if (t < kMinThick) return false;
    // The rows its span covers, its edges rounded the same way in every column (so
    // neighbors line up); a thin column still shows the one cell holding its middle.
    const int top = static_cast<int>(std::lround(center[c] - t * 0.5f));
    const int bottom = std::max(top + 1, static_cast<int>(std::lround(center[c] + t * 0.5f)));
    return row >= top && row < bottom;
}

std::string_view strikeEffectName(StrikeEffect effect) {
    switch (effect) {
        case StrikeEffect::None: return "none";
        case StrikeEffect::Draw: return "draw";
        case StrikeEffect::Upset: return "upset";
        case StrikeEffect::Bevel: return "bevel";
        case StrikeEffect::Point: return "point";
        case StrikeEffect::Bend: return "bend";
        case StrikeEffect::Fold: return "fold";
        case StrikeEffect::Pack: return "pack";
    }
    return "none";
}

bool TechniqueDef::forMetal(std::string_view metal) const {
    return metals.empty() || std::find(metals.begin(), metals.end(), metal) != metals.end();
}

std::vector<std::string> ForgeClass::expanded() const {
    std::vector<std::string> out;
    for (const ForgeStep& s : steps) {
        for (int i = 0; i < s.count; ++i) out.push_back(s.technique);
    }
    return out;
}

// --- the parser ---------------------------------------------------------------------------------

class ForgeParser {
public:
    ForgeParser(ForgeDb& out, std::vector<std::string>& errors) : out_(out), errors_(errors) {}

    void parseLine(int number, std::string_view raw) {
        line_ = number;
        const std::string_view text = engine::trim(engine::stripComment(raw));
        if (rowsLeft_ > 0) {
            shapeRow(text);
            return;
        }
        const std::vector<std::string_view> words = engine::splitWords(text);
        if (words.empty()) return;
        const std::string_view key = words[0];
        const std::string_view rest = engine::trim(text.substr(key.size()));
        if (key == "technique") {
            if (words.size() != 2) return error("expected 'technique <id>'");
            if (out_.technique(words[1])) return error("technique '" + std::string(words[1]) + "' is defined twice");
            out_.techniques_.push_back({});
            out_.techniques_.back().id = std::string(words[1]);
            out_.techniques_.back().name = out_.techniques_.back().id;
            technique_ = out_.techniques_.size() - 1;
            class_ = kNone;
        } else if (key == "class") {
            startClass(words);
        } else if (key == "metal") {
            parseMetal(words);
        } else if (key == "meter" || key == "heat" || key == "score") {
            parseTuning(key, words);
        } else if (key == "grade") {
            parseGrade(words);
        } else if (key == "xp") {
            parseXp(words);
        } else if (technique_ != kNone) {
            techniqueKey(key, words, rest);
        } else if (class_ != kNone) {
            classKey(key, words, rest);
        } else {
            error("unknown key '" + std::string(key) + "' (top level: technique class metal meter heat score grade xp)");
        }
    }

    void finish() {
        if (rowsLeft_ > 0) error("shape ends early: expected " + std::to_string(kForgeRows) + " rows");
        // Every name a step or a rule uses is a technique (or an event); metals exist.
        const auto known = [&](const std::string& name) {
            return name == "reheat" || name == "cooled" || out_.technique(name) != nullptr;
        };
        for (const TechniqueDef& t : out_.techniques_) {
            for (const ForgeRule& r : t.rules) {
                for (const std::string& n : r.names) {
                    if (!known(n)) errors_.push_back("technique '" + t.id + "': a rule names '" + n + "', which isn't a technique");
                }
            }
            for (const std::string& m : t.metals) {
                if (!out_.metal(m)) errors_.push_back("technique '" + t.id + "': no metal '" + m + "'");
            }
            if (t.rank >= 2 && t.rules.empty()) errors_.push_back("technique '" + t.id + "' has a rank but no rules");
        }
        for (const ForgeClass& c : out_.classes_) {
            if (c.target.mass() <= 0.0f) errors_.push_back("class '" + c.name + "' has no shape");
            for (const ForgeStep& s : c.steps) {
                if (!out_.technique(s.technique)) {
                    errors_.push_back("class '" + c.name + "': step '" + s.technique + "' isn't a technique");
                }
            }
        }
        std::sort(out_.grades_.begin(), out_.grades_.end(),
                  [](const ForgeGrade& a, const ForgeGrade& b) { return a.quality < b.quality; });
    }

private:
    static constexpr std::size_t kNone = static_cast<std::size_t>(-1);

    void error(const std::string& message) { errors_.push_back("line " + std::to_string(line_) + ": " + message); }

    // "name=value" settings: calls fn(name, value) for each; false on a malformed one.
    template <typename Fn>
    bool settings(const std::vector<std::string_view>& words, std::size_t from, Fn fn) {
        for (std::size_t i = from; i < words.size(); ++i) {
            const std::size_t eq = words[i].find('=');
            if (eq == std::string_view::npos) {
                error("expected '<name>=<value>', got '" + std::string(words[i]) + "'");
                return false;
            }
            if (!fn(words[i].substr(0, eq), words[i].substr(eq + 1))) return false;
        }
        return true;
    }

    bool number(std::string_view name, std::string_view value, float lo, float hi, float& out) {
        const std::optional<float> v = engine::parseFloat(value);
        if (!v || *v < lo || *v > hi) {
            char range[48];
            std::snprintf(range, sizeof(range), "%g..%g", static_cast<double>(lo), static_cast<double>(hi));
            error(std::string(name) + ": expected a number in " + range);
            return false;
        }
        out = *v;
        return true;
    }

    void parseMetal(const std::vector<std::string_view>& words) {
        const std::optional<int> tier = words.size() >= 3 ? engine::parseInt(words[2]) : std::nullopt;
        if (!tier || *tier < 1 || *tier > 99) return error("expected 'metal <id> <item tier> [<name>]'");
        ForgeMetal m;
        m.id = std::string(words[1]);
        m.tier = *tier;
        m.name = words.size() >= 4 ? std::string(words[3]) : m.id;
        out_.metals_.push_back(std::move(m));
        technique_ = class_ = kNone;
    }

    void parseTuning(std::string_view key, const std::vector<std::string_view>& words) {
        ForgeTuning& t = out_.tuning_;
        settings(words, 1, [&](std::string_view name, std::string_view value) {
            if (key == "meter") {
                if (name == "period") return number(name, value, 0.2f, 10.0f, t.period);
                if (name == "zone") return number(name, value, 0.01f, 0.5f, t.zone);
                if (name == "widen") return number(name, value, 0.0f, 1.0f, t.widen);
                if (name == "max") return number(name, value, 1.0f, 5.0f, t.widenMax);
            } else if (key == "heat") {
                if (name == "cool") return number(name, value, 0.0f, 2.0f, t.cool);
                if (name == "strike") return number(name, value, 0.0f, 1.0f, t.strike);
                if (name == "furnace") return number(name, value, 0.05f, 60.0f, t.furnace);
                if (name == "wait") return number(name, value, 0.05f, 60.0f, t.wait);
                if (name == "range") return number(name, value, 0.0f, 100.0f, t.range);
                if (name == "cooled") return number(name, value, 0.0f, 1.0f, t.cooled);
                if (name == "quench") return number(name, value, 0.0f, 1.0f, t.quench);
                if (name == "crack") return number(name, value, 0.0f, 10.0f, t.crack);
            } else {
                if (name == "shape") return number(name, value, 0.0f, 1.0f, t.shapeWeight);
                if (name == "timing") return number(name, value, 0.0f, 1.0f, t.timingWeight);
                if (name == "steps") return number(name, value, 0.0f, 1.0f, t.stepsWeight);
                if (name == "fit") {
                    const std::size_t dash = value.find('-');
                    const std::optional<float> lo = engine::parseFloat(value.substr(0, dash));
                    const std::optional<float> hi =
                        dash == std::string_view::npos ? std::nullopt : engine::parseFloat(value.substr(dash + 1));
                    if (!lo || !hi || *lo < 0.0f || *hi > 1.0f || *lo >= *hi) {
                        error("fit: expected '<low>-<high>' within 0..1");
                        return false;
                    }
                    t.fitLow = *lo;
                    t.fitHigh = *hi;
                    return true;
                }
            }
            error("unknown " + std::string(key) + " setting '" + std::string(name) + "'");
            return false;
        });
        technique_ = class_ = kNone;
    }

    void parseGrade(const std::vector<std::string_view>& words) {
        const std::optional<int> q = words.size() >= 3 ? engine::parseInt(words[1]) : std::nullopt;
        const std::optional<float> score = words.size() >= 3 ? engine::parseFloat(words[2]) : std::nullopt;
        if (!q || *q < kMinQuality || *q > kMaxQuality || !score || *score < 0.0f || *score > 1.0f) {
            return error("expected 'grade <quality -1..4> <min score 0..1> [rank=<2..4>]'");
        }
        ForgeGrade g{*q, *score, 0};
        settings(words, 3, [&](std::string_view name, std::string_view value) {
            const std::optional<int> rank = engine::parseInt(value);
            if (name != "rank" || !rank || *rank < 2 || *rank > 4) {
                error("grade: expected 'rank=<2..4>'");
                return false;
            }
            g.rank = *rank;
            return true;
        });
        out_.grades_.push_back(g);
        technique_ = class_ = kNone;
    }

    void parseXp(const std::vector<std::string_view>& words) {
        settings(words, 1, [&](std::string_view name, std::string_view value) {
            const std::optional<int> q = engine::parseInt(name);
            float x = 0.0f;
            if (!q || *q < kMinQuality || *q > kMaxQuality) {
                error("xp: expected '<quality -1..4>=<share>'");
                return false;
            }
            if (!number("xp", value, 0.0f, 100.0f, x)) return false;
            out_.xp_[static_cast<std::size_t>(*q - kMinQuality)] = x;
            return true;
        });
        technique_ = class_ = kNone;
    }

    void techniqueKey(std::string_view key, const std::vector<std::string_view>& words, std::string_view rest) {
        TechniqueDef& t = out_.techniques_[technique_];
        if (key == "name") {
            if (rest.empty()) return error("expected 'name <display name>'");
            t.name = std::string(rest);
        } else if (key == "desc") {
            t.desc = std::string(rest);
        } else if (key == "strike") {
            std::optional<StrikeEffect> effect;
            for (int e = 1; e <= static_cast<int>(StrikeEffect::Pack); ++e) {
                if (words.size() >= 2 && strikeEffectName(static_cast<StrikeEffect>(e)) == words[1]) {
                    effect = static_cast<StrikeEffect>(e);
                }
            }
            if (!effect) return error("expected 'strike draw|upset|bevel|point|bend|fold|pack [strength=x] [reach=n] [ideal=x] [heat=x] [cold=x]'");
            t.kind = TechniqueKind::Strike;
            t.effect = *effect;
            settings(words, 2, [&](std::string_view name, std::string_view value) {
                if (name == "strength") return number(name, value, 0.0f, 10.0f, t.strength);
                if (name == "reach") return number(name, value, 0.5f, 40.0f, t.reach);
                if (name == "ideal") return number(name, value, 0.05f, 0.95f, t.ideal);
                if (name == "heat") return number(name, value, 0.0f, 1.0f, t.heatCost);
                if (name == "cold") return number(name, value, 0.0f, 1.0f, t.cold);
                error("strike: unknown setting '" + std::string(name) + "' (strength reach ideal heat cold)");
                return false;
            });
        } else if (key == "action" || key == "quench") {
            if (words.size() != 1) return error("expected '" + std::string(key) + "' alone");
            t.kind = key == "action" ? TechniqueKind::Action : TechniqueKind::Quench;
        } else if (key == "rank") {
            const std::optional<int> rank = words.size() == 2 ? engine::parseInt(words[1]) : std::nullopt;
            if (!rank || (*rank != 0 && (*rank < 2 || *rank > 4))) return error("expected 'rank 0|2|3|4'");
            t.rank = *rank;
        } else if (key == "metals") {
            if (words.size() < 2) return error("expected 'metals <metal> ...'");
            for (std::size_t i = 1; i < words.size(); ++i) t.metals.emplace_back(words[i]);
        } else if (key == "rule") {
            parseRule(words, t);
        } else {
            error("unknown technique key '" + std::string(key) + "' (name desc strike action quench rank metals rule)");
        }
    }

    void parseRule(const std::vector<std::string_view>& words, TechniqueDef& t) {
        if (words.size() < 3) return error("expected 'rule <kind> ...'");
        const std::string_view kind = words[1];
        ForgeRule r;
        const auto nums = [&](std::size_t from, std::size_t n, float& a, float& b) {
            if (words.size() < from + n) return false;
            const std::optional<float> x = engine::parseFloat(words[from]);
            if (!x) return false;
            a = *x;
            if (words.size() > from + 1) {
                const std::optional<float> y = engine::parseFloat(words[from + 1]);
                if (!y) return false;
                b = *y;
            }
            return words.size() <= from + 2;
        };
        if (kind == "before" || kind == "after") {
            if (words.size() != 4) return error("expected 'rule " + std::string(kind) + " <a> <b>'");
            r.kind = kind == "before" ? ForgeRule::Kind::Before : ForgeRule::Kind::After;
            r.names = {std::string(words[2]), std::string(words[3])};
        } else if (kind == "count") {
            const std::optional<int> n = words.size() == 4 ? engine::parseInt(words[3]) : std::nullopt;
            if (!n || *n < 1) return error("expected 'rule count <a> <n>'");
            r.kind = ForgeRule::Kind::Count;
            r.names = {std::string(words[2])};
            r.count = *n;
        } else if (kind == "heat" || kind == "timing") {
            r.kind = kind == "heat" ? ForgeRule::Kind::Heat : ForgeRule::Kind::Timing;
            r.names = {std::string(words[2])};
            if (!nums(3, 1, r.min, r.max) || r.min > r.max) {
                return error("expected 'rule " + std::string(kind) + " <a> <min> [<max>]' (0..1)");
            }
        } else if (kind == "hour") {
            r.kind = ForgeRule::Kind::Hour;
            r.names = {std::string(words[2])};
            if (words.size() != 5 || !nums(3, 2, r.min, r.max) || r.min < 0.0f || r.max > 24.0f) {
                return error("expected 'rule hour <a> <from> <to>' (0..24)");
            }
        } else if (kind == "finish") {
            r.kind = ForgeRule::Kind::Finish;
            for (std::size_t i = 2; i < words.size(); ++i) r.names.emplace_back(words[i]);
        } else {
            return error("unknown rule '" + std::string(kind) + "' (before after count heat hour timing finish)");
        }
        t.rules.push_back(std::move(r));
    }

    void startClass(const std::vector<std::string_view>& words) {
        technique_ = class_ = kNone;
        std::optional<WeaponClass> weapon;
        for (int i = 1; i <= static_cast<int>(kLastWeaponClass); ++i) {
            if (words.size() == 2 && weaponClassName(static_cast<WeaponClass>(i)) == words[1]) {
                weapon = static_cast<WeaponClass>(i);
            }
        }
        // Armor pieces' classes are named by their equipment slot (game/equipment).
        const std::optional<EquipSlot> armor = !weapon && words.size() == 2 ? parseEquipSlot(words[1]) : std::nullopt;
        if (!weapon && !(armor && outfitSlot(*armor))) {
            return error("expected 'class sword|axe|spear|dagger|hammer|pickaxe|...' or an armor slot (head chest legs feet hands)");
        }
        if (weapon ? out_.forClass(*weapon) != nullptr : out_.forArmor(*armor) != nullptr) {
            return error("class '" + std::string(words[1]) + "' is defined twice");
        }
        ForgeClass c;
        if (weapon) c.weapon = *weapon;
        c.armor = armor;
        c.name = std::string(words[1]);
        out_.classes_.push_back(std::move(c));
        class_ = out_.classes_.size() - 1;
    }

    void classKey(std::string_view key, const std::vector<std::string_view>& words, std::string_view rest) {
        ForgeClass& c = out_.classes_[class_];
        if (key == "name") {
            if (rest.empty()) return error("expected 'name <display name>'");
            c.name = std::string(rest);
        } else if (key == "steps") {
            c.steps.clear();
            for (std::size_t i = 1; i < words.size(); ++i) {
                const std::size_t colon = words[i].find(':');
                ForgeStep s{std::string(words[i].substr(0, colon)), 1};
                if (colon != std::string_view::npos) {
                    const std::optional<int> n = engine::parseInt(words[i].substr(colon + 1));
                    if (!n || *n < 1 || *n > 9) return error("steps: expected '<technique>[:<1..9>]'");
                    s.count = *n;
                }
                c.steps.push_back(std::move(s));
            }
            if (c.steps.empty()) return error("expected 'steps <technique>[:<count>] ...'");
        } else if (key == "billet") {
            if (words.size() != 2 || !number("billet", words[1], 1.0f, static_cast<float>(kForgeRows), c.billet)) return;
        } else if (key == "shape") {
            if (words.size() != 1) return error("expected 'shape' alone, followed by the rows");
            rowsLeft_ = kForgeRows;
            row_ = 0;
            cells_.assign(static_cast<std::size_t>(kForgeColumns * kForgeRows), '.');
        } else {
            error("unknown class key '" + std::string(key) + "' (name steps billet shape)");
        }
    }

    void shapeRow(std::string_view text) {
        --rowsLeft_;
        if (text.size() != static_cast<std::size_t>(kForgeColumns)) {
            error("shape rows need exactly " + std::to_string(kForgeColumns) + " characters, this one has " +
                  std::to_string(text.size()));
        } else {
            for (int x = 0; x < kForgeColumns; ++x) {
                const char ch = text[static_cast<std::size_t>(x)];
                if (ch != '.' && ch != 'X' && ch != 'E') {
                    error("shape: '.' is empty, 'X' metal, 'E' metal with a beveled edge; got '" + std::string(1, ch) + "'");
                    break;
                }
                cells_[static_cast<std::size_t>(row_ * kForgeColumns + x)] = ch;
            }
        }
        ++row_;
        if (rowsLeft_ == 0) buildTarget();
    }

    void buildTarget() {
        ForgeProfile& p = out_.classes_[class_].target;
        p = ForgeProfile{};
        for (int x = 0; x < kForgeColumns; ++x) {
            int top = -1, bottom = -1;
            bool edge = false;
            for (int y = 0; y < kForgeRows; ++y) {
                const char ch = cells_[static_cast<std::size_t>(y * kForgeColumns + x)];
                if (ch == '.') continue;
                if (top < 0) top = y;
                bottom = y;
                edge = edge || ch == 'E';
            }
            if (top < 0) continue;
            const auto c = static_cast<std::size_t>(x);
            p.thick[c] = static_cast<float>(bottom - top + 1);
            p.center[c] = static_cast<float>(top + bottom + 1) * 0.5f;
            p.edge[c] = edge ? 1.0f : 0.0f;
        }
    }

    ForgeDb& out_;
    std::vector<std::string>& errors_;
    std::size_t technique_ = kNone;
    std::size_t class_ = kNone;
    int line_ = 0;
    int rowsLeft_ = 0;
    int row_ = 0;
    std::vector<char> cells_;
};

bool ForgeDb::parse(std::string_view text, ForgeDb& out, std::vector<std::string>& errors) {
    out = ForgeDb{};
    const std::size_t before = errors.size();
    ForgeParser parser(out, errors);
    engine::forEachLine(text, [&](int number, std::string_view line) { parser.parseLine(number, line); });
    parser.finish();
    return errors.size() == before;
}

bool ForgeDb::validate(const ItemDb& items, std::vector<std::string>& errors) const {
    const std::size_t before = errors.size();
    for (const ItemDef& item : items.items()) {
        if (!item.teaches.empty() && !technique(item.teaches)) {
            errors.push_back("item '" + item.id + "' teaches '" + item.teaches + "', which isn't a technique");
        }
    }
    return errors.size() == before;
}

const TechniqueDef* ForgeDb::technique(std::string_view id) const {
    for (const TechniqueDef& t : techniques_) {
        if (t.id == id) return &t;
    }
    return nullptr;
}

const ForgeClass* ForgeDb::forClass(WeaponClass weapon) const {
    for (const ForgeClass& c : classes_) {
        if (c.weapon == weapon && !c.armor) return &c;
    }
    return nullptr;
}

const ForgeClass* ForgeDb::forArmor(EquipSlot slot) const {
    for (const ForgeClass& c : classes_) {
        if (c.armor == slot) return &c;
    }
    return nullptr;
}

const ForgeClass* ForgeDb::forItem(const ItemDef& item) const {
    if (item.weapon != WeaponClass::None) return forClass(item.weapon);
    return item.equip.slot ? forArmor(*item.equip.slot) : nullptr;
}

const ForgeMetal* ForgeDb::metalOfTier(int tier) const {
    for (const ForgeMetal& m : metals_) {
        if (m.tier == tier) return &m;
    }
    return nullptr;
}

const ForgeMetal* ForgeDb::metal(std::string_view id) const {
    for (const ForgeMetal& m : metals_) {
        if (m.id == id) return &m;
    }
    return nullptr;
}

}  // namespace rpg
