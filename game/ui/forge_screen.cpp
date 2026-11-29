#include "game/ui/forge_screen.h"

#include <algorithm>
#include <cmath>
#include <cstdio>

#include "engine/math/hash.h"
#include "engine/math/scalar.h"
#include "engine/platform/input.h"
#include "engine/ui/font.h"
#include "game/items/items.h"

namespace rpg {
namespace {

using engine::UiRect;
using ui::rgba;

constexpr int kRightX = 254;  // the right column, UI px from the panel's left
constexpr int kRightW = ForgeScreen::kWidth - kRightX - ui::kPad;
constexpr float kFlashSeconds = 0.14f;

// The bar's glow by heat: white-hot to cold.
Pal heatColor(float heat) {
    if (heat >= 0.8f) return Pal::Butter;
    if (heat >= 0.6f) return Pal::Peach;
    if (heat >= 0.42f) return Pal::Rose;
    if (heat >= 0.25f) return Pal::Pink;
    return Pal::Stone;
}
Pal heatLight(Pal c) {
    switch (c) {
        case Pal::Butter: return Pal::Cream;
        case Pal::Peach: return Pal::Butter;
        case Pal::Rose: return Pal::Pink;
        case Pal::Pink: return Pal::PinkLight;
        default: return Pal::StoneLight;
    }
}
Pal heatShade(Pal c) {
    switch (c) {
        case Pal::Butter: return Pal::Yellow;
        case Pal::Peach: return Pal::Clay;
        case Pal::Rose: return Pal::Clay;
        case Pal::Pink: return Pal::Rose;
        default: return Pal::Slate;
    }
}
const char* heatName(float heat) {
    if (heat >= 0.8f) return "white-hot";
    if (heat >= 0.6f) return "orange";
    if (heat >= 0.42f) return "red";
    if (heat >= 0.25f) return "dull red";
    return "cold";
}

Pal rankColor(int rank) {
    return rank >= 4 ? Pal::Ochre : (rank == 3 ? Pal::Violet : Pal::Denim);
}

std::string percent(float v) {
    return std::to_string(static_cast<int>(std::lround(std::clamp(v, 0.0f, 1.0f) * 100.0f))) + "%";
}

std::string clock(float hour) {
    const int minutes = static_cast<int>(hour * 60.0f) % (24 * 60);
    char text[16];
    std::snprintf(text, sizeof(text), "%02d:%02d", minutes / 60, minutes % 60);
    return text;
}

// How far along each instruction step the log is: steps matched in order, greedily.
std::vector<int> stepProgress(const ForgeClass& cls, const std::vector<ForgeEvent>& log, float quenchHeat) {
    const std::vector<std::string> expanded = cls.expanded();
    std::size_t at = 0;
    for (const ForgeEvent& e : log) {
        if (e.kind == TechniqueKind::Rule) continue;
        if (e.kind == TechniqueKind::Quench && e.heat < quenchHeat) continue;
        if (at < expanded.size() && e.what == expanded[at]) ++at;
    }
    std::vector<int> done;
    std::size_t start = 0;
    for (const ForgeStep& s : cls.steps) {
        done.push_back(static_cast<int>(std::clamp<std::ptrdiff_t>(static_cast<std::ptrdiff_t>(at) - static_cast<std::ptrdiff_t>(start), 0, s.count)));
        start += static_cast<std::size_t>(s.count);
    }
    return done;
}

}  // namespace

ForgeScreen::Layout ForgeScreen::layout(const ui::Canvas& canvas, const Forging& forging) {
    Layout l;
    const int x0 = std::max(0, (canvas.width() - kWidth) / 2);
    // Near the top, so the toasts (what was made, XP, discoveries) show under it.
    const int y0 = std::clamp(canvas.height() - kHeight - 64, 2, 6);
    const int pad = ui::kPad;
    l.panel = canvas.rect(x0, y0, kWidth, kHeight);
    l.view = canvas.rect(x0 + pad, y0 + 19, kForgeColumns * kCell, kForgeRows * kCell);
    l.heat = canvas.rect(x0 + 40, y0 + 94, kForgeColumns * kCell - 34, 7);
    l.meter = canvas.rect(x0 + 40, y0 + 104, kForgeColumns * kCell - 34, 9);
    l.hint = canvas.rect(x0 + pad, y0 + 117, kForgeColumns * kCell, 11);
    l.describe = canvas.rect(x0 + pad, y0 + 189, kForgeColumns * kCell, 33);
    l.steps = canvas.rect(x0 + kRightX, y0 + 19, kRightW, 75);
    l.tricks = canvas.rect(x0 + kRightX, y0 + 96, kRightW, 112);
    l.reveal = canvas.rect(x0 + pad, y0 + 92, kForgeColumns * kCell, 134);
    const ForgeSession* s = forging.session();
    if (!s) return l;
    if (s->done()) {
        l.buttons.push_back({ForgeRequest::Kind::Close, {}, "Done",
                             canvas.rect(x0 + pad + kForgeColumns * kCell - kButtonW - 6, y0 + 92 + 134 - kButtonH - 6, kButtonW,
                                         kButtonH)});
        return l;
    }
    // The strikes the smith can use on this metal, four to a row; then Reheat, the actions
    // and Quench.
    int i = 0;
    for (const TechniqueDef& t : forging.db().techniques()) {
        if (t.kind != TechniqueKind::Strike || !s->available(t, forging.known())) continue;
        const int col = i % 4, row = i / 4;
        if (row >= 2) break;
        l.buttons.push_back({ForgeRequest::Kind::Select, t.id, t.name,
                             canvas.rect(x0 + pad + col * (kButtonW + 3), y0 + 130 + row * (kButtonH + 3), kButtonW, kButtonH)});
        ++i;
    }
    int col = 0;
    const auto action = [&](ForgeRequest::Kind kind, const std::string& id, const std::string& label) {
        if (col >= 4) return;
        l.buttons.push_back({kind, id, label, canvas.rect(x0 + pad + col * (kButtonW + 3), y0 + 168, kButtonW, kButtonH)});
        ++col;
    };
    action(ForgeRequest::Kind::Reheat, {}, "Reheat");
    for (const TechniqueDef& t : forging.db().techniques()) {
        if (t.kind == TechniqueKind::Action && s->available(t, forging.known())) action(ForgeRequest::Kind::Act, t.id, t.name);
    }
    for (const TechniqueDef& t : forging.db().techniques()) {
        if (t.kind == TechniqueKind::Quench) {
            col = std::max(col, 3);  // always in the corner
            action(ForgeRequest::Kind::Quench, t.id, t.name);
            break;
        }
    }
    return l;
}

float ForgeScreen::columnAt(const Layout& layout, const ui::Canvas& canvas, engine::Vec2 point) {
    if (!layout.view.contains(point.x, point.y)) return -1.0f;
    return (point.x - layout.view.x) / canvas.px(static_cast<float>(kCell));
}

void ForgeScreen::open() {
    open_ = true;
    blows_ = 0;
    flash_ = 99.0f;
    reveal_ = 0.0f;
    sparks_.clear();
}

void ForgeScreen::tick(float dt, const Forging& forging) {
    flash_ += dt;
    const ForgeSession* s = forging.session();
    reveal_ = s && s->done() ? reveal_ + dt : 0.0f;
    if (s && forging.blows() > blows_) {
        blows_ = forging.blows();
        const ForgeSession::Strike& blow = forging.lastBlow();
        if (blow.hit) {
            flash_ = 0.0f;
            flashX_ = forging.lastBlowX();
            cracked_ = blow.cracked;
            // Sparks fly up from where it landed (UI px within the view).
            const ForgeProfile& p = s->piece().shape;
            const int c = std::clamp(static_cast<int>(flashX_), 0, kForgeColumns - 1);
            const float top = (p.center[static_cast<std::size_t>(c)] - p.thick[static_cast<std::size_t>(c)] * 0.5f) * kCell;
            const int count = 10 + static_cast<int>(std::min(blow.amount, 2.0f) * 6.0f);
            for (int i = 0; i < count; ++i) {
                const std::uint32_t h = engine::hashCombine(++sparkSeed_, 0x5ba7u);
                const float angle = -engine::kPi * (0.1f + 0.8f * engine::unitFloat(h));
                const float speed = 50.0f + 110.0f * engine::unitFloat(engine::hash32(h));
                const Pal color = i % 3 == 0 ? Pal::Yellow : (i % 3 == 1 ? Pal::Butter : Pal::Cream);
                sparks_.push_back({flashX_ * kCell, top, std::cos(angle) * speed, std::sin(angle) * speed, 0.0f,
                                   0.25f + 0.35f * engine::unitFloat(engine::hash32(h + 7)), color});
            }
        }
    } else if (!s) {
        blows_ = 0;
    }
    for (Spark& sp : sparks_) {
        sp.age += dt;
        sp.vy += 420.0f * dt;
        sp.vx *= 1.0f - 1.5f * dt;
        sp.x += sp.vx * dt;
        sp.y += sp.vy * dt;
    }
    std::erase_if(sparks_, [](const Spark& sp) { return sp.age >= sp.life; });
}

ForgeRequest ForgeScreen::handleInput(const engine::Input& input, const Context& ctx) const {
    const ForgeSession* s = ctx.forging.session();
    if (!open_ || !s) return {};
    const Layout l = layout(ctx.canvas, ctx.forging);
    const bool left = input.mousePressed(engine::MouseButton::Left);
    if (s->done()) {
        for (const Button& b : l.buttons) {
            if (left && b.rect.contains(ctx.mouse.x, ctx.mouse.y)) return {b.kind, b.technique, 0.0f};
        }
        return {};
    }
    if (input.mousePressed(engine::MouseButton::Right) && s->aimed()) return {ForgeRequest::Kind::CancelAim, {}, 0.0f};
    if (input.pressed(engine::Key::Space) && s->aimed()) return {ForgeRequest::Kind::Strike, {}, 0.0f};
    if (!left) return {};
    for (const Button& b : l.buttons) {
        if (b.rect.contains(ctx.mouse.x, ctx.mouse.y)) return {b.kind, b.technique, 0.0f};
    }
    const float column = columnAt(l, ctx.canvas, ctx.mouse);
    if (column >= 0.0f && s->selected()) {
        if (s->aimed()) return {ForgeRequest::Kind::Strike, {}, 0.0f};
        return {ForgeRequest::Kind::Aim, {}, column};
    }
    return {};
}

void ForgeScreen::draw(engine::UiBatch& batch, const Context& ctx) const {
    const ForgeSession* s = ctx.forging.session();
    if (!open_ || !s) return;
    const ui::Canvas& canvas = ctx.canvas;
    const int sc = canvas.scale;
    const float u = canvas.px(1.0f);
    const Layout l = layout(canvas, ctx.forging);
    const ItemDb& db = ctx.items.db();
    const ForgeTuning& tune = ctx.forging.db().tuning();

    ui::drawPanel(batch, canvas, l.panel);
    batch.rect({l.panel.x + u * ui::kPad, l.panel.y + u * (ui::kPad + ui::kTitle - 3), l.panel.w - u * 2 * ui::kPad, u},
               rgba(Pal::Sand));
    batch.rect({l.steps.x - u * 4, l.view.y, u, l.panel.bottom() - u * ui::kPad - l.view.y}, rgba(Pal::Sand));
    const std::string title = "Forging: " + std::string(db.name(s->setup().item));
    batch.text(l.panel.x + u * (ui::kPad + 1), l.panel.y + u * (ui::kPad - 1), title, sc, rgba(Pal::Black));
    const ForgeMetal* metal = ctx.forging.db().metal(s->setup().metal);
    const std::string right = (metal ? metal->name : s->setup().metal) + "   " + clock(ctx.hour);
    batch.text(l.panel.right() - u * (ui::kPad + 1) - batch.textWidth(right, sc), l.panel.y + u * (ui::kPad - 1), right, sc,
               rgba(Pal::Umber));

    drawPiece(batch, ctx, l);

    if (s->done()) {
        drawRight(batch, ctx, l);
        drawReveal(batch, ctx, l);
        return;
    }

    // The heat bar: the colors it passes through, and where it stands.
    batch.text(l.panel.x + u * (ui::kPad + 1), l.heat.y - u, "Heat", sc, rgba(Pal::Black));
    const float bands[] = {0.0f, 0.25f, 0.42f, 0.6f, 0.8f, 1.0f};
    for (int b = 0; b < 5; ++b) {
        const float x0 = std::round(l.heat.w * bands[b] / u) * u, x1 = std::round(l.heat.w * bands[b + 1] / u) * u;
        batch.rect({l.heat.x + x0, l.heat.y, x1 - x0, l.heat.h}, rgba(heatColor(bands[b] + 0.01f), 0.85f));
    }
    batch.border({l.heat.x - u, l.heat.y - u, l.heat.w + 2 * u, l.heat.h + 2 * u}, u, rgba(Pal::Black));
    const float hx = l.heat.x + std::round(l.heat.w * s->heat() / u) * u;
    batch.rect({hx - u, l.heat.y - u * 2, u * 2, l.heat.h + u * 4}, rgba(Pal::Black));
    // The meter: the technique's zone in green, the needle swinging over it.
    batch.text(l.panel.x + u * (ui::kPad + 1), l.meter.y, "Power", sc, rgba(Pal::Black));
    batch.rect(l.meter, rgba(Pal::Sand));
    if (const TechniqueDef* t = s->selected()) {
        const float z0 = std::clamp(t->ideal - s->zone(), 0.0f, 1.0f), z1 = std::clamp(t->ideal + s->zone(), 0.0f, 1.0f);
        const float a = std::round(l.meter.w * z0 / u) * u, b = std::round(l.meter.w * z1 / u) * u;
        batch.rect({l.meter.x + a, l.meter.y, b - a, l.meter.h}, rgba(Pal::Mint));
        batch.rect({l.meter.x + a, l.meter.y, u, l.meter.h}, rgba(Pal::Forest));
        batch.rect({l.meter.x + b - u, l.meter.y, u, l.meter.h}, rgba(Pal::Forest));
        batch.rect({l.meter.x + std::round(l.meter.w * t->ideal / u) * u, l.meter.y + u * 2, u, l.meter.h - u * 4},
                   rgba(Pal::Forest));
    }
    batch.border({l.meter.x - u, l.meter.y - u, l.meter.w + 2 * u, l.meter.h + 2 * u}, u, rgba(Pal::Black));
    {
        const float nx = l.meter.x + std::round((l.meter.w - u) * s->needle() / u) * u;
        const engine::Rgba8 ink = s->aimed() ? rgba(Pal::Black) : rgba(Pal::Slate, 0.45f);
        batch.rect({nx, l.meter.y - u * 2, u, l.meter.h + u * 4}, ink);
        batch.rect({nx - u, l.meter.y - u * 3, u * 3, u}, ink);
    }

    // What to do now.
    std::string hint;
    Pal hintColor = Pal::Umber;
    const TechniqueDef* chosen = s->selected();
    if (s->reheating()) {
        hint = ctx.furnaceNear ? "Reheating at the furnace..." : "Reheating in the coals...";
        hintColor = Pal::Clay;
    } else if (!chosen) {
        hint = "Pick a technique below";
    } else if (s->heat() < chosen->cold) {
        hint = "Too cold: it may crack!";
        hintColor = Pal::Rose;
    } else if (!s->aimed()) {
        hint = "Click the bar to aim";
    } else {
        hint = "Click in the green (Space)";
        hintColor = Pal::Forest;
    }
    batch.text(l.hint.x + u, l.hint.y, hint, sc, rgba(hintColor));
    const std::string glow = heatName(s->heat());  // how hot it is, at the line's end
    const Pal glowColor = s->heat() >= 0.8f ? Pal::Ochre : (s->heat() >= 0.6f ? Pal::Clay : (s->heat() >= 0.25f ? Pal::Rose : Pal::Slate));
    batch.text(l.hint.right() - batch.textWidth(glow, sc) - u, l.hint.y, glow, sc, rgba(glowColor));

    // The buttons.
    const Button* hovered = nullptr;
    for (const Button& b : l.buttons) {
        const bool hover = b.rect.contains(ctx.mouse.x, ctx.mouse.y);
        if (hover) hovered = &b;
        const bool picked = b.kind == ForgeRequest::Kind::Select && chosen && chosen->id == b.technique;
        Pal fill = picked ? Pal::Butter : (hover ? Pal::PeachLight : Pal::Sand);
        if (b.kind == ForgeRequest::Kind::Quench) fill = hover ? Pal::SkyLight : Pal::Sky;
        if (b.kind == ForgeRequest::Kind::Act) fill = hover ? Pal::LavenderLight : Pal::Lavender;
        if (b.kind == ForgeRequest::Kind::Reheat) fill = hover ? Pal::PeachLight : Pal::Peach;
        batch.panel(b.rect, rgba(fill), rgba(Pal::Black), u);
        if (b.kind == ForgeRequest::Kind::Reheat && s->reheating()) {  // filling up as it heats
            const float span = ctx.furnaceNear ? tune.furnace : tune.wait;
            const float f = 1.0f - std::clamp(s->reheatLeft() / std::max(span, 0.05f), 0.0f, 1.0f);
            batch.rect({b.rect.x + u, b.rect.bottom() - u * 3, std::round((b.rect.w - 2 * u) * f / u) * u, u * 2},
                       rgba(Pal::Butter));
        }
        if (picked) batch.rect({b.rect.x + u, b.rect.bottom() - u * 2, b.rect.w - u * 2, u}, rgba(Pal::Ochre));
    }
    for (const Button& b : l.buttons) {
        std::string label = b.label;
        if (b.kind == ForgeRequest::Kind::Reheat && !ctx.furnaceNear) label += " (slow)";
        while (batch.textWidth(label, sc) > b.rect.w - u * 4 && label.size() > 3) label.pop_back();
        const float w = batch.textWidth(label, sc);
        batch.text(b.rect.x + std::round((b.rect.w - w) / (2.0f * u)) * u, b.rect.y + u * 4, label, sc, rgba(Pal::Black));
    }

    // What the hovered (or picked) technique does.
    const TechniqueDef* describe = nullptr;
    if (hovered && !hovered->technique.empty()) describe = ctx.forging.db().technique(hovered->technique);
    if (!describe) describe = chosen;
    std::string text;
    if (hovered && hovered->kind == ForgeRequest::Kind::Reheat) {
        text = ctx.furnaceNear ? "Back in the fire: the furnace near the anvil makes it quick."
                               : "Back in the coals: slow without a furnace near the anvil.";
    } else if (describe) {
        text = describe->name + ": " + describe->desc;
    }
    float ty = l.describe.y;
    for (const std::string& line : engine::wrapText(batch.font(), text, static_cast<int>(l.describe.w / u) - 2)) {
        if (ty + u * batch.font().height > l.describe.bottom()) break;
        batch.text(l.describe.x + u, ty, line, sc, rgba(Pal::Umber));
        ty += u * static_cast<float>(batch.font().lineHeight);
    }
    drawRight(batch, ctx, l);
}

void ForgeScreen::drawPiece(engine::UiBatch& batch, const Context& ctx, const Layout& l) const {
    const ForgeSession& s = *ctx.forging.session();
    const ui::Canvas& canvas = ctx.canvas;
    const float u = canvas.px(1.0f);
    const float cell = canvas.px(static_cast<float>(kCell));
    const ForgeProfile& p = s.piece().shape;
    const ForgeProfile& target = s.forgeClass().target;
    // The anvil's dark face, and a fine grid.
    const float shake = flash_ < 0.06f ? u : 0.0f;
    const UiRect view{l.view.x + shake, l.view.y, l.view.w, l.view.h};
    batch.rect({l.view.x - u, l.view.y - u, l.view.w + 2 * u, l.view.h + 2 * u}, rgba(Pal::Black));
    for (int y = 1; y < kForgeRows; y += 2) {
        for (int x = 1; x < kForgeColumns; x += 2) {
            batch.rect({view.x + cell * static_cast<float>(x), view.y + cell * static_cast<float>(y), u, u}, rgba(Pal::Slate, 0.35f));
        }
    }
    // The target's faint outline, where it fits the bar best.
    int shift = 0;
    shapeFit(p, target, &shift);
    const auto targetCell = [&](int x, int y) { return target.filled(x - shift, y); };
    for (int y = 0; y < kForgeRows; ++y) {
        for (int x = 0; x < kForgeColumns; ++x) {
            if (!targetCell(x, y)) continue;
            const float cx = view.x + cell * static_cast<float>(x), cy = view.y + cell * static_cast<float>(y);
            const bool edge = x - shift >= 0 && x - shift < kForgeColumns && target.edge[static_cast<std::size_t>(x - shift)] > 0.5f;
            const engine::Rgba8 c = rgba(edge ? Pal::Sky : Pal::Lavender, 0.7f);
            if (!targetCell(x, y - 1)) batch.rect({cx, cy, cell, u}, c);
            if (!targetCell(x, y + 1)) batch.rect({cx, cy + cell - u, cell, u}, c);
            if (!targetCell(x - 1, y)) batch.rect({cx, cy, u, cell}, c);
            if (!targetCell(x + 1, y)) batch.rect({cx + cell - u, cy, u, cell}, c);
        }
    }
    // Where the blow will land.
    const float hover = columnAt(l, canvas, ctx.mouse);
    const auto columnMark = [&](float column, Pal color, float alpha) {  // a faint band with bright edges
        const float x = view.x + std::floor(column) * cell;
        batch.rect({x, view.y, cell, view.h}, rgba(color, alpha * 0.4f));
        batch.rect({x - u, view.y, u, view.h}, rgba(color, alpha));
        batch.rect({x + cell, view.y, u, view.h}, rgba(color, alpha));
    };
    if (!s.done() && s.selected()) {
        if (s.aimed()) {
            columnMark(s.aimX(), Pal::Yellow, 0.6f);
        } else if (hover >= 0.0f) {
            columnMark(hover, Pal::Cream, 0.3f);
        }
    }
    // The bar, glowing by its heat (its ends a little cooler).
    const float middle = p.middle();
    const float halfLength = std::max(1.0f, static_cast<float>(p.length()) * 0.5f);
    const float flash = flash_ < kFlashSeconds ? 1.0f - flash_ / kFlashSeconds : 0.0f;
    for (int x = 0; x < kForgeColumns; ++x) {
        const auto c = static_cast<std::size_t>(x);
        if (p.thick[c] < kMinThick) continue;
        const float d = (static_cast<float>(x) + 0.5f - middle) / halfLength;
        const float heat = s.heat() - 0.12f * d * d;
        const Pal base = heatColor(heat);
        int top = -1, bottom = -1;
        for (int y = 0; y < kForgeRows; ++y) {
            if (!p.filled(x, y)) continue;
            if (top < 0) top = y;
            bottom = y;
        }
        if (top < 0) continue;
        const float cx = view.x + cell * static_cast<float>(x);
        const bool flashing = flash > 0.0f && std::abs(static_cast<float>(x) + 0.5f - flashX_) < 3.5f;
        for (int y = top; y <= bottom; ++y) {
            const Pal fill = y == top ? heatLight(base) : (y == bottom ? heatShade(base) : base);
            batch.rect({cx, view.y + cell * static_cast<float>(y), cell, cell}, rgba(fill));
        }
        if (p.edge[c] >= 0.5f) {  // a worked edge glints along the top and bottom
            batch.rect({cx, view.y + cell * static_cast<float>(top), cell, u}, rgba(Pal::Cream));
            batch.rect({cx, view.y + cell * static_cast<float>(bottom + 1) - u, cell, u}, rgba(Pal::Cream));
        }
        if (flashing) {
            batch.rect({cx, view.y + cell * static_cast<float>(top), cell, cell * static_cast<float>(bottom - top + 1)},
                       rgba(cracked_ ? Pal::Rose : Pal::Cream, 0.85f * flash));
        }
    }
    // Cracks: dark zigzags through the metal.
    for (const int c : s.piece().cracks) {
        int top = -1, bottom = -1;
        for (int y = 0; y < kForgeRows; ++y) {
            if (!p.filled(c, y)) continue;
            if (top < 0) top = y;
            bottom = y;
        }
        if (top < 0) continue;
        const float cx = view.x + cell * static_cast<float>(c) + u * 2;
        for (float y = view.y + cell * static_cast<float>(top); y < view.y + cell * static_cast<float>(bottom + 1); y += u) {
            const float zig = std::fmod(std::round((y - view.y) / u), 4.0f) < 2.0f ? 0.0f : u;
            batch.rect({cx + zig, y, u, u}, rgba(Pal::Black));
        }
    }
    // The aim: a little hammer head above the bar.
    if (!s.done() && s.aimed()) {
        const float x = view.x + std::floor(s.aimX()) * cell;
        batch.rect({x - u, view.y + u, cell + 2 * u, u * 3}, rgba(Pal::Black));
        batch.rect({x, view.y + u * 2, cell, u}, rgba(Pal::Slate));
        batch.rect({x + std::floor(cell / (2 * u)) * u - u, view.y + u * 4, u * 2, u * 3}, rgba(Pal::Umber));
    }
    for (const Spark& sp : sparks_) {
        const float a = 1.0f - sp.age / sp.life;
        const float size = sp.age < sp.life * 0.4f ? u * 2 : u;
        batch.rect({view.x + std::round(sp.x) * u, view.y + std::round(sp.y) * u, size, size}, rgba(sp.color, a));
    }
}

void ForgeScreen::drawRight(engine::UiBatch& batch, const Context& ctx, const Layout& l) const {
    const ForgeSession& s = *ctx.forging.session();
    const ui::Canvas& canvas = ctx.canvas;
    const int sc = canvas.scale;
    const float u = canvas.px(1.0f);
    const float line = u * static_cast<float>(batch.font().lineHeight);
    const ForgeDb& db = ctx.forging.db();

    // The instructions, with what's done so far.
    float y = l.steps.y;
    batch.text(l.steps.x, y, "Instructions", sc, rgba(Pal::Violet));
    y += line;
    const std::vector<int> done = stepProgress(s.forgeClass(), s.log(), db.tuning().quench);
    bool current = false;
    for (std::size_t i = 0; i < s.forgeClass().steps.size(); ++i) {
        const ForgeStep& step = s.forgeClass().steps[i];
        const TechniqueDef* t = db.technique(step.technique);
        std::string name = t ? t->name : step.technique;
        if (step.count > 1) name += " x" + std::to_string(step.count);
        const bool complete = done[i] >= step.count;
        const bool now = !complete && !current;
        current = current || now;
        const Pal color = complete ? Pal::Forest : (now ? Pal::Black : Pal::Slate);
        batch.text(l.steps.x + u * (now ? 0 : 6), y, (now ? "> " : "") + name, sc, rgba(color));
        if (step.count > 1 && done[i] > 0 && !complete) {
            const std::string count = std::to_string(done[i]) + "/" + std::to_string(step.count);
            batch.text(l.steps.right() - batch.textWidth(count, sc), y, count, sc, rgba(Pal::Umber));
        } else if (complete) {
            static constexpr int kTick[][2] = {{0, 3}, {1, 4}, {2, 5}, {3, 4}, {4, 3}, {5, 2}, {6, 1}, {7, 0}};
            for (const auto& p : kTick) {  // a check mark
                batch.rect({l.steps.right() - u * (9 - p[0]), y + u * (1 + p[1]), u * 2, u * 2}, rgba(Pal::Forest));
            }
        }
        y += line;
    }

    // The secrets: tricks and book techniques known (and how many tricks are still out there).
    y = l.tricks.y;
    batch.text(l.tricks.x, y, "Secrets known", sc, rgba(Pal::Violet));
    y += line;
    int hidden = 0;
    const TechniqueDef* hoveredSecret = nullptr;
    for (int rank = 2; rank <= 4; ++rank) {
        for (const TechniqueDef& t : db.techniques()) {
            if (t.rank != rank || !t.forMetal(s.setup().metal)) continue;
            if (!ctx.forging.knows(t.id)) {
                hidden += rank == 2 ? 1 : 0;
                continue;
            }
            if (y + line > l.tricks.bottom()) break;
            const UiRect row{l.tricks.x, y, l.tricks.w, line};
            if (row.contains(ctx.mouse.x, ctx.mouse.y)) hoveredSecret = &t;
            batch.rect({l.tricks.x, y + u * 2, u * 3, u * 3}, rgba(rankColor(rank)));
            batch.text(l.tricks.x + u * 6, y, t.name, sc, rgba(rankColor(rank)));
            y += line;
        }
    }
    if (hidden > 0 && y + line <= l.tricks.bottom()) {
        batch.text(l.tricks.x, y, hidden == 1 ? "1 trick undiscovered" : std::to_string(hidden) + " tricks undiscovered", sc,
                   rgba(Pal::Stone));
        y += line;
    }
    if (y == l.tricks.y + line) batch.text(l.tricks.x, y, "None yet", sc, rgba(Pal::Stone));
    // The furnace, at the bottom.
    const std::string furnace = ctx.furnaceNear ? "Furnace near" : "No furnace near";
    batch.text(l.tricks.x, l.tricks.bottom() + u * 2, furnace, sc, rgba(ctx.furnaceNear ? Pal::Clay : Pal::Slate));
    // A hovered secret: how it's done, over the instructions.
    if (hoveredSecret && !s.done()) {
        const std::vector<std::string> lines =
            engine::wrapText(batch.font(), hoveredSecret->desc, static_cast<int>(l.describe.w / u) - 2);
        float ty = l.describe.y;
        batch.rect(l.describe, rgba(Pal::Cream));
        for (const std::string& text : lines) {
            if (ty + u * batch.font().height > l.describe.bottom()) break;
            batch.text(l.describe.x + u, ty, text, sc, rgba(rankColor(hoveredSecret->rank)));
            ty += line;
        }
    }
}

void ForgeScreen::drawReveal(engine::UiBatch& batch, const Context& ctx, const Layout& l) const {
    const std::optional<ForgeOutcome>& outcome = ctx.forging.outcome();
    if (!outcome) return;
    const ui::Canvas& canvas = ctx.canvas;
    const int sc = canvas.scale;
    const float u = canvas.px(1.0f);
    const float line = u * static_cast<float>(batch.font().lineHeight);
    const ItemDb& db = ctx.items.db();
    const QualityDef& q = db.quality(outcome->made.quality);
    const ForgeScore& score = outcome->score;

    ui::drawPanel(batch, canvas, l.reveal, Pal::Cream);
    batch.border(l.reveal.inset(u * 2), u, rgba(q.color));
    // The piece, big, in a frame of its quality's color; a ray of light behind a good one.
    const float pop = std::min(1.0f, reveal_ / 0.25f);
    const float iconSize = u * kIconSize * 3.0f;
    const UiRect frame{l.reveal.x + u * 10, l.reveal.y + u * 12, iconSize + u * 8, iconSize + u * 8};
    if (outcome->made.quality >= 1) {
        const float glow = 0.35f + 0.25f * std::sin(reveal_ * 4.0f);
        batch.rect(frame.inset(-u * 3), rgba(q.color, glow));
    }
    batch.panel(frame, rgba(Pal::Sand), rgba(Pal::Black), u);
    batch.border(frame.inset(u), u * 2, rgba(q.color));
    batch.image(&ctx.items.icons(), db.iconLayer(outcome->made.item),
                {frame.x + u * 4, frame.y + u * 4, iconSize, iconSize}, {255, 255, 255, static_cast<std::uint8_t>(255.0f * pop)});
    // Its quality's name, big; the item's name under it.
    const float tx = frame.right() + u * 10;
    float y = l.reveal.y + u * 10;
    const int big = sc * 2;
    batch.text(tx + u, y + u, q.name, big, rgba(Pal::Black));  // a hard shadow, then the name
    batch.text(tx, y, q.name, big, rgba(q.color));
    y += u * 20;
    batch.text(tx, y, db.displayName(outcome->made), sc, rgba(Pal::Black));
    y += line + u * 3;
    batch.text(tx, y, "Shape " + percent(score.shape) + "  Timing " + percent(score.timing), sc, rgba(Pal::Umber));
    y += line;
    batch.text(tx, y, "Steps " + percent(score.steps) + "  Score " + percent(score.total), sc, rgba(Pal::Umber));
    y += line;
    // Under the frame: what made it what it is.
    y = std::max(y, frame.bottom() + u * 6);
    const float lx = l.reveal.x + u * 10;
    for (const std::string& id : score.discovered) {
        const TechniqueDef* t = ctx.forging.db().technique(id);
        // A little star, then the news.
        batch.rect({lx + u * 2, y + u, u, u * 5}, rgba(Pal::Ochre));
        batch.rect({lx, y + u * 3, u * 5, u}, rgba(Pal::Ochre));
        batch.rect({lx + u * 2, y + u * 3, u, u}, rgba(Pal::Yellow));
        batch.text(lx + u * 8, y, "You discovered: " + (t ? t->name : id) + "!", sc, rgba(Pal::Violet));
        y += line;
    }
    for (const std::string& id : score.applied) {
        if (std::find(score.discovered.begin(), score.discovered.end(), id) != score.discovered.end()) continue;
        const TechniqueDef* t = ctx.forging.db().technique(id);
        if (!t || y + line > l.reveal.bottom() - u * 4) continue;
        batch.text(lx, y, t->name + " applied", sc, rgba(rankColor(t->rank)));
        y += line;
    }
    std::string notes;
    if (score.cracks > 0) notes += score.cracks == 1 ? "1 crack  " : std::to_string(score.cracks) + " cracks  ";
    if (score.softQuench) notes += "Quenched too cold  ";
    if (!notes.empty() && y + line <= l.reveal.bottom() - u * 4) {
        batch.text(lx, y, notes, sc, rgba(Pal::Rose));
        y += line;
    }
    const std::string xp = "+" + std::to_string(static_cast<int>(std::lround(outcome->xp))) + " Smithing XP";
    batch.text(lx, l.reveal.bottom() - u * 18, xp, sc, rgba(Pal::Violet));
    for (const Button& b : l.buttons) {
        const bool hover = b.rect.contains(ctx.mouse.x, ctx.mouse.y);
        batch.panel(b.rect, rgba(hover ? Pal::Yellow : Pal::Butter), rgba(Pal::Black), u);
        const float w = batch.textWidth(b.label, sc);
        batch.text(b.rect.x + std::round((b.rect.w - w) / (2.0f * u)) * u, b.rect.y + u * 4, b.label, sc, rgba(Pal::Black));
    }
}

}  // namespace rpg
