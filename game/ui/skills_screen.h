#pragma once

#include <string>
#include <vector>

#include "engine/ui/ui_batch.h"
#include "game/skills/skills.h"
#include "game/ui/ui_style.h"

namespace rpg {

class Items;

// The Skills window (K): every skill under its group's heading, in up to three columns, each
// with its icon, level and an XP bar to the next level; hovering one shows what it is and
// what its level gives. Draw-only: it has no buttons.
class SkillsScreen {
public:
    bool isOpen() const { return open_; }
    void open() { open_ = true; }
    void close() { open_ = false; }

    struct Row {
        std::string skill;
        engine::UiRect rect;  // the whole row, icon slot at its left
    };
    struct Heading {
        std::string text;
        float x = 0.0f, y = 0.0f;
    };
    struct Layout {
        engine::UiRect panel;
        std::vector<Heading> headings;
        std::vector<Row> rows;
        engine::UiRect footer;  // the hovered skill's description
    };
    // Where everything goes (pure): groups in order of first appearance, each kept whole in
    // the shortest column (three columns for three groups or more, when they fit).
    static Layout layout(const ui::Canvas& canvas, const SkillDb& db);

    void draw(engine::UiBatch& batch, const ui::Canvas& canvas, const Items& items, const SkillDb& db,
              const PlayerSkills& skills, engine::Vec2 mouse) const;

private:
    bool open_ = false;
};

}  // namespace rpg
