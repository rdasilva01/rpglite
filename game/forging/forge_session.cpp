#include "game/forging/forge_session.h"

#include <algorithm>
#include <cmath>

#include "engine/math/hash.h"
#include "engine/math/scalar.h"

namespace rpg {
namespace {

int countOf(const std::vector<ForgeEvent>& log, std::string_view what) {
    return static_cast<int>(std::count_if(log.begin(), log.end(), [&](const ForgeEvent& e) { return e.what == what; }));
}

bool inHours(float hour, float from, float to) {
    return from <= to ? hour >= from && hour < to : hour >= from || hour < to;
}

// The grades if the data has none.
const std::vector<ForgeGrade>& defaultGrades() {
    static const std::vector<ForgeGrade> grades = {
        {-1, 0.0f, 0}, {0, 0.4f, 0}, {1, 0.68f, 0}, {2, 0.68f, 2}, {3, 0.76f, 3}, {4, 0.84f, 4},
    };
    return grades;
}

}  // namespace

bool ruleMet(const ForgeRule& rule, const std::vector<ForgeEvent>& log) {
    if (rule.names.empty()) return false;
    const std::string& a = rule.names[0];
    const auto firstOf = [&](const std::string& what) {
        for (std::size_t i = 0; i < log.size(); ++i) {
            if (log[i].what == what) return static_cast<int>(i);
        }
        return -1;
    };
    const auto lastOf = [&](const std::string& what) {
        for (std::size_t i = log.size(); i-- > 0;) {
            if (log[i].what == what) return static_cast<int>(i);
        }
        return -1;
    };
    const auto every = [&](auto test) {
        bool any = false;
        for (const ForgeEvent& e : log) {
            if (e.what != a) continue;
            if (!test(e)) return false;
            any = true;
        }
        return any;
    };
    switch (rule.kind) {
        case ForgeRule::Kind::Before: {
            if (rule.names.size() < 2) return false;
            const int i = firstOf(a), j = firstOf(rule.names[1]);
            return i >= 0 && j >= 0 && i < j;
        }
        case ForgeRule::Kind::After: {
            if (rule.names.size() < 2) return false;
            const int i = lastOf(a), j = lastOf(rule.names[1]);
            return i >= 0 && j >= 0 && i > j;
        }
        case ForgeRule::Kind::Count: return countOf(log, a) >= rule.count;
        case ForgeRule::Kind::Heat:
            return every([&](const ForgeEvent& e) { return e.heat >= rule.min - 1e-4f && e.heat <= rule.max + 1e-4f; });
        case ForgeRule::Kind::Hour: return every([&](const ForgeEvent& e) { return inHours(e.hour, rule.min, rule.max); });
        case ForgeRule::Kind::Timing: return every([&](const ForgeEvent& e) { return e.accuracy >= rule.min - 1e-4f; });
        case ForgeRule::Kind::Finish: {
            // After the last hammer blow, the named events (others ignored) in this order.
            std::size_t from = 0;
            for (std::size_t i = 0; i < log.size(); ++i) {
                if (log[i].kind == TechniqueKind::Strike) from = i + 1;
            }
            std::size_t next = 0;
            for (std::size_t i = from; i < log.size() && next < rule.names.size(); ++i) {
                if (log[i].what == rule.names[next]) ++next;
            }
            return next == rule.names.size();
        }
    }
    return false;
}

bool techniqueApplied(const TechniqueDef& technique, const std::vector<ForgeEvent>& log) {
    if (technique.rules.empty()) return false;
    return std::all_of(technique.rules.begin(), technique.rules.end(), [&](const ForgeRule& r) { return ruleMet(r, log); });
}

int commonSteps(const std::vector<std::string>& a, const std::vector<std::string>& b) {
    std::vector<int> row(b.size() + 1, 0), prev(b.size() + 1, 0);
    for (std::size_t i = 1; i <= a.size(); ++i) {
        for (std::size_t j = 1; j <= b.size(); ++j) {
            row[j] = a[i - 1] == b[j - 1] ? prev[j - 1] + 1 : std::max(prev[j], row[j - 1]);
        }
        std::swap(row, prev);
    }
    return prev[b.size()];
}

float needleAt(float t, float period) {
    return 0.5f - 0.5f * std::cos(engine::kTwoPi * t / std::max(period, 0.05f));
}

float timingAccuracy(float needle, float ideal, float zone) {
    return std::clamp(1.0f - std::abs(needle - ideal) / (3.0f * std::max(zone, 1e-3f)), 0.0f, 1.0f);
}

float zoneHalfWidth(const ForgeTuning& tuning, int smithing, int recipeLevel) {
    const float above = static_cast<float>(std::max(0, smithing - recipeLevel));
    return tuning.zone * std::min(tuning.widenMax, 1.0f + tuning.widen * above);
}

ForgeScore scoreForge(const ForgeDb& db, const ForgeClass& cls, std::string_view metal, const ForgePiece& piece,
                      const std::vector<ForgeEvent>& log, const std::set<std::string>& known) {
    const ForgeTuning& t = db.tuning();
    ForgeScore s;
    s.fit = shapeFit(piece.shape, cls.target);
    s.shape = std::clamp((s.fit - t.fitLow) / std::max(t.fitHigh - t.fitLow, 1e-3f), 0.0f, 1.0f);
    float accuracy = 0.0f;
    int strikes = 0;
    std::vector<std::string> done;
    for (const ForgeEvent& e : log) {
        if (e.kind == TechniqueKind::Strike) {
            accuracy += e.accuracy;
            ++strikes;
        }
        if (e.cracked) ++s.cracks;
        if (e.kind == TechniqueKind::Rule) continue;  // reheats and cooling aren't steps
        if (e.kind == TechniqueKind::Quench && e.heat < t.quench) {
            s.softQuench = true;  // too cold to harden: as if it wasn't quenched
            continue;
        }
        done.push_back(e.what);
    }
    s.timing = strikes > 0 ? accuracy / static_cast<float>(strikes) : 0.0f;
    const std::vector<std::string> steps = cls.expanded();
    s.steps = steps.empty() ? 1.0f : static_cast<float>(commonSteps(steps, done)) / static_cast<float>(steps.size());
    const float weights = std::max(t.shapeWeight + t.timingWeight + t.stepsWeight, 1e-3f);
    s.total = (t.shapeWeight * s.shape + t.timingWeight * s.timing + t.stepsWeight * s.steps) / weights;

    // Ranked techniques that were applied (rank 3 and 4 ones only if known), best first.
    bool rank[5] = {};
    for (int r = 4; r >= 2; --r) {
        for (const TechniqueDef& tech : db.techniques()) {
            if (tech.rank != r || !tech.forMetal(metal)) continue;
            if (r >= 3 && !known.contains(tech.id)) continue;
            if (!techniqueApplied(tech, log)) continue;
            s.applied.push_back(tech.id);
            rank[r] = true;
            if (r == 2 && !known.contains(tech.id)) s.discovered.push_back(tech.id);
        }
    }
    const auto ranksUpTo = [&](int r) {
        for (int k = 2; k <= r; ++k) {
            if (!rank[k]) return false;
        }
        return true;
    };
    const std::span<const ForgeGrade> grades = db.grades().empty() ? std::span<const ForgeGrade>(defaultGrades()) : db.grades();
    s.base = kMinQuality;
    for (const ForgeGrade& g : grades) {
        if (s.total + 1e-5f >= g.score && (g.rank == 0 || ranksUpTo(g.rank))) s.base = std::max(s.base, g.quality);
    }
    if (s.softQuench) s.base = std::min(s.base, 0);  // soft: never better than Common
    s.quality = std::max(kMinQuality, s.base - s.cracks);
    return s;
}

// --- the session ----------------------------------------------------------------------------------

ForgeSession::ForgeSession(const ForgeDb& db, ForgeSetup setup) : db_(&db), setup_(std::move(setup)) {
    if (const ForgeClass* c = setup_.armor ? db.forArmor(*setup_.armor) : db.forClass(setup_.weapon)) cls_ = *c;
    piece_ = billetFor(cls_);
}

float ForgeSession::zone() const {
    return zoneHalfWidth(db_->tuning(), setup_.smithing, setup_.recipeLevel);
}

void ForgeSession::addEvent(ForgeEvent e) {
    if (e.hour == 0.0f) e.hour = hour_;
    log_.push_back(std::move(e));
}

void ForgeSession::cool(float amount) {
    heat_ = std::clamp(heat_ - amount, 0.0f, 1.0f);
}

void ForgeSession::tick(float dt, float hour) {
    hour_ = hour;
    if (done_) return;
    meter_ += dt;
    const ForgeTuning& t = db_->tuning();
    if (reheating_) {
        heat_ = std::min(1.0f, heat_ + reheatRate_ * dt);
        reheatLeft_ -= dt;
        if (reheatLeft_ <= 0.0f) {
            heat_ = 1.0f;
            reheating_ = false;
            coolArmed_ = true;
            addEvent({"reheat", TechniqueKind::Rule, 0.0f, 0.0f, 0.0f, heat_, hour});
        }
        return;
    }
    cool(t.cool * (0.4f + heat_) * dt);
    if (coolArmed_ && heat_ < t.cooled) {
        coolArmed_ = false;
        addEvent({"cooled", TechniqueKind::Rule, 0.0f, 0.0f, 0.0f, heat_, hour});
    }
}

bool ForgeSession::available(const TechniqueDef& t, const std::set<std::string>& known) const {
    return t.forMetal(setup_.metal) && (t.rank == 0 || known.contains(t.id));
}

bool ForgeSession::select(const std::string& technique, const std::set<std::string>& known) {
    const TechniqueDef* t = db_->technique(technique);
    if (!t || t->kind != TechniqueKind::Strike || !available(*t, known)) return false;
    selected_ = technique;
    return true;
}

const TechniqueDef* ForgeSession::selected() const {
    return selected_.empty() ? nullptr : db_->technique(selected_);
}

void ForgeSession::aim(float x) {
    aimed_ = true;
    aimX_ = std::clamp(x, 0.0f, static_cast<float>(kForgeColumns));
    meter_ = 0.0f;
}

ForgeSession::Strike ForgeSession::strike(float hour, std::optional<float> power) {
    const TechniqueDef* t = selected();
    if (!t || !aimed_ || done_ || reheating_) return {};
    const Strike s = strikeWith(*t, aimX_, power.value_or(needle()), hour);
    aimed_ = false;
    return s;
}

ForgeSession::Strike ForgeSession::strikeWith(const TechniqueDef& t, float x, float power, float hour) {
    Strike s;
    if (done_ || reheating_ || t.kind != TechniqueKind::Strike) return s;
    hour_ = hour;
    const ForgeTuning& tune = db_->tuning();
    s.done = true;
    const int f = piece_.shape.first(), l = piece_.shape.last();
    const bool wholePiece = t.effect == StrikeEffect::Fold || t.effect == StrikeEffect::Point;
    s.hit = f >= 0 && (wholePiece || (x >= static_cast<float>(f) - 0.5f && x <= static_cast<float>(l) + 1.5f));
    if (t.effect == StrikeEffect::Fold && !canFold(piece_)) {
        s.tooThick = true;  // nothing happens: draw it out first
        s.hit = false;
    }
    power = std::clamp(power, 0.0f, 1.0f);
    s.accuracy = timingAccuracy(power, t.ideal, zone());
    const float ratio = std::clamp(power / std::max(t.ideal, 0.05f), 0.25f, 1.6f);
    const float hot = 0.45f + 0.55f * std::clamp(heat_ / 0.8f, 0.0f, 1.0f);
    s.amount = t.strength * ratio * hot;
    ++strikes_;
    if (!s.hit) {  // the hammer rings on the bare anvil
        cool(t.heatCost < 0.0f ? tune.strike : t.heatCost);
        return s;
    }
    if (heat_ < t.cold && t.cold > 0.0f) {  // cold metal may crack, the more the colder and harder
        const float risk = tune.crack * (t.cold - heat_) / t.cold * (0.5f + power);
        const float roll = engine::unitFloat(engine::hashCombine(setup_.seed ^ 0x6f0c7a1u, static_cast<std::uint32_t>(strikes_)));
        if (roll < risk) {
            s.cracked = true;
            piece_.cracks.push_back(std::clamp(static_cast<int>(std::floor(x)), 0, kForgeColumns - 1));
        }
    }
    const float heat = heat_;
    applyStrike(piece_, t.effect, x, s.amount, t.reach);
    cool(t.heatCost < 0.0f ? tune.strike : t.heatCost);
    if (s.cracked && !piece_.cracks.empty()) {  // keep the crack on metal after the blow moved it
        int& c = piece_.cracks.back();
        const int nf = piece_.shape.first(), nl = piece_.shape.last();
        if (nf >= 0) c = std::clamp(c, nf, nl);
    }
    addEvent({t.id, TechniqueKind::Strike, x, power, s.accuracy, heat, hour, s.cracked});
    return s;
}

bool ForgeSession::act(const TechniqueDef& t, float hour) {
    if (done_ || reheating_ || t.kind != TechniqueKind::Action) return false;
    hour_ = hour;
    addEvent({t.id, TechniqueKind::Action, 0.0f, 0.0f, 0.0f, heat_, hour});
    return true;
}

void ForgeSession::reheat(bool furnace) {
    if (done_ || reheating_) return;
    const ForgeTuning& t = db_->tuning();
    reheating_ = true;
    aimed_ = false;
    reheatLeft_ = std::max(0.05f, furnace ? t.furnace : t.wait);
    reheatRate_ = (1.0f - heat_) / reheatLeft_;
}

void ForgeSession::quench(float hour) {
    if (done_) return;
    hour_ = hour;
    reheating_ = false;
    std::string id = "quench";
    for (const TechniqueDef& t : db_->techniques()) {
        if (t.kind == TechniqueKind::Quench) {
            id = t.id;
            break;
        }
    }
    addEvent({id, TechniqueKind::Quench, 0.0f, 0.0f, 0.0f, heat_, hour});
    heat_ = 0.0f;  // hissing in the water: cold steel now
    done_ = true;
    aimed_ = false;
}

}  // namespace rpg
