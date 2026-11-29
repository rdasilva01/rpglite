#include "game/crafting/workshop.h"

#include <algorithm>
#include <cmath>

#include "engine/core/log.h"

namespace rpg {
namespace {

constexpr int kRefreshTicks = 20;        // campfires are looked up three times a second
constexpr float kFireSearch = 60.0f;

}  // namespace

const PropKindSet& stationKinds() {
    static const PropKindSet kinds = [] {
        PropKindSet set;
        for (int s = 1; s < kStationCount; ++s) set.set(static_cast<std::size_t>(stationProp(static_cast<Station>(s))));
        return set;
    }();
    return kinds;
}

bool Workshop::load(const std::string& path, const ItemDb& items, const SkillDb& skills) {
    return recipes_.load(path, items, skills);
}

std::string Workshop::itemFor(Station station, const ItemDb& items) const {
    for (const ItemDef& item : items.items()) {
        if (!item.places.empty() && parseStation(item.places) == station) return item.id;
    }
    return {};
}

bool Workshop::tickPlacement(const ItemDef* hand, int handSlot, engine::Vec3 feet, float facing, bool place, bool turn,
                             WorkshopWorld& w) {
    const std::optional<Station> station = hand ? parseStation(hand->places) : std::nullopt;
    if (!station || *station == Station::Hand) {
        preview_.reset();
        turn_ = 0.0f;
        return false;
    }
    if (turn) turn_ = std::fmod(turn_ + kTurnStep, engine::kTwoPi);
    preview_ = placeStation(*station, feet, facing, turn_, w.surface, w.colliders);
    if (!place) return turn;
    if (!preview_->ok()) {
        if (w.toast) w.toast(std::string(placeBlockText(preview_->block)), Pal::Rose);
        return true;
    }
    if (place && w.inventory && (*w.inventory)[handSlot].item == hand->id && this->place(*preview_, w) != 0) {
        ItemStack& stack = (*w.inventory)[handSlot];
        if (--stack.count <= 0) stack.clear();
    }
    return true;
}

std::uint64_t Workshop::place(const Placement& placement, WorkshopWorld& w) {
    if (!w.world || !placement.ok()) return 0;
    const std::uint64_t id = w.world->placeProp(placement.prop());
    if (id && w.particles) {  // a puff of dust as it lands
        engine::Particle dust;
        dust.position = placement.position + engine::Vec3{0.0f, 0.1f, 0.0f};
        dust.color = engine::toRgba8(color(Pal::Sand));
        dust.color.a = 200;
        dust.size = 0.14f;
        dust.endSize = 0.35f;
        dust.life = 0.7f;
        dust.gravity = -0.3f;
        dust.drag = 3.0f;
        dust.fadeOut = 0.6f;
        w.particles->ring(dust, 14, 0.5f, 1.6f, static_cast<std::uint32_t>(id));
    }
    return id;
}

void Workshop::gather(const World& world, engine::Vec3 center, float radius, const ItemDb& items,
                      std::vector<Interactable>& out) const {
    std::vector<PropInstance> found;
    world.propsNear(center, radius + 0.8f, stationKinds(), found);
    for (const PropInstance& prop : found) {
        const std::optional<Station> station = stationOfProp(prop.kind);
        if (!station) continue;
        // Measured to the station's near edge, so big ones can be used from around them.
        engine::Vec3 at = prop.position;
        const engine::Vec3 to = center - prop.position;
        const float d = std::hypot(to.x, to.z);
        if (d > 0.6f) at += engine::Vec3{to.x, 0.0f, to.z} * (0.5f / d);
        Interactable it;
        it.id = prop.id;
        it.position = at;
        it.promptHeight = prop.kind == PropKind::Campfire ? 0.9f : (prop.kind == PropKind::Furnace ? 1.4f : 1.1f);
        it.verb = "Use";
        it.name = std::string(stationName(*station));
        it.icon = itemFor(*station, items);
        if (world.isPlaced(prop.id)) it.hold = "Pick up";
        out.push_back(std::move(it));
    }
}

bool Workshop::pickUp(std::uint64_t id, WorkshopWorld& w) {
    if (!w.world || !w.world->isPlaced(id)) return false;
    const auto found = w.world->placedProps().find(id);
    const std::optional<Station> station = stationOfProp(found->second.kind);
    const std::string item = station && w.items ? itemFor(*station, *w.items) : std::string();
    if (!w.world->takePlacedProp(id)) return false;
    if (!item.empty() && w.give) w.give(item, 1);
    return true;
}

void Workshop::craft(const CraftingPanel::Request& request, const PropInstance& at, WorkshopWorld& w) {
    if (!request.recipe || !w.inventory || !w.items || !w.skills || !w.playerSkills) return;
    const RecipeDef& recipe = *request.recipe;
    const int level = w.playerSkills->level(*w.skills, recipe.skill);
    const CraftCheck check = checkCraft(recipe, *w.inventory, level);
    if (check.block == CraftBlock::Skill) {
        if (w.toast) w.toast(craftNeedsText(recipe, *w.skills), Pal::Rose);
        return;
    }
    if (check.block == CraftBlock::Missing) {
        for (const ItemStack& in : recipe.inputs) {
            if (w.inventory->count(in.item) < in.count) {
                if (w.toast) w.toast("Missing " + std::string(w.items->name(in.item)), Pal::Rose);
                break;
            }
        }
        return;
    }
    const CraftResult result = rpg::craft(recipe, request.times, *w.inventory, *w.items, level);
    if (result.times <= 0) return;
    if (w.made) w.made(result.made, result.leftover);
    if (w.addXp && !recipe.skill.empty()) w.addXp(recipe.skill, result.xp);
    if (w.particles) effects_.craftBurst(recipe.station, at, result.times, *w.particles);
    engine::logInfo("crafted %d x %s (%s)", result.made.count, result.made.item.c_str(),
                    std::string(stationId(recipe.station)).c_str());
}

void Workshop::tick(float dt, engine::Vec3 player, float night, const World& world, engine::ParticleSystem& particles) {
    if (refreshIn_-- <= 0) {
        refreshIn_ = kRefreshTicks;
        scratch_.clear();
        world.propsNear(player, kFireSearch, PropKind::Campfire, scratch_);
        fires_.clear();
        for (const PropInstance& p : scratch_) fires_.push_back(fireCenter(p));
        std::sort(fires_.begin(), fires_.end(), [&](engine::Vec3 a, engine::Vec3 b) {
            return engine::length(a - player) < engine::length(b - player);
        });
    }
    effects_.tick(dt, fires_, player, night, particles);
}

}  // namespace rpg
