#pragma once

#include <vector>

#include "game/forging/forge_data.h"

namespace rpg {

// --- the piece on the anvil: its shape and what hammer blows do to it ----------------------------
// Pure. Columns are cells along the bar (x grows to the right; a blow lands at a float x,
// a column's middle being column + 0.5); rows go down.

struct ForgePiece {
    ForgeProfile shape;
    std::vector<int> cracks;  // columns a blow on cold metal cracked
    int folds = 0;
};

// The starting bar for a class: `billet` cells thick, as long as the target's mass needs,
// centered where the target is.
ForgePiece billetFor(const ForgeClass& cls);

// Whether folding would keep the bar within the anvil's view (kForgeRows cells thick): a
// thick bar must be drawn out before it can be folded again.
bool canFold(const ForgePiece& piece);

// One blow of `effect` at x with `amount` (its strength x power x how hot it is) over
// `reach` columns. Every effect but bevel moves metal without losing any (fold and point
// included); the bar never leaves the anvil (it's pushed back inside).
void applyStrike(ForgePiece& piece, StrikeEffect effect, float x, float amount, float reach);

// How well a shape fits a target, 0..1: the overlap of their cells column by column (the
// vertical spans, so bends count) over their union, at the best horizontal shift; with an
// edge, 80% that and 20% how beveled the piece is where the target's edge goes. `shift`
// (if given) is where the target fits best (columns to move it by).
float shapeFit(const ForgeProfile& piece, const ForgeProfile& target, int* shift = nullptr);

// The shape a finished piece keeps (ItemStack::shape): its metal from the first column to
// the last resampled into kShapeColumns columns, each the average thickness over its span
// (so the metal is kept), its middle and bevel weighted by metal. Empty without metal.
ForgedShape forgedShape(const ForgeProfile& profile);
static_assert(kForgeRows * kShapeUnit < 256.0f && kForgeColumns < 256, "forged shapes store cells in bytes");

}  // namespace rpg
