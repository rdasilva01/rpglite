#include "game/guide/guide_screen.h"

#include <algorithm>
#include <cmath>

#include "engine/ui/font.h"
#include "game/items/items.h"

namespace rpg {
namespace {

using engine::Key;
using engine::UiRect;
using ui::rgba;

constexpr int kMaxWidth = 460;   // UI pixels: the window on big screens
constexpr int kMaxHeight = 252;
constexpr int kColumnGap = 6;
constexpr int kChapterRow = 14;
constexpr int kEntryRow = 12;
constexpr int kFooter = 10;
constexpr int kHeader = 27;      // the page's icon, title and rule
constexpr int kDot = 3;          // the unread dot

// The text cut to fit `width` screen pixels, ending in ".." when it had to be.
std::string fitText(const engine::UiBatch& batch, const std::string& text, float width, int scale) {
    if (batch.textWidth(text, scale) <= width) return text;
    std::string out = text;
    while (!out.empty() && batch.textWidth(out + "..", scale) > width) out.pop_back();
    while (!out.empty() && out.back() == ' ') out.pop_back();
    return out + "..";
}

int lineHeight() {
    return engine::builtinFont().lineHeight;
}

// The page's height for text (below the header), UI pixels.
int pageTextHeight(const UiRect& page, float u) {
    return static_cast<int>(page.h / u) - kHeader;
}

}  // namespace

int GuideScreen::maxPageScroll(const std::vector<PageLine>& lines, int height) {
    const int lineH = lineHeight();
    int needed = -2;  // the last line needs only its glyphs, not the room under them
    for (int i = static_cast<int>(lines.size()) - 1; i >= 0; --i) {
        needed += lineH;
        if (i + 1 < static_cast<int>(lines.size()) && lines[static_cast<std::size_t>(i) + 1].gap) needed += lineH / 2;
        if (needed > height) return i + 1;
    }
    return 0;
}

// --- layout --------------------------------------------------------------------------------------

GuideScreen::Layout GuideScreen::layout(const ui::Canvas& canvas, const GuideDb& db) {
    Layout l;
    const int w = std::min(canvas.width() - 2 * ui::kMargin, kMaxWidth);
    const int h = std::min(canvas.height() - 2 * ui::kMargin, kMaxHeight);
    const int px = (canvas.width() - w) / 2;
    const int py = (canvas.height() - h) / 2;
    l.panel = canvas.rect(px, py, w, h);
    const int top = py + ui::kPad + ui::kTitle + 2;
    const int bottom = py + h - ui::kPad - kFooter - 4;
    const int chapterW = std::clamp(w * 29 / 100, 88, 132);
    const int entryW = std::clamp(w * 24 / 100, 92, 112);
    const int x0 = px + ui::kPad;
    const int x1 = x0 + chapterW + kColumnGap;
    const int x2 = x1 + entryW + kColumnGap;
    l.chapters = canvas.rect(x0, top, chapterW, bottom - top);
    l.entries = canvas.rect(x1, top, entryW, bottom - top);
    l.page = canvas.rect(x2, top, px + w - ui::kPad - x2, bottom - top);
    l.footer = canvas.rect(x0, py + h - ui::kPad - kFooter, w - 2 * ui::kPad, kFooter);
    const int chapters = static_cast<int>(db.chapters().size());
    const int rowH = chapters > 0 ? std::min(kChapterRow, (bottom - top) / chapters) : kChapterRow;
    for (int i = 0; i < chapters; ++i) l.chapterRows.push_back(canvas.rect(x0, top + i * rowH, chapterW, rowH));
    l.entryRowHeight = kEntryRow;
    l.entryRowsVisible = std::max(1, (bottom - top) / kEntryRow);
    return l;
}

std::vector<GuideScreen::PageLine> GuideScreen::pageLines(const GuideDb& db, const Guide& guide, const GuideEntry& entry,
                                                          int width) {
    std::vector<PageLine> out;
    const engine::BitmapFont& font = engine::builtinFont();
    const auto add = [&](const std::string& text, Pal color, bool gap) {
        bool first = true;
        for (std::string& line : engine::wrapText(font, text, width)) {
            out.push_back({std::move(line), color, gap && first && !out.empty()});
            first = false;
        }
    };
    if (guide.unlocked(entry.id)) {
        for (const std::string& p : entry.text) add(p, Pal::Black, true);
        for (const std::string& t : entry.tips) add("Tip: " + t, Pal::Forest, true);
        return out;
    }
    add("You haven't found this yet.", Pal::Slate, false);
    for (const std::string& h : entry.hints) add(h, Pal::Umber, true);
    // Counted conditions: how far they've come.
    for (std::size_t i = 0; i < entry.unlocks.size(); ++i) {
        const GuideCondition& c = entry.unlocks[i];
        if (c.count <= 1) continue;
        const int n = std::min(guide.counted(entry.id, static_cast<int>(i)), c.count);
        if (n > 0) add("So far: " + std::to_string(n) + " / " + std::to_string(c.count), Pal::Violet, true);
    }
    (void)db;
    return out;
}

// --- selection -----------------------------------------------------------------------------------

int GuideScreen::selected(const GuideDb& db) const {
    if (chapter_ < 0 || chapter_ >= static_cast<int>(db.chapters().size())) return -1;
    const std::vector<int>& entries = db.chapters()[static_cast<std::size_t>(chapter_)].entries;
    if (row_ < 0 || row_ >= static_cast<int>(entries.size())) return -1;
    return entries[static_cast<std::size_t>(row_)];
}

void GuideScreen::select(const GuideDb& db, Guide& guide, int entryIndex) {
    if (entryIndex < 0 || entryIndex >= static_cast<int>(db.entries().size())) return;
    const GuideEntry& e = db.entries()[static_cast<std::size_t>(entryIndex)];
    const std::vector<int>& entries = db.chapters()[static_cast<std::size_t>(e.chapter)].entries;
    const auto it = std::find(entries.begin(), entries.end(), entryIndex);
    selectInChapter(db, guide, e.chapter, static_cast<int>(it - entries.begin()));
}

void GuideScreen::selectInChapter(const GuideDb& db, Guide& guide, int chapter, int row) {
    const int chapters = static_cast<int>(db.chapters().size());
    if (chapters == 0) return;
    chapter = std::clamp(chapter, 0, chapters - 1);
    const int rows = static_cast<int>(db.chapters()[static_cast<std::size_t>(chapter)].entries.size());
    row = rows > 0 ? std::clamp(row, 0, rows - 1) : 0;
    if (chapter != chapter_ || row != row_) pageScroll_ = 0;
    if (chapter != chapter_) listScroll_ = 0;
    chapter_ = chapter;
    row_ = row;
    if (const int i = selected(db); i >= 0) guide.markRead(db.entries()[static_cast<std::size_t>(i)].id);
}

void GuideScreen::keepVisible(const Layout& layout) {
    if (row_ < listScroll_) listScroll_ = row_;
    if (row_ >= listScroll_ + layout.entryRowsVisible) listScroll_ = row_ - layout.entryRowsVisible + 1;
    listScroll_ = std::max(listScroll_, 0);
}

void GuideScreen::open(const GuideDb& db, Guide& guide, std::string_view entry) {
    open_ = true;
    pageScroll_ = 0;
    if (const int i = entry.empty() ? -1 : db.indexOf(entry); i >= 0) {
        select(db, guide, i);
        return;
    }
    for (std::size_t i = 0; i < db.entries().size(); ++i) {  // the first entry not read yet
        if (guide.unread(db.entries()[i].id)) {
            select(db, guide, static_cast<int>(i));
            return;
        }
    }
    selectInChapter(db, guide, chapter_, row_);  // where it was (the data may have changed)
}

// --- input ---------------------------------------------------------------------------------------

bool GuideScreen::handleInput(const engine::Input& input, const Context& ctx) {
    if (!open_) return false;
    if (input.pressed(Key::Escape) || ctx.toggle) return true;
    const GuideDb& db = ctx.db;
    if (db.chapters().empty()) return false;
    const Layout l = layout(ctx.canvas, db);
    const float u = ctx.canvas.px(1.0f);

    if (input.pressed(Key::Up) || input.pressed(Key::W)) selectInChapter(db, ctx.guide, chapter_, row_ - 1);
    if (input.pressed(Key::Down) || input.pressed(Key::S)) selectInChapter(db, ctx.guide, chapter_, row_ + 1);
    if (input.pressed(Key::Left) || input.pressed(Key::A)) selectInChapter(db, ctx.guide, chapter_ - 1, 0);
    if (input.pressed(Key::Right) || input.pressed(Key::D)) selectInChapter(db, ctx.guide, chapter_ + 1, 0);

    const engine::Vec2 m = ctx.mouse;
    if (input.mousePressed(engine::MouseButton::Left)) {
        for (std::size_t i = 0; i < l.chapterRows.size(); ++i) {
            if (l.chapterRows[i].contains(m.x, m.y)) selectInChapter(db, ctx.guide, static_cast<int>(i), 0);
        }
        if (l.entries.contains(m.x, m.y)) {
            const int row = listScroll_ + static_cast<int>((m.y - l.entries.y) / (u * static_cast<float>(l.entryRowHeight)));
            const int rows = static_cast<int>(db.chapters()[static_cast<std::size_t>(chapter_)].entries.size());
            if (row < rows) selectInChapter(db, ctx.guide, chapter_, row);
        }
    }
    const int rows = static_cast<int>(db.chapters()[static_cast<std::size_t>(chapter_)].entries.size());
    if (input.wheel() != 0.0f) {
        const int step = static_cast<int>(std::round(input.wheel()));
        if (l.entries.contains(m.x, m.y)) {
            listScroll_ = std::clamp(listScroll_ - step, 0, std::max(0, rows - l.entryRowsVisible));
        } else if (const int i = selected(db); i >= 0) {
            const int width = static_cast<int>(l.page.w / u) - 3;
            const std::vector<PageLine> lines = pageLines(db, ctx.guide, db.entries()[static_cast<std::size_t>(i)], width);
            pageScroll_ = std::clamp(pageScroll_ - step * 2, 0, maxPageScroll(lines, pageTextHeight(l.page, u)));
        }
    } else {
        keepVisible(l);
    }
    if (const int i = selected(db); i >= 0) ctx.guide.markRead(db.entries()[static_cast<std::size_t>(i)].id);  // seen
    return false;
}

// --- drawing -------------------------------------------------------------------------------------

void GuideScreen::draw(engine::UiBatch& batch, const Context& ctx) const {
    if (!open_) return;
    const GuideDb& db = ctx.db;
    const Guide& guide = ctx.guide;
    const int s = ctx.canvas.scale;
    const float u = ctx.canvas.px(1.0f);
    const Layout l = layout(ctx.canvas, db);
    const engine::Vec2 m = ctx.mouse;
    const int sel = selected(db);
    const GuideEntry* entry = sel >= 0 ? &db.entries()[static_cast<std::size_t>(sel)] : nullptr;
    const std::vector<int> noEntries;
    const std::vector<int>& rows =
        chapter_ < static_cast<int>(db.chapters().size()) ? db.chapters()[static_cast<std::size_t>(chapter_)].entries : noEntries;
    const int lineH = lineHeight();
    const auto rowRect = [&](int i) {
        return UiRect{l.entries.x, l.entries.y + u * static_cast<float>((i - listScroll_) * l.entryRowHeight), l.entries.w,
                      u * static_cast<float>(l.entryRowHeight)};
    };
    const int visibleEnd = std::min(static_cast<int>(rows.size()), listScroll_ + l.entryRowsVisible);
    std::vector<PageLine> lines;
    if (entry) lines = pageLines(db, guide, *entry, static_cast<int>(l.page.w / u) - 3);  // room for the scroll bar
    const int pageMax = maxPageScroll(lines, pageTextHeight(l.page, u));

    // Pass 1: the panel, columns, highlights, dots, the icon slot, scroll bars.
    ui::drawPanel(batch, ctx.canvas, l.panel);
    batch.rect({l.panel.x + u * ui::kPad, l.chapters.y - u * 3, l.panel.w - u * 2 * ui::kPad, u}, rgba(Pal::Sand));
    batch.rect({l.entries.x - u * (kColumnGap / 2 + 1), l.chapters.y, u, l.chapters.h}, rgba(Pal::Sand));
    batch.rect({l.page.x - u * (kColumnGap / 2 + 1), l.chapters.y, u, l.chapters.h}, rgba(Pal::Sand));
    batch.rect({l.footer.x, l.footer.y - u * 3, l.footer.w, u}, rgba(Pal::Sand));
    for (std::size_t i = 0; i < l.chapterRows.size(); ++i) {
        const UiRect r = l.chapterRows[i];
        if (static_cast<int>(i) == chapter_) {
            batch.rect(r, rgba(Pal::Butter));
        } else if (r.contains(m.x, m.y)) {
            batch.rect(r, rgba(Pal::PeachLight));
        }
        if (guide.progress(db, static_cast<int>(i)).unread > 0) {
            batch.rect({r.x + u, r.y + std::floor((r.h / u - kDot) / 2.0f) * u, u * kDot, u * kDot}, rgba(Pal::Rose));
        }
    }
    for (int i = listScroll_; i < visibleEnd; ++i) {
        const UiRect r = rowRect(i);
        if (i == row_) {
            batch.rect(r, rgba(Pal::Butter));
        } else if (r.contains(m.x, m.y)) {
            batch.rect(r, rgba(Pal::PeachLight));
        }
        if (guide.unread(db.entries()[static_cast<std::size_t>(rows[static_cast<std::size_t>(i)])].id)) {
            batch.rect({r.x + u, r.y + u * 4, u * kDot, u * kDot}, rgba(Pal::Rose));
        }
    }
    if (static_cast<int>(rows.size()) > l.entryRowsVisible) {  // the entry list's scroll bar
        const float track = l.entries.h, share = static_cast<float>(l.entryRowsVisible) / static_cast<float>(rows.size());
        const float thumb = std::max(u * 6, std::round(track * share / u) * u);
        const float at = std::round((track - thumb) * static_cast<float>(listScroll_) /
                                    static_cast<float>(rows.size() - static_cast<std::size_t>(l.entryRowsVisible)) / u) * u;
        batch.rect({l.entries.right() - u * 2, l.entries.y, u * 2, track}, rgba(Pal::Sand));
        batch.rect({l.entries.right() - u * 2, l.entries.y + at, u * 2, thumb}, rgba(Pal::Lavender));
    }
    const UiRect slot{l.page.x, l.page.y, u * ui::kSlot, u * ui::kSlot};
    if (entry) {
        ui::drawSlot(batch, ctx.canvas, slot, ui::SlotLook::Normal);
        batch.rect({l.page.x, l.page.y + u * (ui::kSlot + 3), l.page.w, u}, rgba(Pal::Sand));
        if (pageMax > 0) {
            const float top = l.page.y + u * kHeader, track = l.page.bottom() - top;
            const float share = 1.0f - static_cast<float>(pageMax) / static_cast<float>(lines.size());
            const float thumb = std::max(u * 6, std::round(track * share / u) * u);
            const float at = std::round((track - thumb) * static_cast<float>(std::min(pageScroll_, pageMax)) /
                                        static_cast<float>(pageMax) / u) * u;
            batch.rect({l.page.right() - u * 2, top, u * 2, track}, rgba(Pal::Sand));
            batch.rect({l.page.right() - u * 2, top + at, u * 2, thumb}, rgba(Pal::Lavender));
        }
    }

    // Pass 2: the entry's icon.
    if (entry && guide.unlocked(entry->id) && !entry->icon.empty()) {
        ui::drawStackIcon(batch, ctx.canvas, ctx.items, {entry->icon, 1}, slot);
    }

    // Pass 3: text.
    batch.text(l.panel.x + u * (ui::kPad + 1), l.panel.y + u * (ui::kPad - 1), "Guide", s, rgba(Pal::Black));
    const Guide::Progress all = guide.progress(db);
    const std::string found = "Found " + std::to_string(all.unlocked) + " / " + std::to_string(all.total);
    batch.text(l.panel.right() - u * (ui::kPad + 1) - batch.textWidth(found, s), l.panel.y + u * (ui::kPad - 1), found, s,
               rgba(all.unlocked == all.total ? Pal::Forest : Pal::Umber));
    for (std::size_t i = 0; i < l.chapterRows.size(); ++i) {
        const UiRect r = l.chapterRows[i];
        const Guide::Progress p = guide.progress(db, static_cast<int>(i));
        const std::string count = std::to_string(p.unlocked) + "/" + std::to_string(p.total);
        const float countW = batch.textWidth(count, s);
        const float ty = r.y + std::floor((r.h / u - 7.0f) / 2.0f) * u - u;
        batch.text(r.right() - u * 2 - countW, ty, count, s, rgba(p.unlocked == p.total ? Pal::Forest : Pal::Slate));
        const std::string name = fitText(batch, db.chapters()[i].name, r.w - countW - u * 13, s);
        batch.text(r.x + u * (kDot + 3), ty, name, s, rgba(Pal::Black));
    }
    for (int i = listScroll_; i < visibleEnd; ++i) {
        const UiRect r = rowRect(i);
        const GuideEntry& e = db.entries()[static_cast<std::size_t>(rows[static_cast<std::size_t>(i)])];
        const bool open = guide.unlocked(e.id);
        const std::string title = open ? fitText(batch, e.title, r.w - u * (kDot + 7), s) : "???";
        batch.text(r.x + u * (kDot + 3), r.y + u, title, s, rgba(open ? Pal::Black : Pal::Slate));
    }
    if (entry) {
        const bool open = guide.unlocked(entry->id);
        if (!open) batch.text(slot.x + u * 8, slot.y + u * 6, "?", s, rgba(Pal::Slate));
        const float tx = l.page.x + u * (ui::kSlot + 5);
        const std::string title = open ? fitText(batch, entry->title, l.page.right() - tx, s) : "???";
        batch.text(tx, l.page.y + u, title, s, rgba(open ? Pal::Violet : Pal::Slate));
        batch.text(tx, l.page.y + u * 11, db.chapters()[static_cast<std::size_t>(entry->chapter)].name, s, rgba(Pal::Slate));
        float y = l.page.y + u * kHeader;
        for (int i = pageScroll_; i < static_cast<int>(lines.size()); ++i) {
            const PageLine& line = lines[static_cast<std::size_t>(i)];
            if (line.gap && i > pageScroll_) y += u * static_cast<float>(lineH / 2);
            if (y + u * static_cast<float>(lineH - 2) > l.page.bottom()) break;
            batch.text(l.page.x, y, line.text, s, rgba(line.color));
            y += u * static_cast<float>(lineH);
        }
    } else {
        batch.text(l.page.x, l.page.y + u, "Nothing here yet.", s, rgba(Pal::Slate));
    }
    std::string keys = "Up/Down: entries   Left/Right: chapters   Wheel: scroll   " +
                       (ctx.key.empty() || ctx.key == "?" ? std::string() : std::string(ctx.key) + " or ") + "Esc: close";
    if (batch.textWidth(keys, s) > l.footer.w) keys = "Arrows: browse   Wheel: scroll   Esc: close";
    batch.text(l.footer.x + u, l.footer.y, keys, s, rgba(Pal::Umber));
}

}  // namespace rpg
