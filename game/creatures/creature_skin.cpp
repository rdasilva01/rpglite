#include "game/creatures/creature_skin.h"

#include <algorithm>
#include <cmath>
#include <functional>
#include <unordered_map>

#include "engine/core/sort.h"
#include "engine/gfx/iso_surface.h"
#include "engine/math/scalar.h"

namespace rpg {

using engine::Vec3;

namespace {

constexpr float kFar = 1.0e6f;
constexpr float kInkProbe = 0.03f;  // how far out the ink looks for skin across a hollow, meters

// The smooth minimum (polynomial): min(a, b) rounded over the band where they are within k.
float smin(float a, float b, float k) {
    if (k <= 0.0f) return std::min(a, b);
    const float h = std::max(k - std::fabs(a - b), 0.0f) / k;
    return std::min(a, b) - h * h * k * 0.25f;
}
float smax(float a, float b, float k) {
    return -smin(-a, -b, k);
}

// A yielding chain's distance, cut by a clear spot: outside the chain everywhere in the
// spot, and from a third of the way in so far outside that it no longer blends with what
// lies under it (the skin there is just what's under, with no fillet creeping over it).
float cutAway(float d, const SkinClear& clear, Vec3 p, float blend, float cell) {
    const float depth = clear.depth(p);
    return smax(d, depth, cell) + blend * std::clamp(depth / (0.3f * clear.radius), 0.0f, 1.0f);
}

float hermite(float p0, float m0, float p1, float m1, float t) {
    const float t2 = t * t, t3 = t2 * t;
    return (2.0f * t3 - 3.0f * t2 + 1.0f) * p0 + (t3 - 2.0f * t2 + t) * m0 + (3.0f * t2 - 2.0f * t3) * p1 + (t3 - t2) * m1;
}
// A joint's slope for a section measure that never overshoots its neighbours.
float tangent(float before, float at, float after) {
    const float a = at - before, b = after - at;
    if (a * b <= 0.0f) return 0.0f;
    const float limit = 3.0f * std::min(std::fabs(a), std::fabs(b));
    return std::clamp(0.5f * (a + b), -limit, limit);
}

bool inside(Vec3 p, Vec3 lo, Vec3 hi) {
    return p.x >= lo.x && p.x <= hi.x && p.y >= lo.y && p.y <= hi.y && p.z >= lo.z && p.z <= hi.z;
}
Vec3 mirrored(Vec3 p) {
    return {-p.x, p.y, p.z};
}
Vec3 minOf(Vec3 a, Vec3 b) {
    return {std::min(a.x, b.x), std::min(a.y, b.y), std::min(a.z, b.z)};
}
Vec3 maxOf(Vec3 a, Vec3 b) {
    return {std::max(a.x, b.x), std::max(a.y, b.y), std::max(a.z, b.z)};
}

// The half mesh while it's cut and painted.
struct Work {
    std::vector<Vec3> pos, nrm;
    std::vector<std::uint32_t> tri;
    std::vector<int> label;  // per triangle
};

// Splits every edge of the wanted triangles that `g` changes sign along (g per vertex; a
// crossing within 3% of a vertex goes through the vertex instead), then every triangle
// that has a split edge, wanted or not, so the mesh stays watertight. `made(v, a, b, t)`
// is told of each new vertex v, t of the way from a to b; it must extend g's source.
void cut(Work& w, const std::function<float(std::uint32_t)>& g, const std::function<bool(std::size_t)>& wants,
         const std::function<void(std::uint32_t, std::uint32_t, std::uint32_t, float)>& made) {
    std::unordered_map<std::uint64_t, std::uint32_t> split;
    const auto key = [](std::uint32_t a, std::uint32_t b) {
        if (a > b) std::swap(a, b);
        return (static_cast<std::uint64_t>(a) << 32) | b;
    };
    const std::size_t triangles = w.tri.size() / 3;
    for (std::size_t t = 0; t < triangles; ++t) {
        if (!wants(t)) continue;
        for (int e = 0; e < 3; ++e) {
            std::uint32_t a = w.tri[t * 3 + static_cast<std::size_t>(e)];
            std::uint32_t b = w.tri[t * 3 + static_cast<std::size_t>((e + 1) % 3)];
            if (a > b) std::swap(a, b);
            const float ga = g(a), gb = g(b);
            if ((ga < 0.0f) == (gb < 0.0f)) continue;
            const float at = ga / (ga - gb);
            if (at < 0.03f || at > 0.97f || split.count(key(a, b))) continue;
            const auto v = static_cast<std::uint32_t>(w.pos.size());
            w.pos.push_back(lerp(w.pos[a], w.pos[b], at));
            w.nrm.push_back(normalize(lerp(w.nrm[a], w.nrm[b], at)));
            split.emplace(key(a, b), v);
            made(v, a, b, at);
        }
    }
    if (split.empty()) return;
    std::vector<std::uint32_t> tri;
    std::vector<int> label;
    tri.reserve(w.tri.size() + split.size() * 6);
    label.reserve(tri.capacity() / 3);
    const auto emit = [&](std::uint32_t a, std::uint32_t b, std::uint32_t c, int l) {
        tri.insert(tri.end(), {a, b, c});
        label.push_back(l);
    };
    const auto find = [&](std::uint32_t a, std::uint32_t b) -> std::int64_t {
        const auto it = split.find(key(a, b));
        return it == split.end() ? -1 : static_cast<std::int64_t>(it->second);
    };
    for (std::size_t t = 0; t < triangles; ++t) {
        std::uint32_t v[3] = {w.tri[t * 3], w.tri[t * 3 + 1], w.tri[t * 3 + 2]};
        std::int64_t s[3] = {find(v[0], v[1]), find(v[1], v[2]), find(v[2], v[0])};
        const int l = w.label.empty() ? 0 : w.label[t];
        const int count = (s[0] >= 0) + (s[1] >= 0) + (s[2] >= 0);
        if (count == 0) {
            emit(v[0], v[1], v[2], l);
            continue;
        }
        // Turn the triangle so its split edges come first.
        int turn = 0;
        if (count == 1) turn = s[0] >= 0 ? 0 : s[1] >= 0 ? 1 : 2;
        if (count == 2) turn = s[2] < 0 ? 0 : s[0] < 0 ? 1 : 2;
        const std::uint32_t a = v[turn], b = v[(turn + 1) % 3], c = v[(turn + 2) % 3];
        const auto sab = static_cast<std::uint32_t>(s[turn]);
        if (count == 1) {
            emit(a, sab, c, l), emit(sab, b, c, l);
        } else if (count == 2) {
            const auto sbc = static_cast<std::uint32_t>(s[(turn + 1) % 3]);
            emit(sab, b, sbc, l), emit(a, sab, sbc, l), emit(a, sbc, c, l);
        } else {
            const auto sbc = static_cast<std::uint32_t>(s[(turn + 1) % 3]), sca = static_cast<std::uint32_t>(s[(turn + 2) % 3]);
            emit(a, sab, sca, l), emit(sab, b, sbc, l), emit(sca, sbc, c, l), emit(sab, sbc, sca, l);
        }
    }
    w.tri = std::move(tri);
    w.label = std::move(label);
}

}  // namespace

float CreatureSkin::distance(const Seg& s, Vec3 p) {
    const Vec3 q = p - s.a;
    const float z = dot(q, s.axis);
    const float t = std::clamp(z * s.invLen, 0.0f, 1.0f);
    // The section made round: a rounded cone in the space where it is a circle.
    const float r = s.ra + (s.rb - s.ra) * t;
    const float x = dot(q, s.side) * r / (s.wa + (s.wb - s.wa) * t);
    const float y = dot(q, s.up) * r / (s.ha + (s.hb - s.ha) * t);
    const float perp2 = x * x + y * y;
    const float rr = s.ra - s.rb, zb = z - s.len;
    if (s.slant <= 0.0f) return rr > 0.0f ? std::sqrt(perp2 + z * z) - s.ra : std::sqrt(perp2 + zb * zb) - s.rb;
    const float a2 = s.slant * s.slant;
    const float k = (rr > 0.0f ? 1.0f : rr < 0.0f ? -1.0f : 0.0f) * rr * rr * perp2;
    if ((zb > 0.0f ? a2 : -a2) * zb * zb > k) return std::sqrt(perp2 + zb * zb) - s.rb;
    if ((z > 0.0f ? a2 : -a2) * z * z < k) return std::sqrt(perp2 + z * z) - s.ra;
    return (std::sqrt(perp2) * s.slant + z * rr) * s.invLen - s.ra;
}

void CreatureSkin::probe(Vec3 p, Hit* out) const {
    p.x = std::fabs(p.x);
    for (std::size_t c = 0; c < sampled_.size(); ++c) {
        const Sampled& chain = sampled_[c];
        Hit hit;
        hit.d = kFar;
        const Seg* best = nullptr;
        const bool paired = chains_[c].paired;
        if (inside(p, chain.lo, chain.hi) || (paired && inside(mirrored(p), chain.lo, chain.hi))) {
            for (const Seg& s : chain.segs) {
                if (inside(p, s.lo, s.hi)) {
                    const float d = distance(s, p);
                    if (d < hit.d) hit.d = d, best = &s, hit.mirrored = false;
                }
                if (paired && s.lo.x < 0.0f && inside(mirrored(p), s.lo, s.hi)) {
                    const float d = distance(s, mirrored(p));
                    if (d < hit.d) hit.d = d, best = &s, hit.mirrored = true;
                }
            }
        }
        if (best && chains_[c].yields) {
            for (const SkinClear& clear : clear_) hit.d = cutAway(hit.d, clear, p, chains_[c].blend, cell_);
        }
        if (best) {
            const Vec3 q = (hit.mirrored ? mirrored(p) : p) - best->a;
            const float along = dot(q, best->axis);
            const float t = std::clamp(along * best->invLen, 0.0f, 1.0f);
            hit.u = best->ua + (best->ub - best->ua) * t;
            hit.over = along - t * best->len;
            const float w = best->wa + (best->wb - best->wa) * t, h = best->ha + (best->hb - best->ha) * t;
            hit.theta = std::fabs(std::atan2(dot(q, best->side) / w, dot(q, best->up) / h));
        }
        out[c] = hit;
    }
}

float CreatureSkin::combine(const Hit* hits, float y) const {
    float d = kFar;
    for (std::size_t c = 0; c < chains_.size(); ++c) d = smin(d, hits[c].d, chains_[c].blend);
    return smax(d, -y, cell_);
}

float CreatureSkin::value(Vec3 p) const {
    std::vector<Hit> hits(chains_.size());
    probe(p, hits.data());
    return combine(hits.data(), p.y);
}

Vec3 CreatureSkin::normal(Vec3 at) const {
    const float h = 0.5f * cell_;
    const Vec3 n{value(at + Vec3{h, 0.0f, 0.0f}) - value(at - Vec3{h, 0.0f, 0.0f}),
                 value(at + Vec3{0.0f, h, 0.0f}) - value(at - Vec3{0.0f, h, 0.0f}),
                 value(at + Vec3{0.0f, 0.0f, h}) - value(at - Vec3{0.0f, 0.0f, h})};
    const float len = length(n);
    return len > 1e-9f ? n / len : Vec3{0.0f, 1.0f, 0.0f};
}

Vec3 CreatureSkin::surface(Vec3 from, Vec3 direction, float reach) const {
    direction = normalize(direction);
    if (value(from) >= 0.0f) return from;
    float inside = 0.0f, outside = -1.0f;
    for (float t = cell_; t < reach; t += cell_) {
        if (value(from + direction * t) >= 0.0f) {
            outside = t;
            break;
        }
        inside = t;
    }
    if (outside < 0.0f) return from + direction * inside;
    for (int i = 0; i < 12; ++i) {
        const float mid = 0.5f * (inside + outside);
        (value(from + direction * mid) < 0.0f ? inside : outside) = mid;
    }
    return from + direction * (0.5f * (inside + outside));
}

Vec3 CreatureSkin::project(Vec3 p) const {
    for (int i = 0; i < 7; ++i) {
        const float d = value(p);
        if (std::fabs(d) < 2e-4f || std::fabs(d) > 0.5f * kFar) break;
        p -= normal(p) * d;
    }
    return p;
}

engine::SkinWeights CreatureSkin::weightsOf(const Hit* hits) const {
    // The nearest chain, and the next one where they melt together.
    int first = 0, second = -1;
    for (int c = 1; c < static_cast<int>(chains_.size()); ++c) {
        if (hits[c].d < hits[first].d) {
            second = first, first = c;
        } else if (second < 0 || hits[c].d < hits[second].d) {
            second = c;
        }
    }
    struct Share {
        int bone;
        float weight;
    };
    Share shares[4];
    int count = 0;
    const auto add = [&](int bone, float weight) {
        if (weight <= 0.0f || bone < 0) return;
        for (int i = 0; i < count; ++i) {
            if (shares[i].bone == bone) {
                shares[i].weight += weight;
                return;
            }
        }
        shares[count++] = {bone, weight};
    };
    const auto along = [&](int c, float weight) {
        const SkinChain& chain = chains_[static_cast<std::size_t>(c)];
        const Hit& hit = hits[c];
        const int spans = static_cast<int>(chain.bones.size());
        if (spans == 0) return;
        const auto bone = [&](int span) {
            const int b = chain.bones[static_cast<std::size_t>(std::clamp(span, 0, spans - 1))];
            return hit.mirrored && b >= 0 && b < static_cast<int>(mirrorBone_.size()) ? mirrorBone_[static_cast<std::size_t>(b)] : b;
        };
        const int span = std::clamp(static_cast<int>(std::floor(hit.u)), 0, spans - 1);
        const float f = hit.u - static_cast<float>(span), grip = std::max(chain.grip, 1e-3f);
        float next = 0.0f;  // the neighbouring bone's share
        int other = span;
        if (f > 1.0f - grip && span + 1 < spans) {
            const float t = (f - (1.0f - grip)) / (2.0f * grip);
            next = t * t * (3.0f - 2.0f * t), other = span + 1;
        } else if (f < grip && span > 0) {
            const float t = (f + grip) / (2.0f * grip);
            next = 1.0f - t * t * (3.0f - 2.0f * t), other = span - 1;
        }
        add(bone(span), weight * (1.0f - next));
        add(bone(other), weight * next);
    };
    float share = 0.0f;
    if (second >= 0) {
        const float band = 1.5f * std::max(chains_[static_cast<std::size_t>(first)].blend,
                                            chains_[static_cast<std::size_t>(second)].blend);
        if (band > 0.0f) share = 0.5f * std::clamp(1.0f - (hits[second].d - hits[first].d) / band, 0.0f, 1.0f);
    }
    along(first, 1.0f - share);
    if (share > 0.0f) along(second, share);
    engine::sortFew(shares, shares + count, [](const Share& a, const Share& b) { return a.weight > b.weight; });
    engine::SkinWeights out;
    if (count == 0) return out;
    out.bone = shares[0].bone;
    if (count > 1) {
        out.bone2 = shares[1].bone;
        out.weight = shares[1].weight / (shares[0].weight + shares[1].weight);
    }
    return out;
}

engine::SkinWeights CreatureSkin::weights(Vec3 p) const {
    std::vector<Hit> hits(chains_.size());
    const bool left = p.x < 0.0f;
    probe(p, hits.data());
    engine::SkinWeights w = weightsOf(hits.data());
    const auto twin = [&](int b) {
        return left && b >= 0 && b < static_cast<int>(mirrorBone_.size()) ? mirrorBone_[static_cast<std::size_t>(b)] : b;
    };
    w.bone = twin(w.bone), w.bone2 = twin(w.bone2);
    if (flap_.bone >= 0 && flap_.under(p) && w.bone == flap_.base && (w.bone2 < 0 || w.bone2 == flap_.base || w.weight <= 0.0f)) {
        const auto chain = static_cast<std::size_t>(flap_.chain);
        bool nearest = chain < hits.size();
        for (std::size_t o = 0; nearest && o < hits.size(); ++o) nearest = hits[o].d >= hits[chain].d;
        const float share = nearest ? flap_.weight(p, hits[chain].u) : 0.0f;
        if (share > 0.0f) w.bone2 = flap_.bone, w.weight = share;
    }
    return w;
}

int CreatureSkin::chainAt(Vec3 p, float* along) const {
    std::vector<Hit> hits(chains_.size());
    probe(p, hits.data());
    int best = 0;
    for (int c = 1; c < static_cast<int>(hits.size()); ++c) {
        if (hits[static_cast<std::size_t>(c)].d < hits[static_cast<std::size_t>(best)].d) best = c;
    }
    if (along) *along = hits.empty() ? 0.0f : hits[static_cast<std::size_t>(best)].u;
    return best;
}

void CreatureSkin::build(std::vector<SkinChain> chains, std::span<const SkinPaint> paints, std::span<const int> mirrorBone,
                         float detail) {
    shape(std::move(chains), mirrorBone, detail);
    finish(paints, {});
}

void CreatureSkin::shape(std::vector<SkinChain> chains, std::span<const int> mirrorBone, float detail,
                         std::span<const SkinClear> clear, const SkinFlap& flap) {
    chains_ = std::move(chains);
    mirrorBone_.assign(mirrorBone.begin(), mirrorBone.end());
    clear_.assign(clear.begin(), clear.end());
    flap_ = flap;
    sampled_.clear();
    mesh.clear();
    stats = {};
    const std::size_t count = chains_.size();
    if (count == 0) return;

    // The cell: sized so the skin comes out at about `detail` vertices (a closed surface of
    // area A meshes into about 2 A / cell^2 of them), a little finer for thin parts.
    Vec3 lo{kFar, kFar, kFar}, hi{-kFar, -kFar, -kFar};
    float thin = kFar, blend = 0.0f, area = 0.0f;
    for (const SkinChain& c : chains_) {
        blend = std::max(blend, c.blend);
        float own = 0.0f;
        for (std::size_t i = 0; i < c.joints.size(); ++i) {
            const SkinJoint& j = c.joints[i];
            const float r = std::max(j.w, j.h);
            lo = minOf(lo, j.at - Vec3{r, r, r}), hi = maxOf(hi, j.at + Vec3{r, r, r});
            thin = std::min(thin, std::min(j.w, j.h));
            const float round = std::sqrt(0.5f * (j.w * j.w + j.h * j.h));
            if (i == 0) own += 6.2832f * round * round;  // an end's half ball
            if (i + 1 == c.joints.size()) own += 6.2832f * round * round;
            if (i + 1 < c.joints.size()) {
                const SkinJoint& k = c.joints[i + 1];
                own += 3.1416f * (round + std::sqrt(0.5f * (k.w * k.w + k.h * k.h))) * length(k.at - j.at);
            }
        }
        area += c.paired ? 2.0f * own : own;
    }
    lo.y = std::max(lo.y, 0.0f);
    const float longest = std::max({hi.z - lo.z, hi.y - lo.y, 2.0f * hi.x, 0.05f});
    cell_ = std::clamp(std::sqrt(2.0f * area / std::max(detail, 200.0f)), longest / 160.0f, longest / 12.0f);
    if (0.8f * thin < cell_) cell_ = std::max(0.8f * thin, cell_ / 1.25f);
    float least = 0.0f, pad = 0.0f;

    // Every chain as a row of rounded cones along its curve.
    const auto sampleChains = [&] {
    sampled_.clear();
    least = 0.85f * cell_, pad = blend + 2.5f * cell_;
    for (const SkinChain& c : chains_) {
        Sampled out;
        out.lo = {kFar, kFar, kFar}, out.hi = {-kFar, -kFar, -kFar};
        const int n = static_cast<int>(c.joints.size());
        const auto joint = [&](int i) {
            if (i < 0) return c.joints[0].at * 2.0f - c.joints[static_cast<std::size_t>(std::min(1, n - 1))].at;
            if (i >= n) return c.joints[static_cast<std::size_t>(n - 1)].at * 2.0f - c.joints[static_cast<std::size_t>(std::max(n - 2, 0))].at;
            return c.joints[static_cast<std::size_t>(i)].at;
        };
        const auto width = [&](int i) { return std::max(c.joints[static_cast<std::size_t>(std::clamp(i, 0, n - 1))].w, least); };
        const auto height = [&](int i) { return std::max(c.joints[static_cast<std::size_t>(std::clamp(i, 0, n - 1))].h, least); };
        // (A chain's section levels off toward its two ends: its round ends then carry on
        // from it without a crease, however short the chain is for what its section changes
        // by: a blob of one short bone.)
        const auto slope = [&](const std::function<float(int)>& f, int i) {
            return i <= 0 || i >= n - 1 ? 0.0f : tangent(f(i - 1), f(i), f(i + 1));
        };
        const auto add = [&](Vec3 a, Vec3 b, float wa, float ha, float wb, float hb, float ua, float ub) {
            Seg s;
            s.a = a;
            s.len = length(b - a);
            if (s.len < 1e-6f) {
                s.len = 1e-6f;
                s.axis = normalize(cross(c.side, Vec3{0.0f, 1.0f, 0.0f}));
                if (dot(s.axis, s.axis) < 0.5f) s.axis = {0.0f, 0.0f, -1.0f};
            } else {
                s.axis = (b - a) / s.len;
            }
            s.invLen = 1.0f / s.len;
            s.side = c.side - s.axis * dot(c.side, s.axis);
            if (dot(s.side, s.side) < 1e-6f) s.side = cross(s.axis, Vec3{0.0f, 1.0f, 0.0f});
            if (dot(s.side, s.side) < 1e-6f) s.side = {1.0f, 0.0f, 0.0f};
            s.side = normalize(s.side);
            s.up = cross(s.side, s.axis);
            s.wa = wa, s.ha = ha, s.wb = wb, s.hb = hb;
            s.ra = std::min(wa, ha), s.rb = std::min(wb, hb);
            const float rr = s.ra - s.rb, a2 = s.len * s.len - rr * rr;
            s.slant = a2 > 1e-12f ? std::sqrt(a2) : 0.0f;
            s.ua = ua, s.ub = ub;
            const float ea = std::max(wa, ha) + pad, eb = std::max(wb, hb) + pad;
            s.lo = minOf(a - Vec3{ea, ea, ea}, b - Vec3{eb, eb, eb});
            s.hi = maxOf(a + Vec3{ea, ea, ea}, b + Vec3{eb, eb, eb});
            out.lo = minOf(out.lo, s.lo), out.hi = maxOf(out.hi, s.hi);
            out.segs.push_back(s);
        };
        out.arc.assign(static_cast<std::size_t>(n), 0.0f);
        float girth = 0.0f;
        for (int i = 0; i < n; ++i) girth += 0.5f * (width(i) + height(i));
        out.girth = girth / static_cast<float>(n);
        if (n == 1) {
            add(c.joints[0].at, c.joints[0].at, width(0), height(0), width(0), height(0), 0.0f, 0.0f);
        }
        for (int i = 0; i + 1 < n; ++i) {
            const Vec3 p0 = joint(i - 1), p1 = joint(i), p2 = joint(i + 1), p3 = joint(i + 2);
            const auto at = [&](float t) {
                const Vec3 curve = (p1 * 2.0f + (p2 - p0) * t + (p0 * 2.0f - p1 * 5.0f + p2 * 4.0f - p3) * (t * t) +
                                    (p1 * 3.0f - p0 - p2 * 3.0f + p3) * (t * t * t)) * 0.5f;
                return lerp(lerp(p1, p2, t), curve, c.smooth);
            };
            const float span = length(p2 - p1), round = std::min({width(i), height(i), width(i + 1), height(i + 1)});
            const int steps = std::clamp(static_cast<int>(span / std::max(0.7f * round, 1e-4f)) + 2, 3, 6);
            const float mw0 = slope(width, i), mw1 = slope(width, i + 1), mh0 = slope(height, i), mh1 = slope(height, i + 1);
            Vec3 a = p1;
            float wa = width(i), ha = height(i), walked = 0.0f;
            for (int s = 1; s <= steps; ++s) {
                const float t = static_cast<float>(s) / static_cast<float>(steps);
                const Vec3 b = s == steps ? p2 : at(t);
                const float wb = std::max(hermite(width(i), mw0, width(i + 1), mw1, t), least);
                const float hb = std::max(hermite(height(i), mh0, height(i + 1), mh1, t), least);
                const float ia = static_cast<float>(i);
                add(a, b, wa, ha, wb, hb, ia + static_cast<float>(s - 1) / static_cast<float>(steps), ia + t);
                walked += length(b - a);
                a = b, wa = wb, ha = hb;
            }
            out.arc[static_cast<std::size_t>(i + 1)] = out.arc[static_cast<std::size_t>(i)] + walked;
        }
        sampled_.push_back(std::move(out));
    }
    };
    sampleChains();

    // The field itself, on the mesher's grid. Chains run through each other (a leg's root in
    // the body, a fleece round the torso) and lumpy skins have more of it than their chains'
    // sizes say, so the estimate above can be well off: count the cells the skin passes
    // through (the mesher makes a vertex in each on this half; the lines cut between chains
    // and paints, and the vertices doubled along them, add a quarter or so), and where that is
    // far from `detail`, size the cell again and sample once more.
    for (int pass = 0; pass < 2; ++pass) {
        grid_ = field(cell_, &stats.samples);
        int crossed = 0;
        for (int k = 0; k + 1 < grid_.nz; ++k) {
            for (int j = 0; j + 1 < grid_.ny; ++j) {
                for (int i = 0; i + 1 < grid_.nx; ++i) {
                    int inside = 0;
                    for (int corner = 0; corner < 8; ++corner) {
                        inside += grid_.values[grid_.index(i + (corner & 1), j + ((corner >> 1) & 1), k + (corner >> 2))] < 0.0f;
                    }
                    crossed += inside > 0 && inside < 8;
                }
            }
        }
        const float expected = 2.6f * static_cast<float>(crossed), wanted = std::max(detail, 200.0f);
        if (pass == 1 || (expected > 0.8f * wanted && expected < 1.25f * wanted)) break;
        const float better = std::clamp(cell_ * std::sqrt(expected / wanted), longest / 160.0f, longest / 12.0f);
        if (std::fabs(better - cell_) < 0.04f * cell_) break;
        cell_ = better;
        sampleChains();
    }
}

// The field on the right half of a grid of `cell` round all of it.
engine::FieldGrid CreatureSkin::field(float cell, int* samples) const {
    const std::size_t count = chains_.size();
    int taken = 0;
    // The field on the right half of a grid round all of it.
    Vec3 glo{kFar, kFar, kFar}, ghi{-kFar, -kFar, -kFar};
    for (std::size_t c = 0; c < count; ++c) {
        glo = minOf(glo, sampled_[c].lo), ghi = maxOf(ghi, sampled_[c].hi);
        if (chains_[c].paired) ghi.x = std::max(ghi.x, -sampled_[c].lo.x);
    }
    glo.y = std::max(glo.y, -2.5f * cell);
    engine::FieldGrid grid;
    grid.cell = cell;
    grid.origin = {0.5f * cell, glo.y, glo.z};
    grid.resize(std::max(2, static_cast<int>(std::ceil(ghi.x / cell)) + 1),
                std::max(2, static_cast<int>(std::ceil((ghi.y - glo.y) / cell)) + 1),
                std::max(2, static_cast<int>(std::ceil((ghi.z - glo.z) / cell)) + 1), kFar);
    std::vector<float> scratch(grid.values.size(), kFar);
    struct Box {
        int i0, i1, j0, j1, k0, k1;
    };
    const auto boxOf = [&](Vec3 blo, Vec3 bhi) {
        Box b;
        b.i0 = std::max(0, static_cast<int>(std::floor((blo.x - grid.origin.x) / cell)));
        b.i1 = std::min(grid.nx - 1, static_cast<int>(std::ceil((bhi.x - grid.origin.x) / cell)));
        b.j0 = std::max(0, static_cast<int>(std::floor((blo.y - grid.origin.y) / cell)));
        b.j1 = std::min(grid.ny - 1, static_cast<int>(std::ceil((bhi.y - grid.origin.y) / cell)));
        b.k0 = std::max(0, static_cast<int>(std::floor((blo.z - grid.origin.z) / cell)));
        b.k1 = std::min(grid.nz - 1, static_cast<int>(std::ceil((bhi.z - grid.origin.z) / cell)));
        return b;
    };
    for (std::size_t c = 0; c < count; ++c) {
        const Sampled& chain = sampled_[c];
        const bool paired = chains_[c].paired;
        Vec3 clo = chain.lo, chi = chain.hi;
        if (paired) chi.x = std::max(chi.x, -clo.x);
        const Box all = boxOf(clo, chi);
        for (int k = all.k0; k <= all.k1; ++k) {
            for (int j = all.j0; j <= all.j1; ++j) {
                std::fill_n(scratch.begin() + static_cast<std::ptrdiff_t>(grid.index(all.i0, j, k)),
                            std::max(0, all.i1 - all.i0 + 1), kFar);
            }
        }
        for (const Seg& s : chain.segs) {
            for (int side = 0; side < (paired && s.lo.x < 0.0f ? 2 : 1); ++side) {
                const Box b = side == 0 ? boxOf(s.lo, s.hi) : boxOf({-s.hi.x, s.lo.y, s.lo.z}, {-s.lo.x, s.hi.y, s.hi.z});
                for (int k = b.k0; k <= b.k1; ++k) {
                    for (int j = b.j0; j <= b.j1; ++j) {
                        float* row = &scratch[grid.index(0, j, k)];
                        for (int i = b.i0; i <= b.i1; ++i) {
                            Vec3 p = grid.point(i, j, k);
                            if (side == 1) p.x = -p.x;
                            row[i] = std::min(row[i], distance(s, p));
                            ++taken;
                        }
                    }
                }
            }
        }
        // A chain that yields is cut away inside the clear spots.
        for (const SkinClear& clear : chains_[c].yields ? std::span<const SkinClear>(clear_) : std::span<const SkinClear>()) {
            const Vec3 reach{clear.radius + cell_, clear.radius + cell_, clear.radius + cell_};
            const Vec3 low{std::min(clear.at.x, clear.to.x), std::min(clear.at.y, clear.to.y), std::min(clear.at.z, clear.to.z)};
            const Vec3 high{std::max(clear.at.x, clear.to.x), std::max(clear.at.y, clear.to.y), std::max(clear.at.z, clear.to.z)};
            const Box b = boxOf(low - reach, high + reach);
            for (int k = std::max(b.k0, all.k0); k <= std::min(b.k1, all.k1); ++k) {
                for (int j = std::max(b.j0, all.j0); j <= std::min(b.j1, all.j1); ++j) {
                    for (int i = std::max(b.i0, all.i0); i <= std::min(b.i1, all.i1); ++i) {
                        float& d = scratch[grid.index(i, j, k)];
                        if (d < kFar) d = cutAway(d, clear, grid.point(i, j, k), chains_[c].blend, cell_);
                    }
                }
            }
        }
        for (int k = all.k0; k <= all.k1; ++k) {
            for (int j = all.j0; j <= all.j1; ++j) {
                const std::size_t row = grid.index(0, j, k);
                for (int i = all.i0; i <= all.i1; ++i) {
                    const std::size_t at = row + static_cast<std::size_t>(i);
                    grid.values[at] = smin(grid.values[at], scratch[at], chains_[c].blend);
                }
            }
        }
    }
    for (int k = 0; k < grid.nz; ++k) {
        for (int j = 0; j < grid.ny; ++j) {
            const float y = grid.origin.y + static_cast<float>(j) * cell;
            if (y > 3.0f * cell_) break;
            for (int i = 0; i < grid.nx; ++i) grid.at(i, j, k) = smax(grid.at(i, j, k), -y, cell_);
        }
    }
    if (samples) *samples += taken;
    return grid;
}

void CreatureSkin::finish(std::span<const SkinPaint> paints, std::span<const SkinMark> marks) {
    mesh.clear();
    const std::size_t count = chains_.size();
    if (count == 0) return;

    const engine::FieldGrid& grid = grid_;

    // The right half's mesh, and what every vertex is nearest to.
    engine::IsoMesh iso = engine::surfaceNets(grid, true);
    Work work;
    work.pos = std::move(iso.positions), work.nrm = std::move(iso.normals), work.tri = std::move(iso.indices);
    work.label.assign(work.tri.size() / 3, 0);
    std::vector<Hit> hits(work.pos.size() * count);
    for (std::size_t v = 0; v < work.pos.size(); ++v) probe(work.pos[v], &hits[v * count]);
    const auto made = [&](std::uint32_t v, std::uint32_t, std::uint32_t, float) {
        hits.resize((static_cast<std::size_t>(v) + 1) * count);
        probe(work.pos[v], &hits[static_cast<std::size_t>(v) * count]);
    };
    const auto hit = [&](std::uint32_t v, std::size_t c) -> const Hit& { return hits[static_cast<std::size_t>(v) * count + c]; };

    // Whose skin a chain's is: its own, or the chain it's a part of.
    std::vector<std::size_t> owner(count);
    for (std::size_t c = 0; c < count; ++c) {
        const int of = chains_[c].partOf;
        owner[c] = of >= 0 && static_cast<std::size_t>(of) < c ? owner[static_cast<std::size_t>(of)] : c;
    }
    // A clean line where one chain's skin ends and another's begins, then every triangle
    // belongs to the chain it's nearest.
    for (std::size_t c = 1; c < count; ++c) {
        if (owner[c] != c) continue;
        cut(work,
            [&](std::uint32_t v) {
                float mine = kFar, other = kFar;
                for (std::size_t o = 0; o < count; ++o) {
                    float& least = owner[o] == c ? mine : other;
                    least = std::min(least, hit(v, o).d);
                }
                return mine - other;
            },
            [](std::size_t) { return true; }, made);
    }
    for (std::size_t t = 0; t < work.label.size(); ++t) {
        float best = kFar * 4.0f;
        for (std::size_t c = 0; c < count; ++c) {
            const float d = hit(work.tri[t * 3], c).d + hit(work.tri[t * 3 + 1], c).d + hit(work.tri[t * 3 + 2], c).d;
            if (d < best) best = d, work.label[t] = static_cast<int>(owner[c]);
        }
    }
    // Clean lines where a chain's paint changes: along it, and round to its underside.
    const auto along = [&](std::size_t t, std::size_t c) {
        return (hit(work.tri[t * 3], c).u + hit(work.tri[t * 3 + 1], c).u + hit(work.tri[t * 3 + 2], c).u) / 3.0f;
    };
    const auto zoneAt = [&](std::size_t c, float u) {
        const std::vector<SkinZone>& zones = chains_[c].zones;
        int z = -1;
        for (int i = 0; i < static_cast<int>(zones.size()); ++i) {
            if (i == 0 || u >= zones[static_cast<std::size_t>(i)].from) z = i;
        }
        return z;
    };
    for (std::size_t c = 0; c < count; ++c) {
        const std::vector<SkinZone>& zones = chains_[c].zones;
        for (std::size_t z = 1; z < zones.size(); ++z) {
            cut(work, [&](std::uint32_t v) { return hit(v, c).u - zones[z].from; },
                [&](std::size_t t) { return work.label[t] == static_cast<int>(c); }, made);
        }
        bool bellies = false;
        for (const SkinZone& z : zones) bellies = bellies || (z.belly >= 0 && z.belly != z.paint);
        if (!bellies) continue;
        cut(work, [&](std::uint32_t v) { return hit(v, c).theta - chains_[c].belly; },
            [&](std::size_t t) {
                if (work.label[t] != static_cast<int>(c)) return false;
                const int z = zoneAt(c, along(t, c));
                return z >= 0 && zones[static_cast<std::size_t>(z)].belly >= 0;
            },
            made);
    }

    // Clean lines round the marks. The half mesh stands for both sides, so it's cut where a
    // mark's edge runs on the right and where it runs on the left (the mark seen in the mirror).
    struct MarkFrame {
        Vec3 at, x, y, n;  // x, y and n already divided by their half extents
        float reach = 0.0f;
    };
    std::vector<MarkFrame> frames;
    frames.reserve(marks.size());
    for (const SkinMark& m : marks) {
        MarkFrame f;
        const float a = std::max(length(m.x), 1e-5f), b = std::max(length(m.y), 1e-5f), d = std::max(m.depth, 1e-5f);
        f.at = m.at;
        f.x = m.x / (a * a), f.y = m.y / (b * b);
        f.n = normalize(cross(m.x, m.y)) / d;
        f.reach = std::sqrt(a * a + b * b + d * d);
        frames.push_back(f);
    }
    const auto inMark = [&](std::size_t m, Vec3 p) {  // negative inside
        const MarkFrame& f = frames[m];
        const Vec3 q = p - f.at;
        const float qx = dot(q, f.x), qy = dot(q, f.y);
        return std::max(std::sqrt(qx * qx + qy * qy), std::fabs(dot(q, f.n))) - 1.0f;
    };
    for (std::size_t m = 0; m < marks.size(); ++m) {
        const auto wants = [&](std::size_t t) { return marks[m].chain < 0 || work.label[t] == marks[m].chain; };
        if (frames[m].at.x + frames[m].reach > 0.0f) {
            cut(work, [&](std::uint32_t v) { return inMark(m, work.pos[v]); }, wants, made);
        }
        if (frames[m].at.x - frames[m].reach < 0.0f) {
            cut(work, [&](std::uint32_t v) { return inMark(m, mirrored(work.pos[v])); }, wants, made);
        }
    }
    // The flap: a clean cut along its plane from the hinge forward; the chain's triangles
    // under it there are the flap's (they get vertices of their own below).
    std::vector<std::uint8_t> flapped(work.label.size(), 0);
    const bool flaps = flap_.bone >= 0 && static_cast<std::size_t>(flap_.chain) < count;
    const auto middleOf = [&](std::size_t t) {
        return (work.pos[work.tri[t * 3]] + work.pos[work.tri[t * 3 + 1]] + work.pos[work.tri[t * 3 + 2]]) / 3.0f;
    };
    if (flaps) {
        const auto chain = static_cast<std::size_t>(flap_.chain);
        const auto ofFlap = [&](std::size_t t) {
            return work.label[t] == flap_.chain && dot(middleOf(t) - flap_.hinge, flap_.forward) > -2.5f * cell_ &&
                   along(t, chain) > flap_.from - 0.5f;
        };
        cut(work, [&](std::uint32_t v) { return dot(work.pos[v] - flap_.hinge, flap_.up); }, ofFlap, made);
        flapped.assign(work.label.size(), 0);
        for (std::size_t t = 0; t < work.label.size(); ++t) flapped[t] = ofFlap(t) && flap_.under(middleOf(t)) ? 1 : 0;
    }

    // The mark a triangle wears on a side (the last one that covers it), or -1.
    const auto markOf = [&](std::size_t t, bool left) {
        if (marks.empty()) return -1;
        Vec3 p = (work.pos[work.tri[t * 3]] + work.pos[work.tri[t * 3 + 1]] + work.pos[work.tri[t * 3 + 2]]) / 3.0f;
        if (left) p = mirrored(p);
        for (std::size_t m = marks.size(); m-- > 0;) {
            if ((marks[m].chain < 0 || work.label[t] == marks[m].chain) && inMark(m, p) < 0.0f) return marks[m].paint;
        }
        return -1;
    };

    // Normals come from the field's slope, which is no good where the skin is about a cell
    // thick (an ear, a fin: the slope there is taken across both of its faces). Where one
    // disagrees with the faces round its vertex, the faces' own normal stands in.
    {
        std::vector<Vec3> faces(work.pos.size(), Vec3{});
        for (std::size_t t = 0; t + 2 < work.tri.size(); t += 3) {
            const Vec3 a = work.pos[work.tri[t]], b = work.pos[work.tri[t + 1]], d = work.pos[work.tri[t + 2]];
            const Vec3 face = cross(b - a, d - a);  // twice its area: big faces count more
            for (int k = 0; k < 3; ++k) faces[work.tri[t + static_cast<std::size_t>(k)]] += face;
        }
        for (std::size_t v = 0; v < work.pos.size(); ++v) {
            Vec3 face = faces[v];
            if (work.pos[v].x == 0.0f) face.x = 0.0f;  // on the mirror plane the other half's faces mirror these
            const float len = length(face);
            if (len < 1e-12f) continue;
            face = face / len;
            if (dot(face, work.nrm[v]) < 0.5f) work.nrm[v] = face;
        }
    }

    // Vertices: one per place, chain and paint (texture coordinates belong to a chain); the
    // right half, then the left (the two share the vertices on the mirror plane, so they
    // can't part).
    std::vector<engine::SkinWeights> bound(work.pos.size());
    for (std::size_t v = 0; v < work.pos.size(); ++v) bound[v] = weightsOf(&hits[v * count]);
    // Ink: the outline is this skin pushed out along its normals, and in a hollow (under a
    // head on its neck, round a limb's root) the two sides' would cross and show as a stray
    // line along it. So it thins wherever the skin across the hollow is nearer than the line
    // is wide: the field a line's width out from a vertex, against that width.
    const auto fieldAt = [&](Vec3 p) {
        const float x = std::clamp((std::fabs(p.x) - grid.origin.x) / grid.cell, 0.0f, static_cast<float>(grid.nx - 1) - 1e-3f);
        const float y = std::clamp((p.y - grid.origin.y) / grid.cell, 0.0f, static_cast<float>(grid.ny - 1) - 1e-3f);
        const float z = std::clamp((p.z - grid.origin.z) / grid.cell, 0.0f, static_cast<float>(grid.nz - 1) - 1e-3f);
        const int i = static_cast<int>(x), j = static_cast<int>(y), k = static_cast<int>(z);
        const float fx = x - static_cast<float>(i), fy = y - static_cast<float>(j), fz = z - static_cast<float>(k);
        const auto row = [&](int jj, int kk) { return grid.at(i, jj, kk) + (grid.at(i + 1, jj, kk) - grid.at(i, jj, kk)) * fx; };
        const float low = row(j, k) + (row(j + 1, k) - row(j, k)) * fy, high = row(j, k + 1) + (row(j + 1, k + 1) - row(j, k + 1)) * fy;
        return low + (high - low) * fz;
    };
    std::vector<std::uint8_t> thinned(work.pos.size(), 0);
    for (std::size_t v = 0; v < work.pos.size(); ++v) {
        const float open = std::clamp((fieldAt(work.pos[v] + work.nrm[v] * kInkProbe) / kInkProbe - 0.3f) / 0.45f, 0.0f, 1.0f);
        thinned[v] = static_cast<std::uint8_t>((1.0f - open * open * (3.0f - 2.0f * open)) * 255.0f + 0.5f);
    }
    std::unordered_map<std::uint64_t, std::uint32_t> made2, madeLeft;
    const auto keyOf = [](std::uint32_t v, std::size_t c, int paint, bool flap) {
        return (static_cast<std::uint64_t>(v) << 24) | (static_cast<std::uint64_t>(c) << 12) | (flap ? 0x800u : 0u) |
               static_cast<std::uint64_t>(paint + 1);
    };
    const auto twin = [&](std::uint8_t b) {
        return b < mirrorBone_.size() ? static_cast<std::uint8_t>(mirrorBone_[b]) : b;
    };
    const auto vertex = [&](std::uint32_t v, std::size_t c, int paint, bool left, bool flap) {
        left = left && work.pos[v].x != 0.0f;
        std::unordered_map<std::uint64_t, std::uint32_t>& known = left ? madeLeft : made2;
        const std::uint64_t key = keyOf(v, c, paint, flap);
        const auto found = known.find(key);
        if (found != known.end()) return found->second;
        const SkinPaint look = paint >= 0 && paint < static_cast<int>(paints.size()) ? paints[static_cast<std::size_t>(paint)] : SkinPaint{};
        const Hit& h = hit(v, c);
        const Sampled& chain = sampled_[c];
        const int joints = static_cast<int>(chain.arc.size());
        const int span = std::clamp(static_cast<int>(std::floor(h.u)), 0, std::max(joints - 2, 0));
        const float next = chain.arc[static_cast<std::size_t>(std::min(span + 1, joints - 1))];
        // Along the chain, and on over a joint's round end (a skull much wider than its neck is
        // mostly that: without it the texture would be drawn out into rings round it).
        const float arc = chain.arc[static_cast<std::size_t>(span)] +
                          (next - chain.arc[static_cast<std::size_t>(span)]) * (h.u - static_cast<float>(span)) + h.over;
        engine::SkinnedVertex out;
        out.position = work.pos[v], out.normal = work.nrm[v];
        out.uv = {h.theta * chain.girth / look.tile, arc / look.tile};
        out.layer = static_cast<float>(look.layer);
        out.color = {look.color.r, look.color.g, look.color.b, thinned[v]};
        const engine::SkinWeights& w = bound[v];
        out.bone = static_cast<std::uint8_t>(std::max(w.bone, 0));
        out.bone2 = static_cast<std::uint8_t>(w.bone2 >= 0 ? w.bone2 : std::max(w.bone, 0));
        out.weight = static_cast<std::uint8_t>(std::clamp(w.bone2 >= 0 ? w.weight : 0.0f, 0.0f, 1.0f) * 255.0f + 0.5f);
        if (flap && out.bone == flap_.base && (out.bone2 == flap_.base || out.weight == 0)) {
            const float share = flap_.weight(work.pos[v], h.u);
            if (share > 0.0f) out.bone2 = static_cast<std::uint8_t>(flap_.bone), out.weight = static_cast<std::uint8_t>(share * 255.0f + 0.5f);
        }
        if (left) {
            out.position.x = -out.position.x, out.normal.x = -out.normal.x;
            out.bone = twin(out.bone), out.bone2 = twin(out.bone2);
        }
        const auto index = static_cast<std::uint32_t>(mesh.vertices.size());
        mesh.vertices.push_back(out);
        known.emplace(key, index);
        return index;
    };
    std::vector<int> base(work.label.size(), 0);  // every triangle's paint under the marks
    for (std::size_t t = 0; t < work.label.size(); ++t) {
        const auto c = static_cast<std::size_t>(work.label[t]);
        const int z = zoneAt(c, along(t, c));
        if (z < 0) continue;
        const SkinZone& zone = chains_[c].zones[static_cast<std::size_t>(z)];
        const float theta = (hit(work.tri[t * 3], c).theta + hit(work.tri[t * 3 + 1], c).theta + hit(work.tri[t * 3 + 2], c).theta) / 3.0f;
        base[t] = zone.belly >= 0 && theta > chains_[c].belly ? zone.belly : zone.paint;
        // (Ahead of a flap's hinge the underside's paint begins at the cut.)
        if (flaps && work.label[t] == flap_.chain && zone.belly >= 0 && dot(middleOf(t) - flap_.hinge, flap_.forward) > 0.0f &&
            along(t, c) > flap_.from) {
            base[t] = flapped[t] ? zone.belly : zone.paint;
        }
    }
    for (int side = 0; side < 2; ++side) {
        const bool left = side == 1;
        for (std::size_t t = 0; t < work.label.size(); ++t) {
            const auto c = static_cast<std::size_t>(work.label[t]);
            const int worn = markOf(t, left);
            const int paint = worn >= 0 ? worn : base[t];
            const bool flap = flapped[t] != 0;
            const std::uint32_t a = vertex(work.tri[t * 3], c, paint, left, flap), b = vertex(work.tri[t * 3 + 1], c, paint, left, flap),
                                d = vertex(work.tri[t * 3 + 2], c, paint, left, flap);
            if (left) {
                mesh.indices.insert(mesh.indices.end(), {a, d, b});  // a mirror turns the winding
            } else {
                mesh.indices.insert(mesh.indices.end(), {a, b, d});
            }
        }
    }
    stats.cell = cell_;
    stats.vertices = static_cast<int>(mesh.vertices.size());
    stats.triangles = static_cast<int>(mesh.indices.size() / 3);
}

}  // namespace rpg
