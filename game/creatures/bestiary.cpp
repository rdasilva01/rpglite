#include "game/creatures/bestiary.h"

#include <algorithm>
#include <cmath>

#include "engine/gfx/mesh_data.h"
#include "engine/math/scalar.h"
#include "game/palette.h"
#include "game/ui/hud.h"

namespace rpg {
namespace {

using engine::Mat4;
using engine::Vec3;

constexpr float kRowDepth = 3.9f;    // meters between rows
constexpr float kTitleRoom = 3.2f;   // meters left of the rows for their titles
constexpr std::size_t kPerRow = 8;
constexpr float kPitch = 0.45f;      // camera looks down this much (radians)
constexpr float kFacing = engine::kPi + 0.75f;  // toward the camera, turned to show the side

struct Pick {
    int species = 0;
    int look = 0;
    std::string label;
    std::string sublabel;
};

}  // namespace

void Bestiary::build(const CreatureDb& db, const MaterialLookup& layerOf) {
    entries_.clear();
    rows_.clear();
    models_.clear();

    std::vector<Pick> animals, monsters, colors;
    for (std::size_t i = 0; i < db.size(); ++i) {
        const CreatureDef& def = db.species()[i];
        (def.kind == CreatureKind::Monster ? monsters : animals).push_back({static_cast<int>(i), 0, def.name, {}});
        for (std::size_t l = 1; l < def.looks.size(); ++l) {
            colors.push_back({static_cast<int>(i), static_cast<int>(l), def.name, def.looks[l].name});
        }
    }
    std::vector<std::pair<std::string, std::vector<Pick>>> rows;
    const auto addRows = [&](const std::string& title, const std::vector<Pick>& picks) {
        const std::size_t count = (picks.size() + kPerRow - 1) / kPerRow;
        for (std::size_t r = 0; r < count; ++r) {
            const std::size_t first = picks.size() * r / count, last = picks.size() * (r + 1) / count;
            rows.emplace_back(r == 0 ? title : std::string(),
                              std::vector<Pick>(picks.begin() + static_cast<std::ptrdiff_t>(first),
                                                picks.begin() + static_cast<std::ptrdiff_t>(last)));
        }
    };
    addRows("Animals", animals);
    addRows("Monsters", monsters);
    addRows("Colors", colors);

    // The first row stands at the back, so the page reads top to bottom.
    float span = 0.0f;
    for (std::size_t r = 0; r < rows.size(); ++r) {
        const std::vector<Pick>& picks = rows[r].second;
        const float z = -kRowDepth * static_cast<float>(rows.size() - 1 - r);
        std::vector<float> widths;
        float total = 0.0f;
        for (const Pick& p : picks) {
            const CreatureModel& m =
                models_.get(db, p.species, p.look, allFeatures(db.species()[static_cast<std::size_t>(p.species)]), layerOf);
            const float w = std::max(2.0f, 0.8f * m.shape.length + 0.9f);
            widths.push_back(w);
            total += w;
        }
        float x = -0.5f * total;
        rows_.push_back({rows[r].first, z, x, x + total});
        span = std::max(span, total);
        for (std::size_t i = 0; i < picks.size(); ++i) {
            const Pick& p = picks[i];
            Entry e;
            e.model = models_.find(CreatureModels::key(p.species, p.look, allFeatures(db.species()[static_cast<std::size_t>(p.species)])));
            e.label = p.label;
            e.sublabel = p.sublabel;
            e.position = {x + 0.5f * widths[i], 0.0f, z};
            e.timeOffset = 7.3f * static_cast<float>(entries_.size());
            entries_.push_back(std::move(e));
            x += widths[i];
        }
    }
    width_ = span + kTitleRoom + 1.0f;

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
        m.addBox({0.5f * (row.left + row.right), 0.01f, row.z}, {0.5f * (row.right - row.left) + 0.4f, 0.012f, 0.75f},
                 surface("paving", Pal::StoneLight, 2.0f));
    }
    ground_.upload(m);
}

void Bestiary::tick(float dt, bool toggleTurn) {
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

Vec3 Bestiary::eye() const {
    const float midZ = rows_.empty() ? 0.0f : 0.5f * rows_.front().z + 0.9f;
    return Vec3{-0.3f * kTitleRoom, 0.6f, midZ} + Vec3{0.0f, std::sin(kPitch), std::cos(kPitch)} * 30.0f;
}

Mat4 Bestiary::viewProj(float aspect) const {
    const float midZ = rows_.empty() ? 0.0f : 0.5f * rows_.front().z + 0.9f;
    const Vec3 target{-0.3f * kTitleRoom, 0.6f, midZ};
    const float depth = kRowDepth * static_cast<float>(std::max<std::size_t>(rows_.size(), 1) - 1);
    const float tall = depth * std::sin(kPitch) + 1.6f * std::cos(kPitch) + 0.9f;
    const float halfW = std::max(width_ * 0.5f, 0.5f * tall * aspect);
    const float halfH = halfW / aspect;
    const Mat4 view = engine::lookAt(eye(), target, {0.0f, 1.0f, 0.0f});
    return engine::orthographic(-halfW, halfW, -halfH, halfH, 0.1f, 200.0f) * view;
}

void Bestiary::collect(float alpha, std::vector<CharacterInstance>& out) {
    const float time = engine::lerp(prevTime_, time_, alpha);
    const float turn = engine::lerp(prevTurn_, turn_, alpha);
    for (const Entry& e : entries_) {
        if (!e.model || e.model->model.empty()) continue;
        CreatureMotion motion;
        motion.time = time + e.timeOffset;
        // Now and then they graze, or look up and around.
        const float t = motion.time;
        const float settle = engine::clamp((time - 4.0f) / 2.0f, 0.0f, 1.0f);  // all heads up at first
        motion.graze = engine::clamp(2.5f * std::sin(t * 0.21f) - 1.2f, 0.0f, 1.0f) * settle;
        motion.lookYaw = 0.6f * std::sin(t * 0.37f) * (1.0f - motion.graze);
        motion.alert = engine::clamp(2.0f * std::sin(t * 0.13f + 1.0f) - 1.4f, 0.0f, 1.0f);
        const CreatureShape& shape = e.model->shape;
        animateCreature(shape, e.model->model.rig(), motion, pose_);
        CharacterInstance c;
        c.model = &e.model->model;
        c.world = creatureWorld(e.position, kFacing + turn, 1.0f);
        poseMatrices(e.model->model.rig(), pose_, transforms_, c.skin);
        const float r = std::max(shape.radius, 0.3f * shape.length) * 1.1f;
        c.shadow = engine::translation(e.position + Vec3{0.0f, 0.03f, 0.0f}) * engine::scaling({r, 1.0f, r});
        out.push_back(c);
    }
}

void Bestiary::drawLabels(engine::UiBatch& batch, const ui::Canvas& canvas, const Mat4& viewProj) const {
    const int s = canvas.scale;
    const float u = canvas.px(1.0f);
    for (const Entry& e : entries_) {
        const std::optional<engine::Vec2> at =
            projectToScreen(viewProj, e.position + Vec3{0.0f, 0.0f, 0.75f}, canvas.pixelWidth, canvas.pixelHeight);
        if (!at) continue;
        const float w = batch.textWidth(e.label, s);
        batch.textOutlined(std::round((at->x - 0.5f * w) / u) * u, std::round(at->y / u) * u, e.label, s,
                           ui::rgba(Pal::Cream), ui::rgba(Pal::Black));
        if (!e.sublabel.empty()) {
            const float sw = batch.textWidth(e.sublabel, s);
            batch.textOutlined(std::round((at->x - 0.5f * sw) / u) * u, std::round(at->y / u) * u + u * 10.0f, e.sublabel,
                               s, ui::rgba(Pal::Butter), ui::rgba(Pal::Black));
        }
    }
    for (const Row& row : rows_) {
        if (row.title.empty()) continue;
        const std::optional<engine::Vec2> at =
            projectToScreen(viewProj, {row.left - 0.6f, 0.6f, row.z}, canvas.pixelWidth, canvas.pixelHeight);
        if (!at) continue;
        const float w = batch.textWidth(row.title, s);
        batch.textOutlined(std::round(std::max(at->x - w, u * 6.0f) / u) * u, std::round(at->y / u) * u, row.title, s,
                           ui::rgba(Pal::Butter), ui::rgba(Pal::Black));
    }
}

}  // namespace rpg
