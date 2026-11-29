#include "game/guide/character_editor.h"

#include <algorithm>
#include <cmath>
#include <span>

#include "engine/gfx/gl.h"
#include "engine/math/hash.h"
#include "engine/math/scalar.h"
#include "game/character/character_anim.h"
#include "game/character/character_builder.h"

namespace rpg {
namespace {

using engine::Key;
using engine::Mat4;
using engine::UiRect;
using engine::Vec3;
using ui::rgba;

constexpr int kMaxWidth = 384;  // UI pixels
constexpr int kMaxHeight = 236;
constexpr int kRowHeight = 17;
constexpr int kLabelWidth = 60;
constexpr int kArrow = 11;
constexpr int kValueWidth = 96;
constexpr int kColumn = kLabelWidth + kArrow + kValueWidth + kArrow;
constexpr int kButtonHeight = 16;
constexpr int kStageGap = 8;
constexpr float kFovY = engine::radians(30.0f);
constexpr float kPitch = 0.06f;           // the stage camera looks down this much
constexpr float kTurnSpeed = 0.45f;       // radians a second while nobody drags it
constexpr float kResumeAfter = 1.2f;      // seconds after a drag before it turns again
constexpr std::uint32_t kFaceSeed = 0x9e3779b9u;

void drawButton(engine::UiBatch& batch, const ui::Canvas& canvas, UiRect r, Pal fill, bool hover) {
    batch.panel(r, rgba(hover ? Pal::PeachLight : fill), rgba(Pal::Black), canvas.px(1.0f));
}

void centerText(engine::UiBatch& batch, UiRect r, const std::string& text, int scale, Pal color, float u) {
    const float w = batch.textWidth(text, scale);
    const float x = std::round((r.x + 0.5f * (r.w - w)) / u) * u;
    const float y = std::round((r.y + 0.5f * (r.h - u * 7.0f)) / u) * u - u;
    batch.text(x, y, text, scale, rgba(color));
}

}  // namespace

void CharacterEditor::open(const CharacterDb& db, const Appearance& current) {
    (void)db;
    open_ = true;
    original_ = current;
    look_ = current;
    dirty_ = true;
    row_ = 0;
    dragging_ = false;
    time_ = prevTime_ = 0.0f;
    turn_ = prevTurn_ = 0.0f;
    idle_ = kResumeAfter;
}

void CharacterEditor::close() {
    open_ = false;
    dragging_ = false;
    model_.reset();  // the GPU mesh goes; the next open builds it again
}

void CharacterEditor::setLook(const CharacterDb& db, Appearance look) {
    look_ = std::move(look);
    dirty_ = true;
    row_ = std::clamp(row_, 0, static_cast<int>(lookRows(db, look_).size()) - 1);
}

void CharacterEditor::step(const CharacterDb& db, int row, int amount) {
    const std::vector<LookRow> rows = lookRows(db, look_);
    if (row < 0 || row >= static_cast<int>(rows.size())) return;
    row_ = row;
    setLook(db, stepLook(db, look_, rows[static_cast<std::size_t>(row)], amount));
}

// --- layout --------------------------------------------------------------------------------------

CharacterEditor::Layout CharacterEditor::layout(const ui::Canvas& canvas, int rows) {
    Layout l;
    const int w = std::min(canvas.width() - 2 * ui::kMargin, kMaxWidth);
    const int h = std::min(canvas.height() - 2 * ui::kMargin, kMaxHeight);
    const int px = (canvas.width() - w) / 2;
    const int py = (canvas.height() - h) / 2;
    l.panel = canvas.rect(px, py, w, h);
    const int top = py + ui::kPad + ui::kTitle + 3;
    const int x0 = px + ui::kPad;
    for (int i = 0; i < rows; ++i) {
        const int y = top + i * kRowHeight;
        RowView r;
        r.rect = canvas.rect(x0, y, kColumn, kRowHeight - 2);
        r.left = canvas.rect(x0 + kLabelWidth, y + 2, kArrow, kArrow);
        r.value = canvas.rect(x0 + kLabelWidth + kArrow + 2, y, kValueWidth - 4, kRowHeight - 2);
        r.right = canvas.rect(x0 + kLabelWidth + kArrow + kValueWidth, y + 2, kArrow, kArrow);
        l.rows.push_back(r);
    }
    const int buttonsY = py + h - ui::kPad - kButtonHeight;
    const int buttonW = (kColumn - 8) / 3;
    l.random = canvas.rect(x0, buttonsY, buttonW, kButtonHeight);
    l.cancel = canvas.rect(x0 + buttonW + 4, buttonsY, buttonW, kButtonHeight);
    l.apply = canvas.rect(x0 + 2 * (buttonW + 4), buttonsY, kColumn - 2 * (buttonW + 4), kButtonHeight);
    const int helpY = top + rows * kRowHeight + 4;
    l.help = canvas.rect(x0, helpY, kColumn, std::max(0, buttonsY - 4 - helpY));
    const int sx = x0 + kColumn + kStageGap;
    l.stage = canvas.rect(sx, top - 2, px + w - ui::kPad - sx, py + h - ui::kPad - (top - 2));
    return l;
}

// --- input ---------------------------------------------------------------------------------------

CharacterEditor::Action CharacterEditor::handleInput(const engine::Input& input, const Context& ctx) {
    if (!open_) return Action::None;
    if (input.pressed(Key::Escape) || input.pressed(Key::L)) return Action::Cancel;
    if (input.pressed(Key::Return)) return Action::Apply;
    const CharacterDb& db = ctx.db;
    const int rows = static_cast<int>(lookRows(db, look_).size());
    const Layout l = layout(ctx.canvas, rows);
    if (input.pressed(Key::Up) || input.pressed(Key::W)) row_ = (row_ + rows - 1) % rows;
    if (input.pressed(Key::Down) || input.pressed(Key::S)) row_ = (row_ + 1) % rows;
    if (input.pressed(Key::Left) || input.pressed(Key::A)) step(db, row_, -1);
    if (input.pressed(Key::Right) || input.pressed(Key::D)) step(db, row_, 1);

    const engine::Vec2 m = ctx.mouse;
    if (input.mousePressed(engine::MouseButton::Left)) {
        for (int i = 0; i < static_cast<int>(l.rows.size()); ++i) {
            const RowView& r = l.rows[static_cast<std::size_t>(i)];
            if (r.left.contains(m.x, m.y)) {
                step(db, i, -1);
            } else if (r.right.contains(m.x, m.y) || r.value.contains(m.x, m.y)) {
                step(db, i, 1);
            } else if (r.rect.contains(m.x, m.y)) {
                row_ = i;
            }
        }
        if (l.apply.contains(m.x, m.y)) return Action::Apply;
        if (l.cancel.contains(m.x, m.y)) return Action::Cancel;
        if (l.random.contains(m.x, m.y)) setLook(db, randomLook(db, look_, engine::hashCombine(0x10c4u, ++randoms_)));
        if (l.stage.contains(m.x, m.y)) {
            dragging_ = true;
            dragX_ = m.x;
        }
    }
    if (dragging_) {
        if (input.mouseDown(engine::MouseButton::Left)) {
            turn_ += (m.x - dragX_) / std::max(l.stage.w, 1.0f) * engine::kTwoPi * 0.75f;
            dragX_ = m.x;
            idle_ = 0.0f;
        } else {
            dragging_ = false;
        }
    }
    return Action::None;
}

void CharacterEditor::tick(float dt) {
    if (!open_) return;
    prevTime_ = time_;
    prevTurn_ = turn_;
    time_ += dt;
    idle_ += dt;
    if (!dragging_ && idle_ > kResumeAfter) turn_ += kTurnSpeed * dt;
    if (turn_ > engine::kTwoPi || turn_ < -engine::kTwoPi) {  // wrap both so the blend stays continuous
        const float wrap = turn_ > 0.0f ? engine::kTwoPi : -engine::kTwoPi;
        turn_ -= wrap;
        prevTurn_ -= wrap;
    }
}

// --- drawing -------------------------------------------------------------------------------------

CharacterEditor::StageCamera CharacterEditor::camera(const Layout& layout, const ui::Canvas& canvas) const {
    const float u = canvas.px(1.0f);
    const UiRect inner = layout.stage.inset(u);
    const float aspect = inner.h > 0.0f ? inner.w / inner.h : 1.0f;
    float top = 1.45f, extent = 0.45f;
    if (model_ && model_->rigged()) {
        const CharacterShape& shape = model_->shape();
        top = std::max(shape.height, shape.boundsMax.y);
        extent = std::max({std::abs(shape.boundsMin.x), std::abs(shape.boundsMax.x), std::abs(shape.boundsMin.z),
                           std::abs(shape.boundsMax.z), shape.radius});
    }
    const float tanHalf = std::tan(0.5f * kFovY);
    // The whole figure in view whichever way it turns, a little room above and more below
    // (its name goes there).
    const float distance = std::max(top * 0.62f / tanHalf, extent * 1.15f / (tanHalf * aspect)) + extent * 0.5f;
    const Vec3 target{0.0f, top * 0.47f, 0.0f};
    StageCamera c;
    c.eye = target + Vec3{0.0f, std::sin(kPitch), std::cos(kPitch)} * distance;
    c.viewProj = engine::perspective(kFovY, aspect, 0.1f, distance + 10.0f) * engine::lookAt(c.eye, target, {0.0f, 1.0f, 0.0f});
    c.horizon = 0.5f - 0.5f * std::tan(kPitch) / tanHalf;
    // One UI pixel of ink at the figure's distance, like the world's outline.
    c.outline = canvas.px(1.0f) * 2.0f * distance * tanHalf / std::max(inner.h, 1.0f);
    return c;
}

void CharacterEditor::drawPanel(engine::UiBatch& batch, const Context& ctx) const {
    if (!open_) return;
    const CharacterDb& db = ctx.db;
    const int s = ctx.canvas.scale;
    const float u = ctx.canvas.px(1.0f);
    const std::vector<LookRow> rows = lookRows(db, look_);
    const Layout l = layout(ctx.canvas, static_cast<int>(rows.size()));
    const engine::Vec2 m = ctx.mouse;

    // Pass 1: the window, rows, arrows, swatches, buttons, the stage's backdrop.
    ui::drawPanel(batch, ctx.canvas, l.panel);
    batch.rect({l.panel.x + u * ui::kPad, l.panel.y + u * (ui::kPad + ui::kTitle - 1), l.rows.empty() ? 0.0f : l.rows[0].rect.w, u},
               rgba(Pal::Sand));
    for (std::size_t i = 0; i < l.rows.size(); ++i) {
        const RowView& r = l.rows[i];
        if (static_cast<int>(i) == row_) {
            batch.rect(r.rect, rgba(Pal::Butter));
        } else if (r.rect.contains(m.x, m.y)) {
            batch.rect(r.rect, rgba(Pal::PeachLight));
        }
        drawButton(batch, ctx.canvas, r.left, Pal::Sand, r.left.contains(m.x, m.y));
        drawButton(batch, ctx.canvas, r.right, Pal::Sand, r.right.contains(m.x, m.y));
        const LookRow& row = rows[i];
        const UiRect swatch{r.value.x + u * 2, r.value.y + u * 4, u * 7, u * 7};
        if (row.field == LookField::Skin || row.field == LookField::Eyes) {
            batch.panel(swatch, rgba(row.field == LookField::Skin ? look_.skin : look_.eyes), rgba(Pal::Black), u);
        }
    }
    drawButton(batch, ctx.canvas, l.random, Pal::LavenderLight, l.random.contains(m.x, m.y));
    drawButton(batch, ctx.canvas, l.cancel, Pal::PinkLight, l.cancel.contains(m.x, m.y));
    drawButton(batch, ctx.canvas, l.apply, Pal::Mint, l.apply.contains(m.x, m.y));
    // The stage: sky above the horizon, a lawn below, inked all round.
    const StageCamera cam = camera(l, ctx.canvas);
    const UiRect inner = l.stage.inset(u);
    const float horizon = std::round(inner.h * cam.horizon / u) * u;
    batch.rect(l.stage, rgba(Pal::Black));
    batch.rect({inner.x, inner.y, inner.w, horizon}, rgba(Pal::SkyLight));
    batch.rect({inner.x, inner.y + horizon, inner.w, inner.h - horizon}, rgba(Pal::MintLight));
    batch.rect({inner.x, inner.y + horizon, inner.w, u}, rgba(Pal::Mint));
    batch.rect({inner.x, inner.y + horizon + u * 3, inner.w, u}, rgba(Pal::Mint, 0.5f));

    // Pass 2: hair color swatches (the material's own texture).
    for (std::size_t i = 0; i < l.rows.size(); ++i) {
        if (rows[i].field != LookField::HairColor || !ctx.materials || !ctx.layerOf) continue;
        const UiRect swatch{l.rows[i].value.x + u * 2, l.rows[i].value.y + u * 4, u * 7, u * 7};
        const int layer = ctx.layerOf(look_.hairColor);
        batch.rect(swatch, rgba(Pal::Black));
        if (layer >= 0) batch.image(ctx.materials, layer, swatch.inset(u), {255, 255, 255, 255}, {0.0f, 0.0f, 0.25f, 0.25f});
    }

    // Pass 3: text.
    batch.text(l.panel.x + u * (ui::kPad + 1), l.panel.y + u * (ui::kPad - 1), "Character", s, rgba(Pal::Black));
    for (std::size_t i = 0; i < l.rows.size(); ++i) {
        const RowView& r = l.rows[i];
        const LookRow& row = rows[i];
        batch.text(r.rect.x + u * 2, r.rect.y + u * 3, row.label, s, rgba(Pal::Umber));
        centerText(batch, r.left, "<", s, Pal::Black, u);
        centerText(batch, r.right, ">", s, Pal::Black, u);
        const bool swatch = row.field == LookField::Skin || row.field == LookField::Eyes || row.field == LookField::HairColor;
        UiRect value = r.value;
        if (swatch) {
            value.x += u * 10;
            value.w -= u * 10;
        }
        const std::vector<std::string> choices = lookChoices(db, look_, row);
        const bool fixed = choices.size() < 2 && lookChoice(db, look_, row) >= 0;
        centerText(batch, value, lookValueName(db, look_, row), s, fixed ? Pal::Slate : Pal::Black, u);
    }
    centerText(batch, l.random, "Random", s, Pal::Black, u);
    centerText(batch, l.cancel, "Cancel", s, Pal::Black, u);
    centerText(batch, l.apply, "Apply", s, Pal::Black, u);
    float y = l.help.y;
    for (const char* line : {"Arrows or clicks change it.", "Drag the figure to turn it.", "Enter: apply   Esc: cancel"}) {
        if (y + u * 8 > l.help.bottom()) break;
        batch.text(l.help.x + u * 2, y, line, s, rgba(Pal::Slate));
        y += u * 10;
    }
}

void CharacterEditor::drawPreview(CharacterRenderer& renderer, const Context& ctx, const LightingSettings& lighting,
                                  float alpha) {
    if (!open_) return;
    if (!model_) model_ = std::make_unique<CharacterModel>();
    if (dirty_) {
        model_->upload(buildCharacter(ctx.db, look_, ctx.layerOf));
        dirty_ = false;
    }
    if (model_->empty()) return;
    const float u = ctx.canvas.px(1.0f);
    const Layout l = layout(ctx.canvas, static_cast<int>(lookRows(ctx.db, look_).size()));
    const StageCamera cam = camera(l, ctx.canvas);
    const UiRect inner = l.stage.inset(u);
    gl::Viewport(static_cast<GLint>(std::lround(inner.x)),
                 static_cast<GLint>(std::lround(static_cast<float>(ctx.canvas.pixelHeight) - inner.bottom())),
                 static_cast<GLsizei>(std::lround(inner.w)), static_cast<GLsizei>(std::lround(inner.h)));
    gl::DepthMask(1);
    gl::Clear(gl::DEPTH_BUFFER_BIT);
    gl::Enable(gl::DEPTH_TEST);
    gl::Enable(gl::CULL_FACE);

    const CharacterShape& shape = model_->shape();
    CharacterMotion motion;
    motion.time = engine::lerp(prevTime_, time_, alpha);
    motion.faceSeed = kFaceSeed;
    motion.lookYaw = 0.25f * std::sin(motion.time * 0.6f);  // glances about
    motion.lookPitch = -0.05f;
    animateCharacter(shape, model_->rig(), motion, pose_);
    CharacterInstance c;
    c.model = model_.get();
    c.world = characterWorld({}, engine::kPi + engine::lerp(prevTurn_, turn_, alpha));
    poseMatrices(model_->rig(), pose_, transforms_, c.skin);
    c.shadow = engine::translation({0.0f, 0.01f, 0.0f}) * engine::scaling({shape.radius * 1.2f, 1.0f, shape.radius * 1.2f});
    CharacterRenderer::Frame frame;
    frame.viewProj = cam.viewProj;
    frame.eye = cam.eye;
    frame.lighting = &lighting;
    frame.textures = ctx.materials;
    frame.outlineWidth = cam.outline;
    frame.shadowOpacity = 0.2f;
    renderer.draw(std::span<const CharacterInstance>(&c, 1), frame);
    gl::Viewport(0, 0, ctx.canvas.pixelWidth, ctx.canvas.pixelHeight);
}

void CharacterEditor::drawOverlay(engine::UiBatch& batch, const Context& ctx) const {
    if (!open_) return;
    const int s = ctx.canvas.scale;
    const float u = ctx.canvas.px(1.0f);
    const Layout l = layout(ctx.canvas, static_cast<int>(lookRows(ctx.db, look_).size()));
    const UiRect inner = l.stage.inset(u);
    const RaceDef* race = ctx.db.race(look_.race);
    const OutfitDef* outfit = ctx.db.outfit(look_.outfit);
    const std::string name = (race ? race->name : look_.race) + " " + (outfit ? outfit->name : look_.outfit);
    const float w = batch.textWidth(name, s);
    batch.text(std::round((inner.x + 0.5f * (inner.w - w)) / u) * u, inner.bottom() - u * 12, name, s, rgba(Pal::Forest));
}

}  // namespace rpg
