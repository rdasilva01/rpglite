#pragma once

#include <string>
#include <string_view>
#include <vector>

#include "engine/platform/input.h"
#include "engine/ui/ui_batch.h"
#include "game/guide/guide.h"
#include "game/ui/ui_style.h"

namespace rpg {

class Items;

// The Guide window: the chapters on the left (each with how many of its entries are found,
// and a dot while one is unread), the selected chapter's entries in the middle (locked ones
// as "???"), and the selected entry's page on the right: its icon, title and text with its
// tips, or, while it's locked, the hints toward it (and how far a counted one has come).
// Viewing an entry marks it read. Mouse: click a chapter or an entry, the wheel scrolls the
// page (or the list under the pointer). Keys: Up/Down (W/S) entries, Left/Right (A/D)
// chapters, Esc (or J) closes it.
class GuideScreen {
public:
    bool isOpen() const { return open_; }
    // Opens on `entry` (an id) if given, else the first unread entry, else where it was.
    void open(const GuideDb& db, Guide& guide, std::string_view entry = {});
    void close() { open_ = false; }

    struct Context {
        const GuideDb& db;
        Guide& guide;
        const Items& items;
        ui::Canvas canvas;
        engine::Vec2 mouse;  // window pixels
        bool toggle = false;  // the Guide's own key (Action::Guide) was pressed: it closes
        std::string_view key = "J";  // that key's name, for the footer (Bindings::label)
    };
    // Clicks, keys and the wheel; true when it asks to close (Esc or its key).
    bool handleInput(const engine::Input& input, const Context& ctx);
    void draw(engine::UiBatch& batch, const Context& ctx) const;

    struct Layout {
        engine::UiRect panel;
        engine::UiRect chapters;  // the chapter column
        engine::UiRect entries;   // the entry column
        engine::UiRect page;      // the selected entry's page
        engine::UiRect footer;    // the keys line
        std::vector<engine::UiRect> chapterRows;  // one per chapter
        int entryRowHeight = 0;   // UI pixels
        int entryRowsVisible = 0;
    };
    // Where everything goes (pure).
    static Layout layout(const ui::Canvas& canvas, const GuideDb& db);
    // The selected entry's page as lines (pure): wrapped to `width` font pixels.
    struct PageLine {
        std::string text;
        Pal color = Pal::Black;
        bool gap = false;  // a half-line gap before it (between paragraphs)
    };
    static std::vector<PageLine> pageLines(const GuideDb& db, const Guide& guide, const GuideEntry& entry, int width);
    // How far the page scrolls: the first line to show for the last one to just fit in
    // `height` UI pixels (0 when everything fits).
    static int maxPageScroll(const std::vector<PageLine>& lines, int height);

    int chapter() const { return chapter_; }
    // The selected entry (an index into GuideDb::entries), -1 for none.
    int selected(const GuideDb& db) const;
    void select(const GuideDb& db, Guide& guide, int entryIndex);

private:
    void selectInChapter(const GuideDb& db, Guide& guide, int chapter, int row);
    void keepVisible(const Layout& layout);

    bool open_ = false;
    int chapter_ = 0;
    int row_ = 0;          // the selected entry's place in its chapter
    int listScroll_ = 0;   // first entry row shown
    int pageScroll_ = 0;   // first page line shown
};

}  // namespace rpg
