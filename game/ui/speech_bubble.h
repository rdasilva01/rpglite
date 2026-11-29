#pragma once

#include <string_view>

#include "engine/math/vec.h"
#include "engine/ui/ui_batch.h"
#include "game/ui/ui_style.h"

namespace rpg {

// A speech bubble: a Cream panel with an ink border, the speaker's name on top and the
// text word-wrapped below, with a little tail pointing down at `anchor` (screen pixels,
// above the speaker's head). Kept on screen and on the UI pixel grid. Adds a panel pass
// and a text pass to the batch.
void drawSpeechBubble(engine::UiBatch& batch, const ui::Canvas& canvas, std::string_view speaker, std::string_view text,
                      engine::Vec2 anchor, float alpha);

// Width in UI pixels the bubble wraps its text to.
inline constexpr int kSpeechBubbleWrap = 150;

}  // namespace rpg
