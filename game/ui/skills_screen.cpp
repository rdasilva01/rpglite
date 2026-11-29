#include "game/ui/skills_screen.h"

#include <algorithm>
#include <cmath>

#include "engine/ui/font.h"
#include "game/items/items.h"

namespace rpg {
namespace {

using engine::UiRect;
using ui::rgba;

constexpr int kColumnWidth = 150;  // UI pixels
constexpr int kNarrowColumn = 120;  // three groups or more: three columns this wide, when they fit
constexpr int kColumnGap = 10;
constexpr int kRowHeight = 27;     // name line, bar, XP line
constexpr int kRowGap = 2;
constexpr int kHeading = 13;
constexpr int kFooterLines = 2;
constexpr int kLine = 11;          // the font's line height

std::string percent(float share) {
    return "+" + std::to_string(static_cast<int>(std::lround(share * 100.0f))) + "%";
}

}  // namespace

SkillsScreen::Layout SkillsScreen::layout(const ui::Canvas& canvas, const SkillDb& db) {
    Layout layout;
    // Groups in order of first appearance, with their skills.
    std::vector<std::pair<std::string, std::vector<std::string>>> groups;
    for (const SkillDef& s : db.skills()) {
        auto it = std::find_if(groups.begin(), groups.end(), [&](const auto& g) { return g.first == s.group; });
        if (it == groups.end()) {
            groups.push_back({s.group, {}});
            it = groups.end() - 1;
        }
        it->second.push_back(s.id);
    }
    const auto groupHeight = [](const auto& g) {
        return kHeading + static_cast<int>(g.second.size()) * (kRowHeight + kRowGap);
    };
    // Each group whole into the shortest column: three of them for three groups or more
    // (when they fit the screen), else two (one if it's all there is).
    int columns = std::min<int>(static_cast<int>(groups.size()), 2);
    int columnWidth = kColumnWidth;
    if (groups.size() >= 3 && 3 * kNarrowColumn + 2 * kColumnGap + 2 * ui::kPad <= canvas.width() - 2 * ui::kMargin) {
        columns = 3;
        columnWidth = kNarrowColumn;
    }
    columns = std::max(columns, 1);
    std::vector<int> heights(static_cast<std::size_t>(columns), 0);
    std::vector<int> column(groups.size(), 0);
    for (std::size_t i = 0; i < groups.size(); ++i) {
        const auto shortest = std::min_element(heights.begin(), heights.end());
        const int c = static_cast<int>(shortest - heights.begin());
        column[i] = c;
        heights[static_cast<std::size_t>(c)] += groupHeight(groups[i]);
    }
    const int contentW = columns * columnWidth + (columns - 1) * kColumnGap;
    const int contentH = *std::max_element(heights.begin(), heights.end());
    const int panelW = contentW + 2 * ui::kPad;
    const int panelH = 2 * ui::kPad + ui::kTitle + contentH + 4 + kFooterLines * kLine;
    const int px = (canvas.width() - panelW) / 2;
    const int py = std::max(ui::kMargin, (canvas.height() - panelH) / 2 - 8);
    layout.panel = canvas.rect(px, py, panelW, panelH);

    std::vector<int> y(static_cast<std::size_t>(columns), py + ui::kPad + ui::kTitle);
    for (std::size_t i = 0; i < groups.size(); ++i) {
        const auto c = static_cast<std::size_t>(column[i]);
        const int x = px + ui::kPad + column[i] * (columnWidth + kColumnGap);
        layout.headings.push_back({groups[i].first, canvas.px(static_cast<float>(x)), canvas.px(static_cast<float>(y[c] + 2))});
        y[c] += kHeading;
        for (const std::string& id : groups[i].second) {
            layout.rows.push_back({id, canvas.rect(x, y[c], columnWidth, kRowHeight)});
            y[c] += kRowHeight + kRowGap;
        }
    }
    layout.footer = canvas.rect(px + ui::kPad, py + panelH - ui::kPad - kFooterLines * kLine, contentW, kFooterLines * kLine);
    return layout;
}

void SkillsScreen::draw(engine::UiBatch& batch, const ui::Canvas& canvas, const Items& items, const SkillDb& db,
                        const PlayerSkills& skills, engine::Vec2 mouse) const {
    if (!open_ || db.empty()) return;
    const int s = canvas.scale;
    const float u = canvas.px(1.0f);
    const Layout l = layout(canvas, db);

    // Pass 1: the panel, rules, slots and bars.
    ui::drawPanel(batch, canvas, l.panel);
    batch.rect({l.panel.x + u * ui::kPad, l.panel.y + u * (ui::kPad + ui::kTitle - 3), l.panel.w - u * 2 * ui::kPad, u},
               rgba(Pal::Sand));
    batch.rect({l.footer.x, l.footer.y - u * 3, l.footer.w, u}, rgba(Pal::Sand));
    const Row* hovered = nullptr;
    for (const Row& row : l.rows) {
        const bool hover = row.rect.contains(mouse.x, mouse.y);
        if (hover) hovered = &row;
        if (hover) batch.rect(row.rect.inset(-u), rgba(Pal::PeachLight));
        ui::drawSlot(batch, canvas, {row.rect.x, row.rect.y + u * 2, u * ui::kSlot, u * ui::kSlot},
                     hover ? ui::SlotLook::Hover : ui::SlotLook::Normal);
        const PlayerSkills::Progress p = skills.progress(db, row.skill);
        const UiRect frame{row.rect.x + u * (ui::kSlot + 4), row.rect.y + u * 11, row.rect.w - u * (ui::kSlot + 4), u * 6};
        batch.rect(frame, rgba(Pal::Black));
        const UiRect inner = frame.inset(u);
        batch.rect(inner, rgba(Pal::Cream));
        const float w = std::round(inner.w * std::clamp(p.fraction(), 0.0f, 1.0f) / u) * u;
        batch.rect({inner.x, inner.y, w, inner.h}, rgba(Pal::Lavender));
        batch.rect({inner.x, inner.y, w, u}, rgba(Pal::LavenderLight));
    }
    // Pass 2: icons.
    for (const Row& row : l.rows) {
        const SkillDef* def = db.find(row.skill);
        if (!def || def->icon.empty()) continue;
        ui::drawStackIcon(batch, canvas, items, {def->icon, 1}, {row.rect.x, row.rect.y + u * 2, u * ui::kSlot, u * ui::kSlot});
    }
    // Pass 3: text.
    batch.text(l.panel.x + u * (ui::kPad + 1), l.panel.y + u * (ui::kPad - 1), "Skills", s, rgba(Pal::Black));
    for (const Heading& h : l.headings) batch.text(h.x + u, h.y, h.text, s, rgba(Pal::Violet));
    for (const Row& row : l.rows) {
        const SkillDef* def = db.find(row.skill);
        if (!def) continue;
        const PlayerSkills::Progress p = skills.progress(db, row.skill);
        const float tx = row.rect.x + u * (ui::kSlot + 4);
        batch.text(tx, row.rect.y + u, def->name, s, rgba(Pal::Black));
        const std::string level = "Lv " + std::to_string(p.level);
        batch.text(row.rect.right() - batch.textWidth(level, s), row.rect.y + u, level, s, rgba(Pal::Violet));
        const std::string xp = p.needed > 0 ? std::to_string(p.into) + " / " + std::to_string(p.needed) + " XP" : "Max level";
        batch.text(tx, row.rect.y + u * 18, xp, s, rgba(Pal::Umber));
    }
    // The footer: the hovered skill, or how to close the window.
    std::vector<std::string> lines;
    if (const SkillDef* def = hovered ? db.find(hovered->skill) : nullptr) {
        const int level = skills.level(db, def->id);
        std::string bonus;
        if (def->gatherPerLevel > 0.0f) bonus += percent(def->gatherPerLevel * static_cast<float>(level - 1)) + " gathering power";
        if (def->damagePerLevel > 0.0f) {
            bonus += (bonus.empty() ? "" : ", ") + percent(def->damagePerLevel * static_cast<float>(level - 1)) + " damage";
        }
        lines = engine::wrapText(batch.font(), def->description, static_cast<int>(l.footer.w / u));
        if (!bonus.empty()) lines.push_back("Level " + std::to_string(level) + ": " + bonus);
    } else {
        lines.push_back("Gather, craft and fight to train your skills.");
        lines.push_back("K or Esc closes this window.");
    }
    if (lines.size() > static_cast<std::size_t>(kFooterLines)) lines.erase(lines.begin() + kFooterLines - 1, lines.end() - 1);
    float ly = l.footer.y;
    for (const std::string& line : lines) {
        batch.text(l.footer.x + u, ly, line, s, rgba(Pal::Umber));
        ly += u * kLine;
    }
}

}  // namespace rpg
