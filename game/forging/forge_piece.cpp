#include "game/forging/forge_piece.h"

#include <algorithm>
#include <array>
#include <cmath>

namespace rpg {
namespace {

constexpr int N = kForgeColumns;
using Columns = std::array<float, kForgeColumns>;

// 1 at d = 0, easing to 0 at |d| = 1.
float bump(float d) {
    const float a = std::min(std::abs(d), 1.0f);
    const float t = 1.0f - a * a;
    return t * t;
}

float half(float rows) {
    return static_cast<float>(kForgeRows) - rows * 0.5f;
}

void clampCenters(ForgeProfile& p) {
    for (int i = 0; i < N; ++i) {
        const auto c = static_cast<std::size_t>(i);
        const float t = std::min(p.thick[c], static_cast<float>(kForgeRows));
        p.center[c] = std::clamp(p.center[c], t * 0.5f, half(t));
    }
}

// Moves every column i to span [pos[i], pos[i] + width[i]] and lays the metal back on the
// grid, column by column, conserving it. The bar is pushed back onto the anvil first.
void resample(ForgeProfile& p, Columns pos, const Columns& width) {
    float lo = 1e9f, hi = -1e9f;
    for (int i = 0; i < N; ++i) {
        const auto c = static_cast<std::size_t>(i);
        if (p.thick[c] <= 0.0f) continue;
        lo = std::min(lo, pos[c]);
        hi = std::max(hi, pos[c] + width[c]);
    }
    if (lo > hi) return;
    float shift = 0.0f;
    if (hi - lo >= static_cast<float>(N)) {
        shift = (static_cast<float>(N) - (hi - lo)) * 0.5f - lo;  // too long: centered, the ends run off
    } else if (lo < 0.0f) {
        shift = -lo;
    } else if (hi > static_cast<float>(N)) {
        shift = static_cast<float>(N) - hi;
    }
    for (float& x : pos) x += shift;

    Columns thick{}, center{}, edge{};
    for (int i = 0; i < N; ++i) {
        const auto c = static_cast<std::size_t>(i);
        const float t = p.thick[c];
        if (t <= 0.0f || width[c] <= 0.0f) continue;
        const float a = pos[c], b = a + width[c];
        const float density = t / width[c];
        for (int j = std::max(0, static_cast<int>(std::floor(a))); j < N && static_cast<float>(j) < b; ++j) {
            const float overlap = std::min(b, static_cast<float>(j + 1)) - std::max(a, static_cast<float>(j));
            if (overlap <= 0.0f) continue;
            const float m = overlap * density;
            const auto o = static_cast<std::size_t>(j);
            thick[o] += m;
            center[o] += m * p.center[c];
            edge[o] += m * p.edge[c];
        }
    }
    for (int j = 0; j < N; ++j) {
        const auto o = static_cast<std::size_t>(j);
        p.thick[o] = thick[o];
        p.center[o] = thick[o] > 1e-6f ? center[o] / thick[o] : static_cast<float>(kForgeRows) * 0.5f;
        p.edge[o] = thick[o] > 1e-6f ? std::clamp(edge[o] / thick[o], 0.0f, 1.0f) : 0.0f;
    }
    // Specks too thin to be metal join their neighbor (nothing is lost).
    for (int j = 0; j < N; ++j) {
        const auto o = static_cast<std::size_t>(j);
        if (p.thick[o] <= 0.0f || p.thick[o] >= kMinThick) continue;
        const int to = j > 0 && p.thick[o - 1] >= kMinThick ? j - 1 : (j + 1 < N && p.thick[o + 1] >= kMinThick ? j + 1 : -1);
        if (to < 0) continue;
        p.thick[static_cast<std::size_t>(to)] += p.thick[o];
        p.thick[o] = 0.0f;
    }
    clampCenters(p);
}

// Stretches (widths above 1) or squeezes (below) the columns, keeping the old coordinate
// `anchor` where it was.
void stretch(ForgeProfile& p, const Columns& width, float anchor) {
    Columns pos{};
    float at = 0.0f;
    for (int i = 0; i < N; ++i) {
        pos[static_cast<std::size_t>(i)] = at;
        at += width[static_cast<std::size_t>(i)];
    }
    const int k = std::clamp(static_cast<int>(std::floor(anchor)), 0, N - 1);
    const float moved = pos[static_cast<std::size_t>(k)] + (anchor - static_cast<float>(k)) * width[static_cast<std::size_t>(k)];
    for (float& x : pos) x += anchor - moved;
    resample(p, pos, width);
}

void fold(ForgePiece& piece) {
    ForgeProfile& p = piece.shape;
    const int f = p.first(), l = p.last();
    if (f < 0 || l <= f) return;
    const int length = l - f + 1;
    const int halfLength = (length + 1) / 2;
    if (!canFold(piece)) return;
    const float mid = static_cast<float>(f + l + 1) * 0.5f;
    const int start = std::clamp(static_cast<int>(std::lround(mid - static_cast<float>(halfLength) * 0.5f)), 0, N - halfLength);
    Columns thick{}, center{}, edge{};
    for (int j = 0; j < halfLength; ++j) {
        const auto a = static_cast<std::size_t>(f + j), b = static_cast<std::size_t>(l - j);
        const bool both = f + j < l - j;
        const float ta = p.thick[a], tb = both ? p.thick[b] : 0.0f;
        const float t = ta + tb;
        const auto o = static_cast<std::size_t>(start + j);
        thick[o] = t;
        center[o] = t > 0.0f ? (ta * p.center[a] + tb * p.center[b]) / t : static_cast<float>(kForgeRows) * 0.5f;
        edge[o] = t > 0.0f ? (ta * p.edge[a] + tb * p.edge[b]) / t : 0.0f;
    }
    for (int i = 0; i < N; ++i) {
        const auto c = static_cast<std::size_t>(i);
        p.thick[c] = thick[c];
        p.center[c] = thick[c] > 0.0f ? center[c] : static_cast<float>(kForgeRows) * 0.5f;
        p.edge[c] = edge[c];
    }
    clampCenters(p);
    ++piece.folds;
}

}  // namespace

bool canFold(const ForgePiece& piece) {
    const ForgeProfile& p = piece.shape;
    const int f = p.first(), l = p.last();
    if (f < 0 || l <= f) return false;
    for (int j = 0; f + j <= l - j; ++j) {
        const float t = p.thick[static_cast<std::size_t>(f + j)] + (f + j < l - j ? p.thick[static_cast<std::size_t>(l - j)] : 0.0f);
        if (t > static_cast<float>(kForgeRows) + 0.01f) return false;
    }
    return true;
}

ForgePiece billetFor(const ForgeClass& cls) {
    ForgePiece piece;
    const ForgeProfile& target = cls.target;
    const float mass = target.mass();
    const float thick = std::max(1.0f, cls.billet);
    // Long enough that no column is thicker than the billet: the target's mass exactly.
    const int length = std::clamp(static_cast<int>(std::ceil(mass / thick - 1e-4f)), 1, N);
    const float mid = target.middle();
    const int start = std::clamp(static_cast<int>(std::lround(mid - static_cast<float>(length) * 0.5f)), 0, N - length);
    for (int i = 0; i < length; ++i) piece.shape.thick[static_cast<std::size_t>(start + i)] = mass / static_cast<float>(length);
    return piece;
}

void applyStrike(ForgePiece& piece, StrikeEffect effect, float x, float amount, float reach) {
    ForgeProfile& p = piece.shape;
    if (p.first() < 0 || amount <= 0.0f) return;
    reach = std::max(reach, 0.5f);
    const auto at = [&](int i) { return (static_cast<float>(i) + 0.5f - x) / reach; };
    Columns width{};
    width.fill(1.0f);
    switch (effect) {
        case StrikeEffect::None: return;
        case StrikeEffect::Draw:
            for (int i = 0; i < N; ++i) width[static_cast<std::size_t>(i)] = 1.0f + amount * bump(at(i));
            stretch(p, width, x);
            return;
        case StrikeEffect::Upset:
            for (int i = 0; i < N; ++i) width[static_cast<std::size_t>(i)] = 1.0f / (1.0f + amount * bump(at(i)));
            stretch(p, width, x);
            return;
        case StrikeEffect::Point: {
            // The taper runs `reach` columns in from the nearer end, strongest at the tip;
            // where it starts stays put, so the tip grows out.
            const int f = p.first(), l = p.last();
            const bool right = x >= p.middle();
            const int span = std::max(1, static_cast<int>(std::lround(reach)));
            for (int k = 0; k < span; ++k) {
                const int col = right ? l - k : f + k;
                if (col < 0 || col >= N) continue;
                const float d = (static_cast<float>(span - k) - 0.5f) / static_cast<float>(span);  // 1 at the tip
                width[static_cast<std::size_t>(col)] = 1.0f + amount * 2.0f * d * d;
            }
            const float anchor = right ? static_cast<float>(std::max(f, l - span + 1)) : static_cast<float>(std::min(l + 1, f + span));
            stretch(p, width, anchor);
            return;
        }
        case StrikeEffect::Bend: {
            const bool right = x >= p.middle();
            for (int i = 0; i < N; ++i) {
                const float d = right ? static_cast<float>(i) + 0.5f - x : x - static_cast<float>(i) - 0.5f;
                if (d > 0.0f) p.center[static_cast<std::size_t>(i)] += amount * 0.22f * d;
            }
            clampCenters(p);
            return;
        }
        case StrikeEffect::Fold: fold(piece); return;
        case StrikeEffect::Bevel:
        case StrikeEffect::Pack:
            for (int i = 0; i < N; ++i) {
                const auto c = static_cast<std::size_t>(i);
                if (p.thick[c] <= 0.0f) continue;
                const float b = bump(at(i));
                p.edge[c] = std::min(1.0f, p.edge[c] + amount * (effect == StrikeEffect::Bevel ? 0.6f : 0.3f) * b);
                if (effect == StrikeEffect::Bevel) p.thick[c] *= 1.0f - 0.05f * std::min(amount, 2.0f) * b;
            }
            return;
    }
}

float shapeFit(const ForgeProfile& piece, const ForgeProfile& target, int* shift) {
    float best = 0.0f;
    int bestShift = 0;
    const auto span = [](const ForgeProfile& p, int c, float& top, float& bottom) {
        const auto i = static_cast<std::size_t>(c);
        if (c < 0 || c >= N || p.thick[i] < kMinThick) return false;
        top = p.center[i] - p.thick[i] * 0.5f;
        bottom = p.center[i] + p.thick[i] * 0.5f;
        return true;
    };
    for (int s = -N / 2; s <= N / 2; ++s) {
        float inter = 0.0f, uni = 0.0f, edges = 0.0f;
        int edgeColumns = 0;
        for (int i = 0; i < N; ++i) {
            float pt = 0, pb = 0, tt = 0, tb = 0;
            const bool hasP = span(piece, i, pt, pb);
            const bool hasT = span(target, i - s, tt, tb);
            if (!hasP && !hasT) continue;
            const float lp = hasP ? pb - pt : 0.0f, lt = hasT ? tb - tt : 0.0f;
            const float overlap = hasP && hasT ? std::max(0.0f, std::min(pb, tb) - std::max(pt, tt)) : 0.0f;
            inter += overlap;
            uni += lp + lt - overlap;
            if (hasT && target.edge[static_cast<std::size_t>(i - s)] > 0.5f) {
                ++edgeColumns;
                if (hasP) edges += std::min(1.0f, piece.edge[static_cast<std::size_t>(i)]);
            }
        }
        if (uni <= 0.0f) continue;
        const float iou = inter / uni;
        const float fit = edgeColumns > 0 ? 0.8f * iou + 0.2f * edges / static_cast<float>(edgeColumns) : iou;
        if (fit > best + 1e-6f) {
            best = fit;
            bestShift = s;
        }
    }
    if (shift) *shift = bestShift;
    return best;
}

ForgedShape forgedShape(const ForgeProfile& p) {
    ForgedShape out;
    const int f = p.first(), l = p.last();
    if (f < 0) return out;
    const int length = l - f + 1;
    out.length = static_cast<std::uint8_t>(length);
    const float width = static_cast<float>(length) / static_cast<float>(kShapeColumns);
    const auto byte = [](float v) { return static_cast<std::uint8_t>(std::clamp(std::lround(v), 0L, 255L)); };
    for (int k = 0; k < kShapeColumns; ++k) {
        const float a = static_cast<float>(f) + width * static_cast<float>(k), b = a + width;
        float metal = 0.0f, center = 0.0f, edge = 0.0f;
        for (int j = std::max(f, static_cast<int>(std::floor(a))); j <= l && static_cast<float>(j) < b; ++j) {
            const float overlap = std::min(b, static_cast<float>(j + 1)) - std::max(a, static_cast<float>(j));
            if (overlap <= 0.0f) continue;
            const auto c = static_cast<std::size_t>(j);
            const float m = p.thick[c] * overlap;
            metal += m;
            center += m * p.center[c];
            edge += m * p.edge[c];
        }
        const auto o = static_cast<std::size_t>(k);
        out.thick[o] = byte(metal / width * kShapeUnit);
        out.center[o] = byte((metal > 1e-6f ? center / metal : static_cast<float>(kForgeRows) * 0.5f) * kShapeUnit);
        out.edge[o] = byte((metal > 1e-6f ? std::clamp(edge / metal, 0.0f, 1.0f) : 0.0f) * 255.0f);
    }
    return out;
}

}  // namespace rpg
