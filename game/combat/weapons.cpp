#include "game/combat/weapons.h"

#include <algorithm>
#include <array>
#include <optional>
#include <tuple>

#include "engine/core/file.h"
#include "engine/core/log.h"
#include "engine/core/text.h"
#include "engine/math/scalar.h"
#include "game/palette.h"

namespace rpg {
namespace {

using engine::Vec3;

constexpr std::array<std::string_view, static_cast<std::size_t>(PoseBone::Count)> kBoneNames = {
    "root",    "body",    "head",   "arm_l",  "arm_r", "leg_l",  "leg_r",
    "elbow_l", "elbow_r", "knee_l", "knee_r", "grip",  "offset", "squash"};
constexpr const char* kBoneList = "root body head arm_l arm_r leg_l leg_r elbow_l elbow_r knee_l knee_r grip offset squash";

std::optional<PoseBone> parseBone(std::string_view word) {
    for (std::size_t i = 0; i < kBoneNames.size(); ++i) {
        if (kBoneNames[i] == word) return static_cast<PoseBone>(i);
    }
    return std::nullopt;
}

float smooth(float x) {
    return x * x * (3.0f - 2.0f * x);
}

class Parser {
public:
    Parser(WeaponDb& out, std::vector<std::string>& errors, std::vector<Moveset>& movesets,
           std::vector<ProjectileDef>& projectiles)
        : out_(out), errors_(errors), movesets_(movesets), projectiles_(projectiles) {}

    void parseLine(int lineNumber, std::string_view raw) {
        line_ = lineNumber;
        raw_ = raw;
        const std::string_view text = engine::trim(engine::stripComment(raw));
        const std::vector<std::string_view> words = engine::splitWords(text);
        if (words.empty()) return;
        const std::string_view key = words[0];

        if (key == "moveset") {
            attack_ = -1;
            projectile_ = -1;
            if (words.size() != 2) return error("expected 'moveset <name>'");
            for (const Moveset& m : movesets_) {
                if (m.name == words[1]) return error("moveset '" + std::string(words[1]) + "' is defined twice");
            }
            movesets_.push_back({});
            movesets_.back().name = std::string(words[1]);
            moveset_ = static_cast<int>(movesets_.size()) - 1;
            return;
        }
        if (key == "projectile") {
            moveset_ = -1;
            attack_ = -1;
            if (words.size() != 2) return error("expected 'projectile <name>'");
            for (const ProjectileDef& p : projectiles_) {
                if (p.name == words[1]) return error("projectile '" + std::string(words[1]) + "' is defined twice");
            }
            projectiles_.push_back({});
            projectiles_.back().name = std::string(words[1]);
            projectile_ = static_cast<int>(projectiles_.size()) - 1;
            return;
        }
        if (projectile_ >= 0) return projectileKey(words);
        if (moveset_ < 0) return error("expected 'moveset' or 'projectile', got '" + std::string(key) + "'");
        Moveset& set = movesets_[static_cast<std::size_t>(moveset_)];
        if (key == "attack") {
            if (words.size() != 2) return error("expected 'attack <name>'");
            if (set.find(words[1]) >= 0) return error("attack '" + std::string(words[1]) + "' is defined twice");
            set.attacks.push_back({});
            set.attacks.back().name = std::string(words[1]);
            attack_ = static_cast<int>(set.attacks.size()) - 1;
            attackLines_.emplace_back(moveset_, attack_, line_);
            return;
        }
        if (movesetKey(set, words)) return;
        if (attack_ < 0) return error("unknown moveset key '" + std::string(key) + "' (or an attack key before 'attack')");
        attackKey(set.attacks[static_cast<std::size_t>(attack_)], words);
    }

    void finish() {
        // Chains: every step's shorter places must exist (an "LLH" needs "LL" and "L"), and
        // finishers get a name (from the attack's when none is given).
        for (const auto& [set, attack, line] : attackLines_) {
            const Moveset& m = movesets_[static_cast<std::size_t>(set)];
            AttackDef& a = movesets_[static_cast<std::size_t>(set)].attacks[static_cast<std::size_t>(attack)];
            const std::string at = "line " + std::to_string(line) + ": ";
            if (a.chain.empty()) {
                if (!a.finisher.empty()) errors_.push_back(at + "attack '" + a.name + "' has a finisher name but no chain");
                continue;
            }
            for (std::size_t n = 1; n < a.chain.size(); ++n) {
                if (m.step(std::string_view(a.chain).substr(0, n)) < 0) {
                    errors_.push_back(at + "chain " + a.chain + " in moveset '" + m.name + "' needs a step " +
                                      a.chain.substr(0, n) + " before it");
                }
            }
            if (a.isFinisher() && a.finisher.empty()) a.finisher = displayName(a.name);
            if (!a.isFinisher() && !a.finisher.empty()) {
                errors_.push_back(at + "only a 3-step chain finishes a combo ('" + a.name + "' is " + a.chain + ")");
            }
        }
        for (const auto& [set, attack, name, line] : shootNames_) {
            int index = -1;
            for (std::size_t i = 0; i < projectiles_.size(); ++i) {
                if (projectiles_[i].name == name) index = static_cast<int>(i);
            }
            if (index < 0) {
                errors_.push_back("line " + std::to_string(line) + ": no projectile '" + name + "'");
                continue;
            }
            movesets_[static_cast<std::size_t>(set)].attacks[static_cast<std::size_t>(attack)].projectile = index;
        }
        const auto byTime = [](const PoseKey& x, const PoseKey& y) { return x.t < y.t; };
        for (Moveset& m : movesets_) {
            for (PoseTrack& t : m.stance) std::stable_sort(t.keys.begin(), t.keys.end(), byTime);
            for (AttackDef& a : m.attacks) {
                for (PoseTrack& t : a.pose) std::stable_sort(t.keys.begin(), t.keys.end(), byTime);
            }
        }
        (void)out_;
    }

private:
    void error(const std::string& message) { errors_.push_back("line " + std::to_string(line_) + ": " + message); }

    // "cyclone_slash" -> "Cyclone Slash".
    static std::string displayName(std::string_view id) {
        std::string out(id);
        bool start = true;
        for (char& c : out) {
            if (c == '_') {
                c = ' ';
                start = true;
            } else {
                if (start && c >= 'a' && c <= 'z') c = static_cast<char>(c - 'a' + 'A');
                start = false;
            }
        }
        return out;
    }

    std::optional<float> number(std::string_view word) {
        const std::optional<float> v = engine::parseFloat(word);
        if (!v) error("expected a number, got '" + std::string(word) + "'");
        return v;
    }

    // Reads `count` numbers after the key; false (with an error) if they're not there.
    bool numbers(const std::vector<std::string_view>& words, std::size_t count, float* out, std::size_t optional = 0) {
        if (words.size() < count + 1 - optional || words.size() > count + 1) {
            error("'" + std::string(words[0]) + "' expects " + std::to_string(count - optional) +
                  (optional ? "-" + std::to_string(count) : "") + " numbers");
            return false;
        }
        for (std::size_t i = 1; i < words.size(); ++i) {
            const std::optional<float> v = engine::parseFloat(words[i]);
            if (!v) {
                error("'" + std::string(words[0]) + "': expected a number, got '" + std::string(words[i]) + "'");
                return false;
            }
            out[i - 1] = *v;
        }
        return true;
    }

    // Bone values: angles in degrees, the body offset in meters.
    static Vec3 boneValue(PoseBone bone, Vec3 v) {
        if (bone == PoseBone::Offset || bone == PoseBone::Squash) return v;
        return {engine::radians(v.x), engine::radians(v.y), engine::radians(v.z)};
    }

    // "<bone> x y z [<bone> x y z ...]" from words[first] on, into tracks at time t.
    bool poseGroups(const std::vector<std::string_view>& words, std::size_t first, float t, PoseTracks& tracks,
                    bool linear = false) {
        if (first >= words.size() || (words.size() - first) % 4 != 0) {
            error(std::string("expected '<bone> <x> <y> <z>' groups (bones: ") + kBoneList + ")");
            return false;
        }
        for (std::size_t i = first; i < words.size(); i += 4) {
            const std::optional<PoseBone> bone = parseBone(words[i]);
            if (!bone) {
                error("unknown bone '" + std::string(words[i]) + "' (bones: " + kBoneList + ")");
                return false;
            }
            float v[3];
            for (int k = 0; k < 3; ++k) {
                const std::optional<float> f = engine::parseFloat(words[i + 1 + static_cast<std::size_t>(k)]);
                if (!f) {
                    error("bone '" + std::string(words[i]) + "': expected three numbers");
                    return false;
                }
                v[k] = *f;
            }
            if (*bone == PoseBone::Squash && (std::min({v[0], v[1], v[2]}) < 0.2f || std::max({v[0], v[1], v[2]}) > 3.0f)) {
                error("squash: three scale factors, 0.2-3 (1 1 1 is none)");
                return false;
            }
            PoseTrack* track = nullptr;
            for (PoseTrack& tr : tracks) track = tr.bone == *bone ? &tr : track;
            if (!track) {
                tracks.push_back({*bone, {}});
                track = &tracks.back();
            }
            track->keys.push_back({t, boneValue(*bone, {v[0], v[1], v[2]}), linear});
        }
        return true;
    }

    bool movesetKey(Moveset& set, const std::vector<std::string_view>& words) {
        const std::string_view key = words[0];
        if (key == "hand") {
            if (words.size() != 2 || (words[1] != "right" && words[1] != "left")) error("expected 'hand right|left'");
            else set.hand = words[1] == "left" ? Hand::Left : Hand::Right;
            return true;
        }
        if (key == "grip") {
            float v[3];
            if (numbers(words, 3, v)) set.grip = boneValue(PoseBone::Grip, {v[0], v[1], v[2]});
            return true;
        }
        if (key == "carry") {
            float v[3];
            if (numbers(words, 3, v)) {
                set.carry = boneValue(PoseBone::Grip, {v[0], v[1], v[2]});
                set.hasCarry = true;
            }
            return true;
        }
        if (key == "aim") {
            if (words.size() != 1) error("expected 'aim' alone");
            else set.aim = true;
            return true;
        }
        if (key == "trail") {
            const std::optional<engine::Rgb8> c = words.size() == 2 ? findColor(words[1]) : std::nullopt;
            if (!c) error("expected 'trail <palette color>' (see game/palette.h)");
            else set.trailColor = engine::toVec3(*c);
            return true;
        }
        if (key == "stance") {
            poseGroups(words, 1, 0.0f, set.stance);
            return true;
        }
        return false;
    }

    void attackKey(AttackDef& a, const std::vector<std::string_view>& words) {
        const std::string_view key = words[0];
        float v[4] = {};
        if (key == "input") {
            if (words.size() != 2 || (words[1] != "primary" && words[1] != "secondary" && words[1] != "guard")) {
                return error("expected 'input primary|secondary|guard'");
            }
            if (!a.chain.empty()) return error("a chain step takes its input from its chain (L: LMB, H: RMB)");
            a.input = words[1] == "primary" ? AttackInput::Primary
                                            : (words[1] == "guard" ? AttackInput::Guard : AttackInput::Secondary);
        } else if (key == "chain") {
            if (words.size() != 2 || words[1].size() > kMaxChain || words[1].find_first_not_of("LH") != std::string_view::npos) {
                return error("expected 'chain <1-3 of L and H>' (L: light, LMB; H: heavy, RMB)");
            }
            if (movesets_[static_cast<std::size_t>(moveset_)].step(words[1]) >= 0) {
                return error("chain " + std::string(words[1]) + " is defined twice");
            }
            a.chain = std::string(words[1]);
            a.input = a.chain.back() == kHeavy ? AttackInput::Secondary : AttackInput::Primary;
        } else if (key == "finisher") {
            // The rest of the line is the name.
            const std::string_view line = engine::trim(engine::stripComment(raw_));
            const std::string_view name = engine::trim(line.substr(std::min(line.size(), key.size())));
            if (name.empty()) return error("expected 'finisher <name>'");
            a.finisher = std::string(name);
        } else if (key == "timing") {
            if (!numbers(words, 3, v)) return;
            if (v[0] < 0.0f || v[1] < 0.0f || v[2] < 0.0f || v[0] + v[1] + v[2] <= 0.0f) {
                return error("timing: milliseconds can't be negative, and the total must be above 0");
            }
            a.windup = v[0] / 1000.0f, a.active = v[1] / 1000.0f, a.recovery = v[2] / 1000.0f;
        } else if (key == "combo") {
            if (!numbers(words, 2, v)) return;
            if (v[0] < 0.0f || v[1] < 0.0f) return error("combo: milliseconds can't be negative");
            a.link = v[0] / 1000.0f, a.comboWindow = v[1] / 1000.0f;
        } else if (key == "damage" || key == "knockback" || key == "move" || key == "stamina" || key == "mana" ||
                   key == "lunge" || key == "hitstop" || key == "slow" || key == "shake" || key == "launch" ||
                   key == "stagger") {
            if (!numbers(words, 1, v)) return;
            if (key != "lunge" && v[0] < 0.0f) return error("'" + std::string(key) + "' can't be negative");
            if (key == "damage") a.damage = v[0];
            if (key == "knockback") a.knockback = v[0];
            if (key == "move") a.move = engine::clamp(v[0], 0.0f, 1.0f);
            if (key == "stamina") a.stamina = v[0];
            if (key == "mana") a.mana = v[0];
            if (key == "lunge") a.lunge = v[0];
            if (key == "hitstop") a.hitstop = v[0] / 1000.0f;
            if (key == "slow") a.slow = v[0];
            if (key == "shake") a.shake = engine::clamp(v[0], 0.0f, 1.0f);
            if (key == "launch") a.launch = v[0];
            if (key == "stagger") a.stagger = v[0];
        } else if (key == "shots") {
            if (!numbers(words, 2, v, 1)) return;
            if (v[0] < 1.0f || v[0] > 9.0f || v[1] < 0.0f || v[1] > 180.0f) {
                return error("shots: 1-9 projectiles, spread 0-180 degrees");
            }
            a.shots = static_cast<int>(v[0]);
            a.spread = engine::radians(v[1]);
        } else if (key == "arc") {
            if (!numbers(words, 2, v)) return;
            if (v[0] <= 0.0f || v[0] > 180.0f || v[1] <= 0.0f) return error("arc: half-angle 0-180 degrees, reach above 0");
            a.shape = {HitShape::Kind::Arc, engine::radians(v[0]), v[1], 0.0f, 0};
        } else if (key == "thrust") {
            if (!numbers(words, 3, v, 1)) return;
            if (v[0] <= 0.0f || v[1] <= 0.0f || v[2] < 0.0f) return error("thrust: length and thickness above 0");
            a.shape = {HitShape::Kind::Thrust, 0.0f, v[0], v[1], static_cast<int>(v[2])};
        } else if (key == "slam") {
            if (!numbers(words, 2, v)) return;
            if (v[0] <= 0.0f) return error("slam: radius above 0");
            a.shape = {HitShape::Kind::Slam, 0.0f, v[0], v[1], 0};
        } else if (key == "pierce") {
            if (!numbers(words, 1, v)) return;
            a.shape.pierce = std::max(0, static_cast<int>(v[0]));
        } else if (key == "shoot") {
            if (words.size() != 2) return error("expected 'shoot <projectile>'");
            shootNames_.emplace_back(moveset_, attack_, std::string(words[1]), line_);
        } else if (key == "charge") {
            if (!numbers(words, 3, v)) return;
            if (v[0] <= 0.0f || v[1] <= 0.0f || v[2] <= 0.0f) return error("charge: time and multipliers above 0");
            a.chargeTime = v[0] / 1000.0f, a.chargeDamage = v[1], a.chargeKnockback = v[2];
        } else if (key == "hold" || key == "armored") {
            if (words.size() != 1) return error("expected '" + std::string(key) + "' alone");
            if (key == "hold") a.hold = true;
            if (key == "armored") a.armored = true;
        } else if (key == "guard") {
            if (!numbers(words, 2, v)) return;
            if (v[0] < 0.0f || v[0] > 1.0f || v[1] < 0.0f) return error("guard: blocked share 0..1, parry window in ms");
            a.guard = v[0], a.parry = v[1] / 1000.0f;
        } else if (key == "iframes") {
            if (!numbers(words, 2, v)) return;
            if (v[0] < 0.0f || v[1] < v[0]) return error("iframes: from <= to, in ms");
            a.iframeStart = v[0] / 1000.0f, a.iframeEnd = v[1] / 1000.0f;
        } else if (key == "key") {
            if (words.size() < 2) return error("expected 'key <t> [linear] <bone> <x> <y> <z> ...'");
            const std::optional<float> t = engine::parseFloat(words[1]);
            if (!t || *t < 0.0f || *t > 1.0f) return error("key: time must be 0..1 (of the whole attack)");
            const bool linear = words.size() > 2 && words[2] == "linear";
            poseGroups(words, linear ? 3 : 2, *t, a.pose, linear);
        } else {
            error("unknown attack key '" + std::string(key) +
                  "' (keys: chain finisher input timing combo damage arc thrust slam pierce shoot shots knockback "
                  "lunge move stamina mana charge hold guard iframes armored hitstop slow launch stagger shake key)");
        }
    }

    void projectileKey(const std::vector<std::string_view>& words) {
        ProjectileDef& p = projectiles_[static_cast<std::size_t>(projectile_)];
        const std::string_view key = words[0];
        float v[2] = {};
        if (key == "look") {
            if (words.size() != 2 || (words[1] != "arrow" && words[1] != "bolt")) return error("expected 'look arrow|bolt'");
            p.look = words[1] == "bolt" ? ProjectileDef::Look::Bolt : ProjectileDef::Look::Arrow;
        } else if (key == "speed") {
            if (!numbers(words, 2, v, 1)) return;
            if (words.size() == 2) v[1] = v[0];
            if (v[0] <= 0.0f || v[1] < v[0]) return error("speed: <min> [<max>], above 0, max >= min");
            p.speedMin = v[0], p.speedMax = v[1];
        } else if (key == "gravity" || key == "radius" || key == "life" || key == "stick" || key == "homing" ||
                   key == "burst") {
            if (!numbers(words, 1, v)) return;
            if (v[0] < 0.0f) return error("'" + std::string(key) + "' can't be negative");
            if (key == "gravity") p.gravity = v[0];
            if (key == "radius") p.radius = v[0];
            if (key == "life") p.life = v[0];
            if (key == "stick") p.stick = v[0];
            if (key == "homing") p.homing = v[0];
            if (key == "burst") p.burst = v[0];
        } else if (key == "ammo") {
            if (words.size() != 2) return error("expected 'ammo <item>'");
            p.ammo = std::string(words[1]);
        } else {
            error("unknown projectile key '" + std::string(key) +
                  "' (keys: look speed gravity radius life stick homing burst ammo)");
        }
    }

    WeaponDb& out_;
    std::vector<std::string>& errors_;
    std::vector<Moveset>& movesets_;
    std::vector<ProjectileDef>& projectiles_;
    int line_ = 0;
    std::string_view raw_;  // the line being parsed
    int moveset_ = -1, attack_ = -1, projectile_ = -1;
    std::vector<std::tuple<int, int, int>> attackLines_;              // moveset, attack, line
    std::vector<std::tuple<int, int, std::string, int>> shootNames_;  // moveset, attack, projectile, line
};

}  // namespace

std::string_view poseBoneName(PoseBone bone) {
    const auto i = static_cast<std::size_t>(bone);
    return i < kBoneNames.size() ? kBoneNames[i] : std::string_view{};
}

engine::Vec3 PoseTrack::at(float t) const {
    if (keys.empty()) return {};
    if (t <= keys.front().t) return keys.front().value;
    if (t >= keys.back().t) return keys.back().value;
    for (std::size_t i = 1; i < keys.size(); ++i) {
        if (t > keys[i].t) continue;
        const PoseKey& a = keys[i - 1];
        const PoseKey& b = keys[i];
        const float span = b.t - a.t;
        const float x = span > 1e-6f ? (t - a.t) / span : 1.0f;
        return engine::lerp(a.value, b.value, b.linear ? x : smooth(x));
    }
    return keys.back().value;
}

const PoseTrack* findTrack(const PoseTracks& tracks, PoseBone bone) {
    for (const PoseTrack& t : tracks) {
        if (t.bone == bone) return &t;
    }
    return nullptr;
}

int Moveset::find(std::string_view attack) const {
    for (std::size_t i = 0; i < attacks.size(); ++i) {
        if (attacks[i].name == attack) return static_cast<int>(i);
    }
    return -1;
}

int Moveset::first(AttackInput input) const {
    for (std::size_t i = 0; i < attacks.size(); ++i) {
        if (attacks[i].input == input) return static_cast<int>(i);
    }
    return -1;
}

int Moveset::step(std::string_view chain) const {
    if (chain.empty()) return -1;
    for (std::size_t i = 0; i < attacks.size(); ++i) {
        if (attacks[i].chain == chain) return static_cast<int>(i);
    }
    return -1;
}

bool Moveset::hasChains() const {
    return std::any_of(attacks.begin(), attacks.end(), [](const AttackDef& a) { return !a.chain.empty(); });
}

std::vector<std::string> Moveset::combos() const {
    std::vector<std::string> out;
    for (const AttackDef& a : attacks) {
        if (a.isFinisher()) out.push_back(a.chain);
    }
    return out;
}

bool WeaponDb::parse(std::string_view text, WeaponDb& out, std::vector<std::string>& errors) {
    const std::size_t before = errors.size();
    std::vector<Moveset> movesets;
    std::vector<ProjectileDef> projectiles;
    Parser parser(out, errors, movesets, projectiles);
    engine::forEachLine(text, [&](int line, std::string_view raw) { parser.parseLine(line, raw); });
    parser.finish();
    out.movesets_ = std::move(movesets);
    out.projectiles_ = std::move(projectiles);
    return errors.size() == before;
}

const Moveset* WeaponDb::moveset(std::string_view name) const {
    for (const Moveset& m : movesets_) {
        if (m.name == name) return &m;
    }
    return nullptr;
}

const Moveset* WeaponDb::forWeapon(WeaponClass weapon) const {
    if (weapon != WeaponClass::None) {
        if (const Moveset* m = moveset(weaponClassName(weapon))) return m;
    }
    return moveset("unarmed");
}

const ProjectileDef* WeaponDb::projectile(int index) const {
    return index >= 0 && index < static_cast<int>(projectiles_.size()) ? &projectiles_[static_cast<std::size_t>(index)]
                                                                       : nullptr;
}

int WeaponDb::projectileIndex(std::string_view name) const {
    for (std::size_t i = 0; i < projectiles_.size(); ++i) {
        if (projectiles_[i].name == name) return static_cast<int>(i);
    }
    return -1;
}

WeaponStats weaponStats(const ItemDef* item) {
    WeaponStats s;
    if (!item || item->weapon == WeaponClass::None) return s;  // bare hands (or punching with a stick)
    s.weapon = item->weapon;
    s.damage = item->damage > 0.0f ? item->damage : 5.0f;
    s.speed = item->attackSpeed;
    s.reach = item->reach;
    s.tier = item->tier;
    return s;
}

bool Weapons::load(const std::string& path) {
    const std::optional<std::string> text = engine::readTextFile(path);
    if (!text) {
        engine::logError("%s: can't read the file", path.c_str());
        return false;
    }
    WeaponDb db;
    std::vector<std::string> errors;
    if (!WeaponDb::parse(*text, db, errors)) {
        for (const std::string& e : errors) engine::logError("%s %s", path.c_str(), e.c_str());
        engine::logError("weapons not reloaded: fix the errors above and press F5");
        return false;
    }
    db_ = std::move(db);
    ++version_;
    return true;
}

}  // namespace rpg
