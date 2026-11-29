#include "game/character/lineup.h"

#include <algorithm>
#include <cmath>

#include "engine/gfx/mesh_data.h"
#include "engine/math/hash.h"
#include "engine/math/scalar.h"
#include "game/character/appearance.h"
#include "game/palette.h"
#include "game/ui/hud.h"

namespace rpg {
namespace {

using engine::Mat4;
using engine::Vec3;

constexpr float kSpacing = 1.75f;     // meters between neighbors
constexpr float kRowDepth = 4.4f;     // meters between rows
constexpr float kTitleRoom = 3.0f;    // meters left of the rows for their titles
constexpr std::size_t kPerRow = 7;
constexpr float kPitch = 0.42f;       // camera looks down this much (radians)
constexpr float kFacing = engine::kPi + 0.35f;  // toward the camera, turned a little

using Looks = std::vector<std::pair<std::string, Appearance>>;

}  // namespace

void CharacterLineup::build(const CharacterDb& db, const MaterialLookup& layerOf,
                            const std::function<void(Appearance&)>& dress) {
    entries_.clear();
    rows_.clear();

    // What to show, row by row (long lists split into balanced rows of up to kPerRow).
    std::vector<std::pair<std::string, Looks>> rows;
    const auto addRows = [&](const std::string& title, const Looks& looks) {
        const std::size_t count = (looks.size() + kPerRow - 1) / kPerRow;
        for (std::size_t r = 0; r < count; ++r) {
            const std::size_t first = looks.size() * r / count, last = looks.size() * (r + 1) / count;
            rows.emplace_back(r == 0 ? title : std::string(), Looks(looks.begin() + static_cast<std::ptrdiff_t>(first),
                                                                    looks.begin() + static_cast<std::ptrdiff_t>(last)));
        }
    };
    const std::vector<const OutfitDef*> classes = db.classes();
    const std::string firstClass = classes.empty() ? std::string("adventurer") : classes.front()->id;
    Looks races, outfits, roles;
    for (const RaceDef& race : db.races()) races.emplace_back(race.name, defaultAppearance(db, race.id, firstClass));
    for (const OutfitDef* c : classes) outfits.emplace_back(c->name, defaultAppearance(db, "human", c->id));
    std::uint32_t seed = 11;
    for (const OutfitDef* r : db.roles()) roles.emplace_back(r->name, randomAppearance(db, engine::hash32(seed++ * 977u), r->id));
    addRows("Races", races);
    addRows("Classes", outfits);
    addRows("Villagers", roles);

    // The first row stands at the back, so the page reads top to bottom.
    float span = 0.0f;
    for (std::size_t r = 0; r < rows.size(); ++r) {
        const Looks& looks = rows[r].second;
        const float z = -kRowDepth * static_cast<float>(rows.size() - 1 - r);
        const float half = 0.5f * kSpacing * static_cast<float>(looks.size() - 1);
        span = std::max(span, 2.0f * half);
        rows_.push_back({rows[r].first, z, -half});
        for (std::size_t i = 0; i < looks.size(); ++i) {
            Entry e;
            e.model = std::make_unique<CharacterModel>();
            Appearance look = looks[i].second;
            if (dress) dress(look);  // equipment worn by everyone
            e.model->upload(buildCharacter(db, look, layerOf));
            e.label = looks[i].first;
            e.position = {-half + kSpacing * static_cast<float>(i), 0.0f, z};
            e.timeOffset = 7.3f * static_cast<float>(entries_.size());
            e.faceSeed = engine::hashCombine(0x11e0u, static_cast<std::uint32_t>(entries_.size()));
            entries_.push_back(std::move(e));
        }
    }
    width_ = span + kSpacing + kTitleRoom;

    // A lawn, with a paved strip under each row.
    const auto surface = [&](const char* name, Pal fallback, float tile) {
        const int layer = layerOf ? layerOf(name) : -1;
        return layer >= 0 ? engine::texturedSurface(layer, tile) : engine::flatSurface(engine::toRgba8(color(fallback)));
    };
    engine::MeshData m;
    const float w = width_ + 20.0f;
    const float zFront = 30.0f, zBack = -kRowDepth * static_cast<float>(rows_.size()) - 30.0f;
    m.addQuad({-w, 0.0f, zFront}, {w, 0.0f, zFront}, {w, 0.0f, zBack}, {-w, 0.0f, zBack}, surface("grass", Pal::Grass, 2.0f));
    for (const Row& row : rows_) {
        m.addBox({0.0f, 0.01f, row.z}, {-row.left + 0.8f, 0.012f, 0.7f}, surface("paving", Pal::StoneLight, 2.0f));
    }
    ground_.upload(m);
}

void CharacterLineup::tick(float dt, bool toggleTurn) {
    if (toggleTurn) turning_ = !turning_;
    prevTime_ = time_;
    prevTurn_ = turn_;
    time_ += dt;
    if (turning_) turn_ += 0.6f * dt;
    if (turn_ > engine::kTwoPi) {
        turn_ -= engine::kTwoPi;
        prevTurn_ -= engine::kTwoPi;
    }
}

Vec3 CharacterLineup::eye() const {
    const float midZ = rows_.empty() ? 0.0f : 0.5f * rows_.front().z;
    return Vec3{-0.5f * kTitleRoom, 0.9f, midZ} + Vec3{0.0f, std::sin(kPitch), std::cos(kPitch)} * 30.0f;
}

Mat4 CharacterLineup::viewProj(float aspect) const {
    const float midZ = rows_.empty() ? 0.0f : 0.5f * rows_.front().z;
    const Vec3 target{-0.5f * kTitleRoom, 0.9f, midZ};
    // Fit the widest row across, and every row (plus labels) top to bottom.
    const float depth = kRowDepth * static_cast<float>(std::max<std::size_t>(rows_.size(), 1) - 1);
    const float tall = depth * std::sin(kPitch) + 2.2f * std::cos(kPitch) + 1.4f;
    const float halfW = std::max(width_ * 0.5f, 0.5f * tall * aspect);
    const float halfH = halfW / aspect;
    const Mat4 view = engine::lookAt(eye(), target, {0.0f, 1.0f, 0.0f});
    return engine::orthographic(-halfW, halfW, -halfH, halfH, 0.1f, 200.0f) * view;
}

void CharacterLineup::collect(float alpha, std::vector<CharacterInstance>& out) {
    const float time = engine::lerp(prevTime_, time_, alpha);
    const float turn = engine::lerp(prevTurn_, turn_, alpha);
    for (const Entry& e : entries_) {
        if (!e.model || e.model->empty()) continue;
        CharacterMotion motion;
        motion.time = time + e.timeOffset;
        motion.faceSeed = e.faceSeed;
        const CharacterShape& shape = e.model->shape();
        animateCharacter(shape, e.model->rig(), motion, pose_);
        CharacterInstance c;
        c.model = e.model.get();
        c.world = characterWorld(e.position, kFacing + turn);
        poseMatrices(e.model->rig(), pose_, transforms_, c.skin);
        c.shadow = engine::translation(e.position + Vec3{0.0f, 0.03f, 0.0f}) *
                   engine::scaling({shape.radius * 1.15f, 1.0f, shape.radius * 1.15f});
        out.push_back(c);
    }
}

void CharacterLineup::drawLabels(engine::UiBatch& batch, const ui::Canvas& canvas, const Mat4& viewProj) const {
    const int s = canvas.scale;
    const float u = canvas.px(1.0f);
    // Names under the feet, outlined so they read on grass and paving.
    for (const Entry& e : entries_) {
        const std::optional<engine::Vec2> at =
            projectToScreen(viewProj, e.position + Vec3{0.0f, 0.0f, 0.55f}, canvas.pixelWidth, canvas.pixelHeight);
        if (!at) continue;
        const float w = batch.textWidth(e.label, s);
        batch.textOutlined(std::round((at->x - 0.5f * w) / u) * u, std::round(at->y / u) * u, e.label, s,
                           ui::rgba(Pal::Cream), ui::rgba(Pal::Black));
    }
    // Row titles to the left of each row, right-aligned.
    for (const Row& row : rows_) {
        if (row.title.empty()) continue;
        const std::optional<engine::Vec2> at =
            projectToScreen(viewProj, {row.left - 0.75f, 0.8f, row.z}, canvas.pixelWidth, canvas.pixelHeight);
        if (!at) continue;
        const float w = batch.textWidth(row.title, s);
        batch.textOutlined(std::round(std::max(at->x - w, u * 6.0f) / u) * u, std::round(at->y / u) * u, row.title, s,
                           ui::rgba(Pal::Butter), ui::rgba(Pal::Black));
    }
}

}  // namespace rpg
