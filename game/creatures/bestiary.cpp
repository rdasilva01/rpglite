#include "game/creatures/bestiary.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "engine/gfx/mesh_data.h"
#include "engine/math/scalar.h"
#include "game/creatures/creature_aura.h"
#include "game/creatures/creature_genes.h"
#include "game/creatures/world_animals.h"
#include "game/palette.h"
#include "game/ui/hud.h"

namespace rpg {
namespace {

using engine::Mat4;
using engine::Vec3;

constexpr float kRowDepth = 3.9f;    // meters between rows
constexpr float kWorldRowDepth = 4.4f;  // a band of the world page writes a few lines under each animal
constexpr float kTitleRoom = 3.2f;   // meters left of the rows for their titles
constexpr float kFacing = engine::kPi + 0.75f;  // toward the camera, turned to show the side

struct Pick {
    Genome genome;
    std::uint64_t id = 0;
    std::string label;
    std::string sublabel;
    float room = 2.0f;  // the least width it stands in, meters (more where labels are long)
};
using PickRow = std::pair<std::string, std::vector<Pick>>;

// How tall a creature stands, at size 1: its bounds, or its wings where it carries them raised.
float standsTall(const CreatureShape& shape) {
    float top = shape.boundsMax.y;
    for (int k = 0; k < shape.limbCount; ++k) {
        const SkeletonLimb& l = shape.limbs[static_cast<std::size_t>(k)];
        if (l.kind != LimbKind::Wing || !l.membrane || l.carry <= 0.0f || l.segments < 3) continue;
        // (Held half open over the back, its fan reaches about the arm's length up.)
        top = std::max(top, l.joint[0].y + l.carry * 1.05f * (l.length[0] + l.length[1] + l.length[2]));
    }
    return top;
}

// An individual of a family as the wild would make it: the `index`-th member of a group
// living in a strain region.
Pick wildPick(const CreatureDb& db, int family, std::uint32_t seed, int regionX, int regionZ, int index, int element,
              WildNotes* notes = nullptr) {
    Pick p;
    // An id as spawning would give it: a cell inside the region, an attempt, a member.
    const int cell = static_cast<int>(kStrainRegion / kSpawnCell);
    p.id = creatureId(regionX * cell + (index / 12) % cell, regionZ * cell + (index / (12 * cell)), family % 5, index % 12);
    p.genome = wildGenome(db, family, seed, p.id, WildSpot{regionX, regionZ, element}, notes);
    return p;
}

// The elements the land may give a family somewhere: those with a habitat that the family
// doesn't refuse.
std::vector<int> landElements(const CreatureDb& db, const CreatureDef& def) {
    std::vector<int> out;
    for (std::size_t e = 1; e < db.elements().size(); ++e) {
        const ElementDef& el = db.elements()[e];
        const float affinity = e < def.affinity.size() ? def.affinity[e] : 1.0f;
        if (!el.habitats.empty() && el.weight > 0.0f && affinity > 0.0f) out.push_back(static_cast<int>(e));
    }
    return out;
}

// "Steam (Fire 3, Water 2)", with its aspect after it.
std::string elementLabel(const CreatureDb& db, const Genome& g) {
    std::string s = elementLabel(db, elementsOf(db, g));
    if (g[Gene::Aspect] != 0) s += (s.empty() ? "" : " + ") + db.aspect(g[Gene::Aspect]).name;
    return s;
}

// Only the element's name ("Steam"), where a row has no room for what it is made of.
std::string elementName(const CreatureDb& db, const Genome& g) {
    std::string s = elementLabel(db, elementsOf(db, g));
    if (const std::size_t cut = s.find(" ("); cut != std::string::npos) s.erase(cut);
    if (g[Gene::Aspect] != 0) s += (s.empty() ? "" : " + ") + db.aspect(g[Gene::Aspect]).name;
    return s;
}

// What a hybrid is made of ("Fire 4, Water 3"), under its own name; a long one on two lines.
std::string madeOf(const CreatureDb& db, const Genome& g) {
    std::string s = elementLabel(db, elementsOf(db, g));
    const std::size_t open = s.find(" (");
    if (open == std::string::npos) return {};
    s = s.substr(open + 2, s.size() - open - 3);
    if (s.size() > 24) {
        const std::size_t cut = s.find(", ", s.size() / 2 - 4);
        if (cut != std::string::npos) s.replace(cut, 2, ",\n");
    }
    return s;
}

// The family a one-family page shows when none is asked for: a quadruped with a tail and
// ears shows every element's parts best.
int showFamily(const CreatureDb& db, std::string_view asked) {
    if (const int i = db.indexOf(asked); i >= 0) return i;
    for (const char* id : {"fox", "wolf", "deer"}) {
        if (const int i = db.indexOf(id); i >= 0) return i;
    }
    return db.empty() ? -1 : 0;
}

void familiesPage(const CreatureDb& db, std::uint32_t seed, std::vector<PickRow>& rows) {
    constexpr int kEach = 4;
    std::vector<std::vector<Pick>> groups;
    const auto addKind = [&](CreatureKind kind) {
        for (std::size_t f = 0; f < db.size(); ++f) {
            const CreatureDef& def = db.species()[f];
            if (def.kind != kind) continue;
            const std::vector<int> land = landElements(db, def);
            std::vector<Pick> group;
            for (int i = 0; i < kEach; ++i) {
                // Every individual from another region: another strain, and the element its
                // land there gives (which only some of a family carry).
                const int rx = 3 * i - 4 + static_cast<int>(f), rz = 2 * static_cast<int>(f) - 7 + i;
                const std::uint32_t h = engine::hash2(rx, rz, engine::hashCombine(seed, def.key()));
                const int element = land.empty() ? 0 : land[h % land.size()];
                Pick p = wildPick(db, static_cast<int>(f), seed, rx, rz, i, element);
                if (i == 0) p.label = def.name;
                p.sublabel = elementName(db, p.genome);
                group.push_back(std::move(p));
            }
            groups.push_back(std::move(group));
        }
    };
    addKind(CreatureKind::Animal);
    addKind(CreatureKind::Monster);
    for (std::size_t g = 0; g < groups.size(); g += 2) {
        std::vector<Pick> row = groups[g];
        if (g + 1 < groups.size()) row.insert(row.end(), groups[g + 1].begin(), groups[g + 1].end());
        rows.emplace_back(std::string(), std::move(row));
    }
}

void elementsPage(const CreatureDb& db, std::uint32_t seed, int family, std::vector<PickRow>& rows) {
    const CreatureDef& def = db.species()[static_cast<std::size_t>(family)];
    // One individual, so only the element changes from one to the next.
    Pick base = wildPick(db, family, seed, 0, 0, 0, 0);
    // With every part an element can show on, so each one shows what it does to each.
    for (const CreaturePartKind kind : {CreaturePartKind::Ears, CreaturePartKind::Horns, CreaturePartKind::Mane, CreaturePartKind::Crest}) {
        if (base.genome[partStyleGene(kind)] == 0) base.genome[partStyleGene(kind)] = 1;
    }
    if (base.genome[Gene::TailBones] == 0) base.genome[Gene::TailBones] = 2;
    applyElement(base.genome, db, 0, 0, 0);
    std::vector<Pick> bases, hybrids, others;
    for (std::size_t e = 1; e < db.elements().size(); ++e) {
        const ElementDef& el = db.elements()[e];
        Pick p = base;
        p.id = base.id + e;
        applyElement(p.genome, db, static_cast<int>(e), static_cast<int>(kElementSlots), seed);  // every part
        p.label = el.name;
        p.room = 2.3f;
        if (el.hybrid()) p.sublabel = madeOf(db, p.genome);
        (el.from.empty() ? bases : el.from.size() == 2 ? hybrids : others).push_back(std::move(p));
    }
    for (std::size_t a = 1; a < db.aspects().size(); ++a) {
        Pick p = base;
        p.id = base.id + 100 + a;
        applyAspect(p.genome, db, static_cast<int>(a));
        p.label = db.aspects()[a].name;
        p.sublabel = "aspect";
        p.room = 2.3f;
        others.push_back(std::move(p));
    }
    const auto add = [&](const std::string& title, std::vector<Pick>& picks, std::size_t perRow) {
        for (std::size_t i = 0; i < picks.size(); i += perRow) {
            const std::size_t end = std::min(picks.size(), i + perRow);
            rows.emplace_back(i == 0 ? title : std::string(),
                              std::vector<Pick>(picks.begin() + static_cast<std::ptrdiff_t>(i),
                                                picks.begin() + static_cast<std::ptrdiff_t>(end)));
        }
    };
    add(def.name, bases, 5);
    add("Hybrids", hybrids, 5);
    add("Rarer", others, 5);
}

void strainsPage(const CreatureDb& db, std::uint32_t seed, int family, int regions, std::vector<PickRow>& rows) {
    constexpr int kEach = 8;
    for (int r = 0; r < regions; ++r) {
        const int rx = 2 * r - 1, rz = 1 - 3 * r;
        std::vector<Pick> row;
        for (int i = 0; i < kEach; ++i) row.push_back(wildPick(db, family, seed, rx, rz, i, 0));
        std::string title = "Region ";
        title += std::to_string(rx) + "," + std::to_string(rz);
        rows.emplace_back(std::move(title), std::move(row));
    }
}

void rarePage(const CreatureDb& db, std::uint32_t seed, std::vector<PickRow>& rows) {
    std::vector<Pick> parts, elements;
    for (std::size_t f = 0; f < db.size(); ++f) {
        const CreatureDef& def = db.species()[f];
        const std::vector<int> land = landElements(db, def);
        bool part = false, element = false;
        for (int i = 0; i < 40000 && !(part && element); ++i) {
            WildNotes notes;
            const int rx = i / 600 - 20, rz = static_cast<int>(f) - 6;
            const std::uint32_t h = engine::hash2(rx, rz, engine::hashCombine(seed, def.key()));
            Pick p = wildPick(db, static_cast<int>(f), seed, rx, rz, i % 600, land.empty() ? 0 : land[h % land.size()],
                              &notes);
            if (notes.rarePart >= 0 && !part) {
                part = true;
                const auto kind = static_cast<CreaturePartKind>(notes.rarePart);
                p.label = def.name;
                p.sublabel = std::string(creaturePartStyleName(kind, p.genome[partStyleGene(kind)])) + " " +
                             std::string(creaturePartKindName(kind));
                parts.push_back(std::move(p));
            } else if (notes.rareElement && !element && notes.rarePart < 0) {
                element = true;
                p.label = def.name;
                p.sublabel = elementName(db, p.genome);
                elements.push_back(std::move(p));
            }
        }
    }
    const auto add = [&](const std::string& title, std::vector<Pick>& picks) {
        constexpr std::size_t kPerRow = 6;
        for (std::size_t i = 0; i < picks.size(); i += kPerRow) {
            const std::size_t end = std::min(picks.size(), i + kPerRow);
            rows.emplace_back(i == 0 ? title : std::string(),
                              std::vector<Pick>(picks.begin() + static_cast<std::ptrdiff_t>(i),
                                                picks.begin() + static_cast<std::ptrdiff_t>(end)));
        }
    };
    add("Rare parts", parts);
    add("Rare elements", elements);
}

void genomesPage(const CreatureDb& db, const std::vector<Genome>& genomes, const std::vector<std::string>& notes, int each,
                 std::vector<PickRow>& rows) {
    const std::size_t perRow = each > 0                ? static_cast<std::size_t>(each)
                               : genomes.size() <= 8 ? 8
                                                     : (genomes.size() + (genomes.size() + 7) / 8 - 1) / ((genomes.size() + 7) / 8);
    std::vector<Pick> row;
    for (std::size_t i = 0; i < genomes.size(); ++i) {
        Pick p;
        p.genome = genomes[i];
        p.id = 0x9E00ULL + i;
        const int f = db.indexOfKey(p.genome.family);
        p.label = f >= 0 ? db.species()[static_cast<std::size_t>(f)].name : std::string("?");
        p.sublabel = i < notes.size() && !notes[i].empty() ? notes[i] : each > 0 || genomes.size() <= 4 ? elementLabel(db, p.genome) : elementName(db, p.genome);
        // (Room for what's written under them: a few a row have it all; many, their names' width.)
        p.room = each > 0             ? 3.2f
                 : genomes.size() <= 8 ? 0.6f
                                       : std::max(0.21f * static_cast<float>(p.label.size()), 0.14f * static_cast<float>(p.sublabel.size())) + 0.3f;
        row.push_back(std::move(p));
        if (row.size() == perRow || i + 1 == genomes.size()) {
            rows.emplace_back(std::string(), std::move(row));
            row.clear();
        }
    }
}

// A family's great forms: its typical creature beside great ones of a few seeds, and under
// them the way from the typical one to the first of those in even steps.
void greatPage(const CreatureDb& db, int family, std::uint32_t seed, std::vector<PickRow>& rows) {
    if (family < 0) return;
    const CreatureDef& def = db.species()[static_cast<std::size_t>(family)];
    constexpr int kGreat = 3, kSteps = 5;
    const auto pick = [&](const Genome& g, std::uint64_t id, std::string note) {
        Pick p;
        p.genome = g;
        p.id = 0x62EA7000ULL + id;
        p.label = def.name;
        p.sublabel = std::move(note);
        p.room = 3.0f;
        return p;
    };
    std::vector<Pick> great;
    great.push_back(pick(baseGenome(def), 0, "typical"));
    for (int i = 0; i < kGreat; ++i) {
        great.push_back(pick(greatGenome(db, family, seed + static_cast<std::uint32_t>(i)), static_cast<std::uint64_t>(1 + i),
                             "great, seed " + std::to_string(seed + static_cast<std::uint32_t>(i))));
    }
    rows.emplace_back("Great forms", std::move(great));
    std::vector<Pick> steps;
    for (int i = 0; i < kSteps; ++i) {
        const float amount = static_cast<float>(i) / static_cast<float>(kSteps - 1);
        steps.push_back(pick(greatGenome(db, family, seed, amount), static_cast<std::uint64_t>(16 + i),
                             i == 0 ? std::string("as it is") : std::to_string(100 * i / (kSteps - 1)) + "% of the way"));
    }
    rows.emplace_back("Step by step", std::move(steps));
}

// A world's own animals. Every band with only their names (band 0: up to six to a row, a
// band of more in even rows, so the names stay apart), or one band alone, four to a row, with
// what each is made of and its kind and element under its name.
void worldPage(const CreatureDb& db, std::uint32_t seed, int band, std::vector<PickRow>& rows) {
    const WorldAnimals world = makeWorldAnimals(seed, db);
    const WorldRules& rules = db.world();
    constexpr std::size_t kPerRow = 4, kOverviewRow = 6;
    for (std::size_t b = 0; b < rules.bands.size(); ++b) {
        if (band > 0 && static_cast<int>(b) != band - 1) continue;
        std::size_t count = 0;
        for (const WorldAnimal& a : world.animals) count += a.band == static_cast<int>(b) ? 1u : 0u;
        const std::size_t lines = std::max<std::size_t>((count + kOverviewRow - 1) / kOverviewRow, 1);
        const std::size_t perRow = band > 0 ? kPerRow : (count + lines - 1) / lines;
        char title[64];
        if (band > 0) {
            std::snprintf(title, sizeof title, "World %u: from %.0f m", seed, static_cast<double>(rules.bands[b].from));
        } else {
            std::snprintf(title, sizeof title, "From %.0f m", static_cast<double>(rules.bands[b].from));
        }
        std::vector<Pick> row;
        const auto close = [&] {
            if (row.empty()) return;
            rows.emplace_back(title, std::move(row));
            row.clear();
            title[0] = 0;  // (once per band)
        };
        for (const WorldAnimal& a : world.animals) {
            if (a.band != static_cast<int>(b)) continue;
            Pick p;
            p.genome = a.genome;
            p.id = 0xA400ULL + static_cast<std::uint64_t>(a.index);
            p.label = a.name;
            p.room = std::max(2.0f, 0.27f * static_cast<float>(a.name.size()) + 0.35f);  // (room for its name beside its neighbors')
            if (band > 0) {
                const auto family = [&](int f) { return db.species()[static_cast<std::size_t>(f)].name; };
                p.sublabel = family(a.family);
                if (a.other >= 0 && a.wild > kCrossFrom) p.sublabel += " x " + family(a.other);
                if (a.third >= 0) p.sublabel += "\n+ " + family(a.third);
                p.sublabel += '\n';
                p.sublabel += animalKindName(a.kind);
                const int element = elementsOf(db, a.genome).named;
                if (element > 0) p.sublabel += ", " + db.element(element).name;
                p.room = 2.2f;
            }
            row.push_back(std::move(p));
            if (row.size() == perRow) close();
        }
        close();
    }
}

}  // namespace

std::string_view bestiaryPageName(BestiaryPage::Kind kind) {
    switch (kind) {
        case BestiaryPage::Kind::Families: return "families";
        case BestiaryPage::Kind::Elements: return "elements";
        case BestiaryPage::Kind::Strains: return "strains";
        case BestiaryPage::Kind::Rare: return "rare";
        case BestiaryPage::Kind::Genomes: return "genomes";
        case BestiaryPage::Kind::World: return "world";
        case BestiaryPage::Kind::Great: return "great";
        case BestiaryPage::Kind::Count: break;
    }
    return "";
}

void Bestiary::build(const CreatureDb& db, const MaterialLookup& layerOf, std::uint32_t seed, const BestiaryPage& page) {
    db_ = &db;
    entries_.clear();
    rows_.clear();
    words_.clear();
    models_.clear();
    particles_.clear();
    family_ = -1;
    turn_ = prevTurn_ = page.turn;
    rowDepth_ = page.kind == BestiaryPage::Kind::World && page.band > 0 ? kWorldRowDepth : kRowDepth;
    pitch_ = engine::clamp(page.pitch, 0.03f, 1.4f);

    std::vector<PickRow> rows;
    if (!db.empty()) {
        switch (page.kind) {
            case BestiaryPage::Kind::Elements:
                family_ = showFamily(db, page.family);
                elementsPage(db, seed, family_, rows);
                title_ = "Elements";
                break;
            case BestiaryPage::Kind::Strains:
                family_ = showFamily(db, page.family.empty() ? std::string_view("sheep") : std::string_view(page.family));
                strainsPage(db, seed, family_, page.rows > 0 ? std::min(page.rows, 6) : 3, rows);
                title_ = "Strains of " + db.species()[static_cast<std::size_t>(family_)].name;
                break;
            case BestiaryPage::Kind::Rare:
                rarePage(db, seed, rows);
                title_ = "Rare finds";
                break;
            case BestiaryPage::Kind::Genomes:
                genomesPage(db, page.genomes, page.notes, page.perRow, rows);
                title_ = "Genomes";
                break;
            case BestiaryPage::Kind::World:
                worldPage(db, page.worldSeed.value_or(seed), page.band, rows);
                title_ = "The animals of world " + std::to_string(page.worldSeed.value_or(seed));
                if (page.band > 0) title_ += ", band " + std::to_string(page.band);
                break;
            case BestiaryPage::Kind::Great:
                family_ = showFamily(db, page.family.empty() ? std::string_view("drake") : std::string_view(page.family));
                greatPage(db, family_, page.greatSeed, rows);
                title_ = "Great forms of " + db.species()[static_cast<std::size_t>(family_)].name;
                break;
            case BestiaryPage::Kind::Families:
            case BestiaryPage::Kind::Count:
                familiesPage(db, seed, rows);
                title_ = "Families";
                break;
        }
    }

    // Every model of the page, built at once on every core.
    {
        std::vector<Genome> meshes;
        for (const PickRow& row : rows) {
            for (const Pick& p : row.second) meshes.push_back(meshGenome(p.genome));
        }
        models_.getAll(db, meshes, layerOf);
    }

    // The first row stands at the back, so the page reads top to bottom.
    float span = 0.0f;
    tallest_ = 0.0f;
    close_ = page.kind == BestiaryPage::Kind::Genomes && rows.size() == 1;
    // Rows stand further apart behind one with someone tall, who would stand in what is
    // written under the row behind.
    std::vector<float> rowZ(rows.size(), 0.0f);
    for (std::size_t r = rows.size(); r-- > 1;) {
        float tall = 0.0f;
        for (const Pick& p : rows[r].second) {
            tall = std::max(tall, standsTall(models_.get(db, meshGenome(p.genome), layerOf).shape) * p.genome.value(Gene::Size));
        }
        // (Sooner where that row has a line under its names. A band's rows are already deeper.)
        bool lines = false;
        for (const Pick& p : rows[r - 1].second) lines = lines || !p.sublabel.empty();
        const float clear = lines && rowDepth_ <= kRowDepth ? 0.85f : 1.15f;
        rowZ[r - 1] = rowZ[r] - rowDepth_ - std::max(0.0f, tall - clear) * std::cos(pitch_) / std::sin(pitch_);
    }
    depth_ = rows.empty() ? 0.0f : -rowZ.front();
    for (std::size_t r = 0; r < rows.size(); ++r) {
        const std::vector<Pick>& picks = rows[r].second;
        const float z = rowZ[r];
        std::vector<float> widths;
        std::vector<CreatureModel*> models;
        float total = 0.0f;
        for (const Pick& p : picks) {
            CreatureModel& m = models_.get(db, meshGenome(p.genome), layerOf);
            const float s = p.genome.value(Gene::Size);
            const float reach = std::max({-m.shape.boundsMin.x, m.shape.boundsMax.x, 0.5f * m.shape.length});
            const float w = std::max(p.room, (0.8f * m.shape.length + 1.2f * reach) * s + 0.5f);
            widths.push_back(w);
            models.push_back(&m);
            tallest_ = std::max(tallest_, standsTall(m.shape) * s);
            total += w;
        }
        float x = -0.5f * total;
        rows_.push_back({rows[r].first, z, x, x + total});
        span = std::max(span, total);
        for (std::size_t i = 0; i < picks.size(); ++i) {
            const Pick& p = picks[i];
            Entry e;
            e.model = models[i];
            e.genome = p.genome;
            e.scale = p.genome.value(Gene::Size);
            e.id = p.id;
            e.label = p.label;
            e.sublabel = p.sublabel;
            e.position = {x + 0.5f * widths[i], 0.0f, z};
            e.timeOffset = 7.3f * static_cast<float>(entries_.size());
            words_.push_back(db.genomeWord(p.genome));
            entries_.push_back(std::move(e));
            x += widths[i];
        }
    }
    // (A band's page is framed on its animals alone, as big as they fit.)
    banner_ = page.kind == BestiaryPage::Kind::World && page.band > 0;
    titleRoom_ = 0.0f;
    for (const Row& row : rows_) {
        if (!row.title.empty() && !banner_) titleRoom_ = kTitleRoom;
    }
    width_ = close_ ? span + 0.3f : span + titleRoom_ + (titleRoom_ > 0.0f ? 1.0f : 0.6f);

    // A lawn, with a paved strip under each row.
    const auto surface = [&](const char* name, Pal fallback, float tile) {
        const int layer = layerOf ? layerOf(name) : -1;
        return layer >= 0 ? engine::texturedSurface(layer, tile) : engine::flatSurface(engine::toRgba8(color(fallback)));
    };
    engine::MeshData m;
    const float w = width_ + 20.0f;
    const float zFront = 30.0f, zBack = -depth_ - rowDepth_ - 30.0f;
    m.addQuad({-w, 0.0f, zFront}, {w, 0.0f, zFront}, {w, 0.0f, zBack}, {-w, 0.0f, zBack}, surface("grass", Pal::Grass, 2.0f));
    // (Not under creatures that move on the spot: the lawn runs under them, and wraps.)
    run_ = page.run, speed_ = page.speed;
    hold_ = page.hold, held_ = page.held;
    zoom_ = page.zoom;
    zoomBody_ = page.zoomBody;
    travel_ = prevTravel_ = {};
    for (const Row& row : rows_) {
        if (page.moving()) break;
        m.addBox({0.5f * (row.left + row.right), 0.01f, row.z}, {0.5f * (row.right - row.left) + 0.4f, 0.012f, 0.75f},
                 surface("paving", Pal::StoneLight, 2.0f));
    }
    ground_.upload(m);
}

float Bestiary::speedOf(const Entry& e) const {
    if (!e.model) return 0.0f;
    return speed_ > 0.0f ? speed_ : speedAt(e.model->shape.move, run_, e.scale);
}

Vec3 Bestiary::groundOffset(float alpha) const {
    // The lawn's texture repeats every 2 m both ways, so it can wrap unseen.
    const Vec3 at = lerp(prevTravel_, travel_, alpha);
    return {std::fmod(at.x, 2.0f), 0.0f, std::fmod(at.z, 2.0f)};
}

void Bestiary::tick(float dt, bool toggleTurn) {
    if (toggleTurn) turning_ = !turning_;
    prevTime_ = time_;
    prevTurn_ = turn_;
    time_ += dt;
    if (turning_) turn_ += 0.6f * dt;
    if (turn_ > engine::kTwoPi) {
        turn_ -= engine::kTwoPi;
        prevTurn_ -= engine::kTwoPi;
    }
    // Moving on the spot: every gait's cycle runs on, and the lawn runs back under the first.
    prevTravel_ = travel_;
    if (run_ >= 0.0f || speed_ > 0.0f) {
        bool first = true;
        for (Entry& e : entries_) {
            if (!e.model) continue;
            const float speed = speedOf(e);
            if (e.phase > engine::kTwoPi) e.phase -= engine::kTwoPi;
            e.prevPhase = e.phase;
            e.phase += speed * dt * engine::kTwoPi / strideAt(e.model->shape.move, speed, e.scale);
            if (first) {
                const float yaw = kFacing + turn_;
                travel_ += Vec3{std::sin(yaw), 0.0f, std::cos(yaw)} * (speed * dt);
            }
            first = false;
        }
    }
    // What drifts off the elemental ones.
    ++ticks_;
    if (db_) {
        for (const Entry& e : entries_) {
            const ElementMix mix = elementsOf(*db_, e.genome);
            const int element = mix.named, aspect = e.genome[Gene::Aspect];
            if ((element == 0 && aspect == 0) || !e.model) continue;
            AuraBody body;
            body.id = e.id;
            body.feet = e.position;
            body.facing = kFacing + turn_;
            body.height = e.model->shape.height * e.scale;
            body.radius = e.model->shape.radius * e.scale;
            body.length = e.model->shape.length * e.scale;
            body.power = mix.parts > 0 ? static_cast<float>(mix.elemental) / static_cast<float>(mix.parts) : 0.0f;
            if (element != 0) emitAura(db_->element(element), body, ticks_, dt, particles_);
            if (aspect != 0) {
                body.id ^= 0xA5BEC7ULL;
                emitAura(db_->aspect(aspect), body, ticks_, dt, particles_);
            }
        }
    }
    particles_.tick(dt);
}

// What the camera looks at: the middle of the rows (a close page: of its creatures, from
// their feet to the top of their horns and wings).
Vec3 Bestiary::target() const {
    if (zoom_ > 0.0f && !entries_.empty() && entries_.front().model) {
        const Entry& e = entries_.front();
        const CreatureShape& shape = e.model->shape;
        if (zoomBody_) {
            const Vec3 middle{0.0f, 0.5f * shape.height, 0.5f * (shape.boundsMin.z + shape.boundsMax.z)};
            return transformPoint(creatureWorld(e.position, kFacing + turn_, e.scale), middle);
        }
        return transformPoint(creatureWorld(e.position, kFacing + turn_, e.scale), shape.head + shape.forward * (0.12f * zoom_ / std::max(e.scale, 0.1f)));
    }
    if (close_) return {0.0f, 0.5f * tallest_ - 0.12f, 0.0f};
    // (A little in front of the rows' middle: the last row's names and notes go under it.)
    const float midZ = rows_.empty() ? 0.0f : 0.5f * rows_.front().z + 1.4f;
    // (And higher where something stands very tall: a great dragon's raised wings.)
    return {-0.3f * titleRoom_, 0.6f + 0.5f * std::max(0.0f, tallest_ - 1.7f), midZ};
}

Vec3 Bestiary::eye() const {
    return target() + Vec3{0.0f, std::sin(pitch_), std::cos(pitch_)} * 30.0f;
}

Mat4 Bestiary::viewProj(float aspect) const {
    const float depth = depth_;
    // As tall as the rows need: the tallest creature counts, so wings and horns aren't cut off.
    float tall = depth * std::sin(pitch_) + std::max(2.2f, tallest_ + 0.5f) * std::cos(pitch_) + 1.3f;
    if (close_) tall = tallest_ * std::cos(pitch_) + 1.5f * std::sin(pitch_) + 0.55f;
    const float halfW = zoom_ > 0.0f ? 0.5f * zoom_ * aspect : std::max(width_ * 0.5f, 0.5f * tall * aspect);
    const float halfH = halfW / aspect;
    const Mat4 view = engine::lookAt(eye(), target(), {0.0f, 1.0f, 0.0f});
    return engine::orthographic(-halfW, halfW, -halfH, halfH, 0.1f, 200.0f) * view;
}

void Bestiary::collect(float alpha, std::vector<CharacterInstance>& out) {
    const float time = engine::lerp(prevTime_, time_, alpha);
    const float turn = engine::lerp(prevTurn_, turn_, alpha);
    for (const Entry& e : entries_) {
        if (!e.model || e.model->model.empty()) continue;
        CreatureMotion motion;
        motion.time = time + e.timeOffset;
        // Now and then they graze, or look up and around.
        const float t = motion.time;
        const float settle = engine::clamp((time - 4.0f) / 2.0f, 0.0f, 1.0f);  // all heads up at first
        motion.graze = engine::clamp(2.5f * std::sin(t * 0.21f) - 1.2f, 0.0f, 1.0f) * settle;
        motion.lookYaw = 0.6f * std::sin(t * 0.37f) * (1.0f - motion.graze);
        motion.alert = engine::clamp(2.0f * std::sin(t * 0.13f + 1.0f) - 1.4f, 0.0f, 1.0f);
        const CreatureShape& shape = e.model->shape;
        motion.pep = e.genome.value(Gene::Pep);
        if (run_ >= 0.0f || speed_ > 0.0f) {
            const float speed = speedOf(e);
            motion.graze = motion.alert = motion.lookYaw = 0.0f;
            motion.walkPhase = engine::lerp(e.prevPhase, e.phase, alpha);
            motion.walkAmount = 1.0f;
            motion.run = runAt(shape.move, speed, e.scale);
            motion.stride = strideAt(shape.move, speed, e.scale) / e.scale;
        }
        if (hold_ != BestiaryPage::Hold::None) {
            motion.graze = 0.0f;
            motion.alert = hold_ == BestiaryPage::Hold::Alert ? held_ : (hold_ == BestiaryPage::Hold::Windup || hold_ == BestiaryPage::Hold::Strike ? 1.0f : 0.0f);
            if (hold_ == BestiaryPage::Hold::Windup) motion.windup = held_;
            if (hold_ == BestiaryPage::Hold::Strike) motion.strike = held_;
            if (hold_ == BestiaryPage::Hold::Hurt) motion.hurt = held_;
            if (hold_ == BestiaryPage::Hold::Dead) motion.dead = held_, motion.lookYaw = 0.0f, motion.walkAmount = 0.0f;
            if (hold_ == BestiaryPage::Hold::Bend) motion.bend = held_;
            if (hold_ == BestiaryPage::Hold::Roar) motion.roar = held_;
        }
        animateCreature(shape, e.model->model.rig(), motion, pose_);
        CharacterInstance c;
        c.model = &e.model->model;
        c.world = creatureWorld(e.position, kFacing + turn, e.scale);
        poseMatrices(e.model->model.rig(), pose_, transforms_, c.skin);
        c.inkBack = creatureInkBack(shape, e.scale);
        std::array<CreatureShadow, kMaxCreatureShadows> shadows;
        const int pieces = creatureShadows(shape, e.model->model.rig(), motion, shadows);
        const Mat4 turned = engine::rotationY(kFacing + turn);
        const auto shadowOf = [&](const CreatureShadow& shadow) {
            return engine::translation(e.position + Vec3{0.0f, 0.03f, 0.0f} +
                                       engine::transformDir(turned, {shadow.aside * e.scale, 0.0f, shadow.center * e.scale})) *
                   turned * engine::rotationY(shadow.turn) * engine::scaling({shadow.halfWidth * e.scale, 1.0f, shadow.halfLength * e.scale});
        };
        c.shadow = shadowOf(shadows[0]);
        out.push_back(c);
        for (int k = 1; k < pieces; ++k) {  // (the rest of a winding body's shadow)
            CharacterInstance more;
            more.shadow = shadowOf(shadows[static_cast<std::size_t>(k)]);
            out.push_back(more);
        }
    }
}

void Bestiary::appendEffects(engine::FxBatch& batch, float alpha) const {
    particles_.append(batch, {1.0f, 0.0f, 0.0f}, {0.0f, std::cos(pitch_), -std::sin(pitch_)}, alpha);
}

void Bestiary::drawLabels(engine::UiBatch& batch, const ui::Canvas& canvas, const Mat4& viewProj) const {
    const int s = canvas.scale, small = canvas.compact().scale;
    const float u = canvas.px(1.0f);
    // Names first, then what's written under them: a line lower wherever it would run into
    // a name or a neighbor's (a row of finds has a long one under every creature).
    struct Box {
        float x0, y0, x1, y1;
    };
    std::vector<Box> placed;
    const auto clear = [&](const Box& b) {
        for (const Box& p : placed) {
            if (b.x0 < p.x1 && p.x0 < b.x1 && b.y0 < p.y1 && p.y0 < b.y1) return false;
        }
        return true;
    };
    const auto under = [&](const Entry& e) {
        return projectToScreen(viewProj, e.position + Vec3{0.0f, 0.0f, 0.75f}, canvas.pixelWidth, canvas.pixelHeight);
    };
    // (Names that would run into each other, or nearly, a row of long ones, are all written a size smaller.)
    int nameScale = s;
    for (const Entry& e : entries_) {
        const std::optional<engine::Vec2> at = under(e);
        if (!at || e.label.empty()) continue;
        const float w = batch.textWidth(e.label, s), x = at->x - 0.5f * w;
        const Box box{x - 2.0f * u, at->y, x + w + 2.0f * u, at->y + u * 9.0f};
        if (!clear(box)) nameScale = small;
        placed.push_back(box);
    }
    placed.clear();
    const float nameUnit = static_cast<float>(nameScale);
    for (const Entry& e : entries_) {
        const std::optional<engine::Vec2> at = under(e);
        if (!at || e.label.empty()) continue;
        const float w = batch.textWidth(e.label, nameScale), x = std::round((at->x - 0.5f * w) / u) * u, y = std::round(at->y / u) * u;
        batch.textOutlined(x, y, e.label, nameScale, ui::rgba(Pal::Cream), ui::rgba(Pal::Black));
        placed.push_back({x, y, x + w, y + nameUnit * 9.0f});
    }
    const float line = 9.0f * static_cast<float>(small), gap = 3.0f * static_cast<float>(small);
    for (const Entry& e : entries_) {
        const std::optional<engine::Vec2> at = under(e);
        if (!at || e.sublabel.empty()) continue;  // a size smaller than the names
        float y = std::round(at->y / u) * u + (e.label.empty() ? 0.0f : nameUnit * 10.0f);
        // (One line under the other where it has several.)
        std::string_view rest = e.sublabel;
        while (!rest.empty()) {
            const std::size_t end = rest.find('\n');
            const std::string_view text = rest.substr(0, end);
            rest = end == std::string_view::npos ? std::string_view{} : rest.substr(end + 1);
            const float sw = batch.textWidth(text, small), x = std::round(at->x - 0.5f * sw);
            for (int tries = 0; tries < 3 && !clear({x - gap, y, x + sw + gap, y + line}); ++tries) y += line;
            batch.textOutlined(x, y, text, small, ui::rgba(Pal::Butter), ui::rgba(Pal::Black));
            placed.push_back({x - gap, y, x + sw + gap, y + line});
            y += line;
        }
    }
    for (const Row& row : rows_) {
        if (row.title.empty()) continue;
        if (banner_) {
            batch.textOutlined(u * 8.0f, u * 8.0f, row.title, s, ui::rgba(Pal::Butter), ui::rgba(Pal::Black));
            continue;
        }
        const std::optional<engine::Vec2> at =
            projectToScreen(viewProj, {row.left - 0.6f, 0.6f, row.z}, canvas.pixelWidth, canvas.pixelHeight);
        if (!at) continue;
        const float w = batch.textWidth(row.title, s);
        batch.textOutlined(std::round(std::max(at->x - w, u * 6.0f) / u) * u, std::round(at->y / u) * u, row.title, s,
                           ui::rgba(Pal::Butter), ui::rgba(Pal::Black));
    }
}

}  // namespace rpg
