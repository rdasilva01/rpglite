#include "game/forging/forging.h"

#include <algorithm>
#include <cmath>

#include "engine/core/file.h"
#include "engine/core/log.h"
#include "engine/math/hash.h"
#include "game/crafting/crafting.h"
#include "game/forging/forge_piece.h"

namespace rpg {
namespace {

using engine::Vec3;

constexpr std::uint32_t kPieceSalt = 0x3f09a1c5u;

engine::Rgba8 paint(Pal entry, float alpha = 1.0f) {
    engine::Rgba8 c = engine::toRgba8(color(entry));
    c.a = static_cast<std::uint8_t>(std::clamp(alpha, 0.0f, 1.0f) * 255.0f + 0.5f);
    return c;
}

}  // namespace

bool Forging::load(const std::string& path, const ItemDb& items) {
    const std::optional<std::string> text = engine::readTextFile(path);
    if (!text) return false;
    ForgeDb db;
    std::vector<std::string> errors;
    if (!ForgeDb::parse(*text, db, errors) || !db.validate(items, errors)) {
        for (const std::string& e : errors) engine::logError("%s %s", path.c_str(), e.c_str());
        engine::logError("forging not reloaded: fix the errors above and press F5");
        return false;
    }
    db_ = std::move(db);
    engine::logInfo("forging: %d techniques, %d classes, %d metals", static_cast<int>(db_.techniques().size()),
                    static_cast<int>(db_.classes().size()), static_cast<int>(db_.metals().size()));
    return true;
}

bool Forging::learn(const std::string& id) {
    if (!db_.technique(id) || known_.contains(id)) return false;
    known_.insert(id);
    return true;
}

Forging::Read Forging::read(const ItemDef& book) {
    if (book.teaches.empty()) return Read::NotABook;
    if (!db_.technique(book.teaches)) return Read::Unknown;
    if (knows(book.teaches)) return Read::Known;
    learn(book.teaches);
    return Read::Learned;
}

bool Forging::forgeable(const RecipeDef& recipe, const ItemDb& items) const {
    if (recipe.station != Station::Anvil) return false;
    const ItemDef* out = items.find(recipe.output.item);
    return out && db_.forItem(*out) && db_.metalOfTier(out->tier);  // weapons, tools and armor (game/equipment)
}

bool Forging::start(const RecipeDef& recipe, std::uint64_t anvil, ForgeWorld& w) {
    if (!w.inventory || !w.items || !w.skills || !w.playerSkills || !forgeable(recipe, *w.items)) return false;
    const int level = w.playerSkills->level(*w.skills, recipe.skill);
    const CraftCheck check = checkCraft(recipe, *w.inventory, level);
    if (check.block == CraftBlock::Skill) {
        if (w.toast) w.toast(craftNeedsText(recipe, *w.skills), Pal::Rose);
        return false;
    }
    if (check.block == CraftBlock::Missing) {
        for (const ItemStack& in : recipe.inputs) {
            if (w.inventory->count(in.item) < in.count) {
                if (w.toast) w.toast("Missing " + std::string(w.items->name(in.item)), Pal::Rose);
                break;
            }
        }
        return false;
    }
    for (const ItemStack& in : recipe.inputs) w.inventory->remove(in.item, in.count);  // into the fire
    const ItemDef* out = w.items->find(recipe.output.item);
    ForgeSetup setup;
    setup.item = recipe.output.item;
    setup.recipe = recipe.id;
    setup.metal = db_.metalOfTier(out->tier)->id;
    setup.weapon = out->weapon;
    if (out->weapon == WeaponClass::None) setup.armor = out->equip.slot;
    setup.smithing = level;
    setup.recipeLevel = recipe.level;
    setup.seed = engine::hashCombine(engine::hashCombine(w.seed ^ kPieceSalt, ++pieces_), engine::hashString(recipe.id));
    session_.emplace(db_, setup);
    recipe_ = recipe;
    outcome_.reset();
    anvil_ = anvil;
    blows_ = 0;
    lastBlow_ = {};
    engine::logInfo("forging %s (%s, Smithing %d)", recipe.output.item.c_str(), setup.metal.c_str(), level);
    return true;
}

void Forging::tick(float dt, ForgeWorld& w) {
    if (working()) session_->tick(dt, w.hour);
}

void Forging::sparks(ForgeWorld& w, float amount, bool cracked) {
    if (!w.particles) return;
    const std::uint32_t seed = engine::hashCombine(session_->setup().seed, static_cast<std::uint32_t>(blows_));
    engine::Particle spark;
    spark.position = w.anvil;
    spark.color = paint(cracked ? Pal::Cream : Pal::Butter);
    spark.size = 0.045f;
    spark.endSize = 0.0f;
    spark.life = 0.4f;
    spark.gravity = 8.0f;
    spark.drag = 2.0f;
    spark.floor = w.anvil.y - 0.86f;
    const int count = 6 + static_cast<int>(std::lround(std::min(amount, 2.0f) * 6.0f));
    w.particles->burst(spark, count, {0.0f, 1.0f, 0.0f}, 1.2f, 1.5f, 4.0f, seed);
    spark.color = paint(Pal::Yellow);
    spark.size = 0.03f;
    w.particles->burst(spark, count / 2, {0.0f, 1.0f, 0.0f}, 1.5f, 1.0f, 3.0f, seed + 1);
}

void Forging::handle(const ForgeRequest& request, ForgeWorld& w) {
    if (!session_) return;
    ForgeSession& s = *session_;
    switch (request.kind) {
        case ForgeRequest::Kind::None: return;
        case ForgeRequest::Kind::Select: s.select(request.technique, known_); return;
        case ForgeRequest::Kind::Aim:
            if (s.selected() && !s.done() && !s.reheating()) s.aim(request.x);
            return;
        case ForgeRequest::Kind::CancelAim: s.cancelAim(); return;
        case ForgeRequest::Kind::Strike: {
            if (!s.aimed()) return;
            const float x = s.aimX();
            const ForgeSession::Strike blow =
                s.strike(w.hour, request.power >= 0.0f ? std::optional<float>(request.power) : std::nullopt);
            if (!blow.done) return;
            ++blows_;
            lastBlow_ = blow;
            lastBlowX_ = x;
            if (blow.tooThick) {
                if (w.toast) w.toast("Too thick to fold: draw it out first", Pal::Rose);
            } else if (!blow.hit) {
                if (w.toast) w.toast("The hammer rings on the bare anvil", Pal::Umber);
            } else {
                sparks(w, blow.amount, blow.cracked);
                if (blow.cracked && w.toast) w.toast("It cracked! Too cold to work", Pal::Rose);
            }
            return;
        }
        case ForgeRequest::Kind::Act: {
            const TechniqueDef* t = db_.technique(request.technique);
            if (t && s.available(*t, known_)) s.act(*t, w.hour);
            return;
        }
        case ForgeRequest::Kind::Reheat: s.reheat(w.furnaceNear); return;
        case ForgeRequest::Kind::Quench:
            if (!s.done()) {
                s.quench(w.hour);
                finish(w);
            }
            return;
        case ForgeRequest::Kind::Close: close(w); return;
    }
}

void Forging::finish(ForgeWorld& w) {
    ForgeSession& s = *session_;
    ForgeOutcome out;
    out.score = scoreForge(db_, s.forgeClass(), s.setup().metal, s.piece(), s.log(), known_);
    for (const std::string& id : out.score.discovered) {
        learn(id);
        const TechniqueDef* t = db_.technique(id);
        if (w.toast) w.toast("You discovered: " + (t ? t->name : id) + "!", Pal::Violet);
    }
    out.made = {s.setup().item, recipe_ ? std::max(1, recipe_->output.count) : 1, out.score.quality};
    out.made.shape = forgedShape(s.piece().shape);  // the piece as it came off the anvil
    out.xp = recipe_ ? recipe_->xp * db_.xpScale(out.score.quality) : 0.0f;
    if (w.give) w.give(out.made);
    if (w.addXp && recipe_ && !recipe_->skill.empty() && out.xp > 0.0f) w.addXp(recipe_->skill, out.xp);
    if (w.particles) {  // the quench: a hiss of steam off the anvil
        engine::Particle steam;
        steam.position = w.anvil + Vec3{0.0f, 0.1f, 0.0f};
        steam.color = paint(Pal::StoneLight, 0.8f);
        steam.size = 0.12f;
        steam.endSize = 0.4f;
        steam.life = 1.2f;
        steam.gravity = -1.2f;
        steam.drag = 2.5f;
        steam.fadeOut = 0.7f;
        w.particles->burst(steam, 18, {0.0f, 1.0f, 0.0f}, 0.7f, 0.6f, 1.6f, s.setup().seed ^ 0x51ea3u);
    }
    engine::logInfo("forged %s: quality %d (fit %.2f, shape %.2f, timing %.2f, steps %.2f, total %.2f, cracks %d)",
                    out.made.item.c_str(), out.score.quality, static_cast<double>(out.score.fit),
                    static_cast<double>(out.score.shape), static_cast<double>(out.score.timing),
                    static_cast<double>(out.score.steps), static_cast<double>(out.score.total), out.score.cracks);
    engine::logInfo("forged shape: %s@%d#%s", out.made.item.c_str(), out.made.quality, encodeShape(out.made.shape).c_str());
    outcome_ = std::move(out);
}

void Forging::close(ForgeWorld& w) {
    if (working()) {  // walked off mid-work: quenched as it is
        session_->quench(w.hour);
        finish(w);
    }
    session_.reset();
    recipe_.reset();
    outcome_.reset();
    anvil_ = 0;
}

std::vector<ItemStack> Forging::inputsInProgress() const {
    if (!working() || !recipe_) return {};
    return recipe_->inputs;
}

}  // namespace rpg
