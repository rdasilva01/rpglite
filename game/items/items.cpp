#include "game/items/items.h"

#include <algorithm>
#include <optional>
#include <utility>

#include "engine/core/file.h"
#include "engine/core/log.h"
#include "engine/core/text.h"
#include "game/palette.h"

namespace rpg {
namespace {

using engine::Rgba8;

constexpr Rgba8 kClear{0, 0, 0, 0};

// The icon shown for an id that isn't defined (b = Black, l = LavenderLight, v = Violet).
constexpr const char* kUnknownIcon[kIconSize] = {
    "................",
    "..bbbbbbbbbbbb..",
    ".bllllllllllllb.",
    ".blllvvvvvllllb.",
    ".bllvvllllvvllb.",
    ".bllvvllllvvllb.",
    ".bllllllllvvllb.",
    ".blllllllvvlllb.",
    ".bllllllvvllllb.",
    ".bllllllvvllllb.",
    ".bllllllllllllb.",
    ".bllllllvvllllb.",
    ".bllllllvvllllb.",
    ".bllllllllllllb.",
    "..bbbbbbbbbbbb..",
    "................",
};

std::optional<ItemCategory> parseCategory(std::string_view word) {
    for (int i = 0; i <= static_cast<int>(kLastCategory); ++i) {
        if (categoryName(static_cast<ItemCategory>(i)) == word) return static_cast<ItemCategory>(i);
    }
    return std::nullopt;
}

std::optional<WeaponClass> parseWeapon(std::string_view word) {
    for (int i = 1; i <= static_cast<int>(kLastWeaponClass); ++i) {
        if (weaponClassName(static_cast<WeaponClass>(i)) == word) return static_cast<WeaponClass>(i);
    }
    return std::nullopt;
}

using Legend = std::unordered_map<char, Rgba8>;

class Parser {
public:
    Parser(ItemDb& out, std::vector<std::string>& errors) : out_(out), errors_(errors) {}

    void parseLine(int lineNumber, std::string_view raw) {
        line_ = lineNumber;
        const std::string_view text = engine::trim(engine::stripComment(raw));
        if (rowsLeft_ > 0) {
            parseIconRow(text);
            return;
        }
        const std::vector<std::string_view> words = engine::splitWords(text);
        if (words.empty()) return;
        const std::string_view key = words[0];
        // The rest of the line after the keyword, for names and descriptions.
        const std::string_view rest = engine::trim(text.substr(key.size()));

        if (key == "item") {
            startItem(words);
        } else if (key == "quality") {
            parseQuality(words);
        } else if (key == "color") {
            parseColor(words, current_ ? current_->legend : legend_);
        } else if (!current_) {
            error("expected 'item' or 'color', got '" + std::string(key) + "'");
        } else if (key == "name") {
            if (rest.empty()) return error("expected 'name <display name>'");
            current_->def.name = rest;
        } else if (key == "desc") {
            current_->def.description = rest;
        } else if (key == "category") {
            const std::optional<ItemCategory> category = words.size() == 2 ? parseCategory(words[1]) : std::nullopt;
            if (!category) return error("expected 'category material|food|tool|weapon|armor|misc'");
            current_->def.category = *category;
        } else if (key == "weapon") {
            const std::optional<WeaponClass> weapon = words.size() == 2 ? parseWeapon(words[1]) : std::nullopt;
            if (!weapon) return error("expected 'weapon sword|axe|spear|dagger|hammer|bow|staff|pickaxe'");
            current_->def.weapon = *weapon;
        } else if (key == "stack") {
            const std::optional<int> stack = words.size() == 2 ? engine::parseInt(words[1]) : std::nullopt;
            if (!stack || *stack < 1 || *stack > 999) return error("expected 'stack <1..999>'");
            current_->def.maxStack = *stack;
        } else if (key == "damage" || key == "speed" || key == "reach") {
            const std::optional<float> v = words.size() == 2 ? engine::parseFloat(words[1]) : std::nullopt;
            if (!v || *v <= 0.0f || *v > 1000.0f) return error("expected '" + std::string(key) + " <positive number>'");
            if (key == "damage") current_->def.damage = *v;
            if (key == "speed") current_->def.attackSpeed = *v;
            if (key == "reach") current_->def.reach = *v;
        } else if (key == "tier") {
            const std::optional<int> tier = words.size() == 2 ? engine::parseInt(words[1]) : std::nullopt;
            if (!tier || *tier < 0 || *tier > 99) return error("expected 'tier <0..99>'");
            current_->def.tier = *tier;
        } else if (key == "value") {
            const std::optional<float> value = words.size() == 2 ? engine::parseFloat(words[1]) : std::nullopt;
            if (!value || *value <= 0.0f || *value > 1000000.0f) return error("expected 'value <coins, above 0>'");
            current_->def.value = *value;
        } else if (key == "size") {
            const std::optional<float> size = words.size() == 2 ? engine::parseFloat(words[1]) : std::nullopt;
            if (!size || *size <= 0.0f || *size > 4.0f) return error("expected 'size <meters, up to 4>'");
            current_->def.size = *size;
        } else if (key == "tool") {
            parseTool(words);
        } else if (key == "look") {
            parseLook(words);
        } else if (key == "food") {
            parseFood(words);
        } else if (key == "places") {
            if (words.size() != 2) return error("expected 'places <station>'");
            current_->def.places = std::string(words[1]);
        } else if (key == "teaches") {
            if (words.size() != 2) return error("expected 'teaches <technique>'");
            current_->def.teaches = std::string(words[1]);
        } else if (key == "outline") {
            if (words.size() != 2 || (words[1] != "on" && words[1] != "off")) return error("expected 'outline on|off'");
            current_->outline = words[1] == "on";
        } else if (key == "icon") {
            if (words.size() != 1) return error("expected 'icon' alone, followed by 16 rows of 16 characters");
            if (!current_->rows.empty()) return error("item '" + current_->def.id + "' has two icons");
            if (!current_->iconFrom.empty()) return error("item '" + current_->def.id + "' has both 'icon' and 'icon_from'");
            rowsLeft_ = kIconSize;
        } else if (key == "icon_from") {
            if (words.size() != 2) return error("expected 'icon_from <item>'");
            if (!current_->rows.empty()) return error("item '" + current_->def.id + "' has both 'icon' and 'icon_from'");
            current_->iconFrom = std::string(words[1]);
        } else if (key == "recolor") {
            parseRecolor(words);
        } else if (key == "equip" || key == "wear") {  // armor and accessories (game/equipment)
            const std::string problem = key == "equip" ? parseEquipLine(words, current_->def.equip)
                                                       : parseWearLine(words, current_->def.equip);
            if (!problem.empty()) return error(problem);
        } else {
            error("unknown key '" + std::string(key) +
                  "' (keys: item name category weapon stack damage speed reach tier tool look food places teaches "
                  "equip wear value size desc icon icon_from recolor color outline; top level: quality color)");
        }
    }

    void finish() {
        if (rowsLeft_ > 0) error("icon ends early: expected 16 rows");
        for (Pending& item : pending_) {
            // icon_from: the rows of the item it names (following chains), its colors, then
            // each item's own colors and recolors on the way back, the nearest last.
            std::vector<const Pending*> chain{&item};
            bool ok = true;
            while (chain.back()->rows.empty() && !chain.back()->iconFrom.empty() && ok) {
                const Pending* from = findPending(chain.back()->iconFrom);
                if (!from) {
                    errors_.push_back("line " + std::to_string(chain.back()->line) + ": icon_from: no item '" +
                                      chain.back()->iconFrom + "'");
                    ok = false;
                } else if (chain.size() > 8 || std::find(chain.begin(), chain.end(), from) != chain.end()) {
                    errors_.push_back("line " + std::to_string(item.line) + ": icon_from: item '" + item.def.id +
                                      "' leads in a circle");
                    ok = false;
                } else {
                    chain.push_back(from);
                }
            }
            if (!ok) continue;
            const Pending& source = *chain.back();
            if (source.rows.size() != kIconSize) {
                errors_.push_back("line " + std::to_string(item.line) + ": item '" + item.def.id + "' has no icon");
                continue;
            }
            Legend legend = legend_;
            for (auto it = chain.rbegin(); it != chain.rend(); ++it) {
                for (const auto& [c, rgba] : (*it)->legend) legend[c] = rgba;
                for (const auto& [c, rgba] : (*it)->recolor) legend[c] = rgba;
            }
            for (int y = 0; y < kIconSize && ok; ++y) {
                const std::string& row = source.rows[static_cast<std::size_t>(y)];
                for (int x = 0; x < kIconSize; ++x) {
                    const char c = row[static_cast<std::size_t>(x)];
                    Rgba8 pixel = kClear;
                    if (c != '.') {
                        const auto found = legend.find(c);
                        if (found != legend.end()) {
                            pixel = found->second;
                        } else {
                            errors_.push_back("line " + std::to_string(source.rowLines[static_cast<std::size_t>(y)]) +
                                              ": icon color '" + std::string(1, c) +
                                              "' isn't defined (add 'color " + std::string(1, c) + " <palette name>')");
                            ok = false;
                            break;
                        }
                    }
                    item.def.icon[static_cast<std::size_t>(y * kIconSize + x)] = pixel;
                }
            }
            if (!ok) continue;
            if (const std::string problem = checkEquip(item.def.equip); !problem.empty()) {
                errors_.push_back("line " + std::to_string(item.line) + ": item '" + item.def.id + "': " + problem);
                continue;
            }
            if (item.outline) outlineIcon(item.def.icon);
            if (item.def.name.empty()) item.def.name = item.def.id;
            if (!item.def.tool.empty() && item.def.toolTier <= 0) item.def.toolTier = std::max(1, item.def.tier);
            out_.add(std::move(item.def));
        }
    }

private:
    struct Pending {
        ItemDef def;
        int line = 0;
        bool outline = true;
        std::vector<std::string> rows;
        std::vector<int> rowLines;
        Legend legend;
        std::string id;        // def.id, kept here: finish() moves def out
        std::string iconFrom;  // icon_from: the item whose icon rows this one reuses
        Legend recolor;        // recolor: characters painted differently than in that icon
    };

    const Pending* findPending(std::string_view id) const {
        for (const Pending& p : pending_) {
            if (p.id == id) return &p;
        }
        return nullptr;
    }

    // recolor <char>=<palette color> ...
    void parseRecolor(const std::vector<std::string_view>& words) {
        if (words.size() < 2) return error("expected 'recolor <char>=<palette color> ...'");
        for (std::size_t i = 1; i < words.size(); ++i) {
            const std::string_view w = words[i];
            if (w.size() < 3 || w[1] != '=' || w[0] == '.') {
                return error("recolor: expected '<char>=<palette color>', got '" + std::string(w) + "'");
            }
            const std::optional<engine::Rgb8> rgb = findColor(w.substr(2));
            if (!rgb) return error("recolor: unknown color '" + std::string(w.substr(2)) + "' (see game/palette.h)");
            current_->recolor[w[0]] = engine::toRgba8(*rgb);
        }
    }

    // quality <level> <name> [damage=x] [power=x] [value=x] [color=<palette color>]
    void parseQuality(const std::vector<std::string_view>& words) {
        const std::optional<int> level = words.size() >= 3 ? engine::parseInt(words[1]) : std::nullopt;
        if (!level || *level < kMinQuality || *level > kMaxQuality) {
            return error("expected 'quality <" + std::to_string(kMinQuality) + ".." + std::to_string(kMaxQuality) +
                         "> <name> [damage=x] [power=x] [value=x] [defense=x] [color=<palette color>]'");
        }
        QualityDef def = defaultQuality(*level);
        def.name = std::string(words[2]);
        for (std::size_t i = 3; i < words.size(); ++i) {
            const std::size_t eq = words[i].find('=');
            const std::string_view name = words[i].substr(0, eq);
            const std::string_view value = eq == std::string_view::npos ? std::string_view() : words[i].substr(eq + 1);
            if (name == "color") {
                const std::optional<Pal> pal = findPal(value);
                if (!pal) return error("quality: unknown color '" + std::string(value) + "' (see game/palette.h)");
                def.color = *pal;
                continue;
            }
            const std::optional<float> v = engine::parseFloat(value);
            if (!v || *v <= 0.0f || *v > 100.0f) return error("quality: expected '" + std::string(name) + "=<above 0>'");
            if (name == "damage") {
                def.damage = *v;
            } else if (name == "power") {
                def.power = *v;
            } else if (name == "value") {
                def.value = *v;
            } else if (name == "defense") {
                def.defense = *v;
            } else {
                return error("quality: unknown setting '" + std::string(name) + "' (damage power value defense color)");
            }
        }
        out_.setQuality(def);
    }

    // look <part>=<material> ...
    void parseLook(const std::vector<std::string_view>& words) {
        if (words.size() < 2) return error("expected 'look <part>=<material> ...' (parts: metal wood grip trim gem)");
        WeaponLook& look = current_->def.look;
        for (std::size_t i = 1; i < words.size(); ++i) {
            const std::size_t eq = words[i].find('=');
            const std::string_view part = words[i].substr(0, eq);
            const std::string_view value = eq == std::string_view::npos ? std::string_view() : words[i].substr(eq + 1);
            if (value.empty()) return error("look: expected '<part>=<material>', got '" + std::string(words[i]) + "'");
            std::string* slot = part == "metal" ? &look.metal
                                : part == "wood" ? &look.wood
                                : part == "grip" ? &look.grip
                                : part == "trim" ? &look.trim
                                : part == "gem"  ? &look.gem
                                                 : nullptr;
            if (!slot) return error("look: unknown part '" + std::string(part) + "' (metal wood grip trim gem)");
            *slot = std::string(value);
        }
    }

    // food heal=N [stamina=N] [mana=N]
    void parseFood(const std::vector<std::string_view>& words) {
        FoodStats food;
        for (std::size_t i = 1; i < words.size(); ++i) {
            const std::size_t eq = words[i].find('=');
            const std::string_view name = words[i].substr(0, eq);
            const std::optional<float> v =
                eq == std::string_view::npos ? std::nullopt : engine::parseFloat(words[i].substr(eq + 1));
            if (!v || *v < 0.0f || *v > 1000.0f) return error("food: expected '<heal|stamina|mana>=<0..1000>'");
            if (name == "heal") {
                food.heal = *v;
            } else if (name == "stamina") {
                food.stamina = *v;
            } else if (name == "mana") {
                food.mana = *v;
            } else {
                return error("food: unknown setting '" + std::string(name) + "' (heal=N stamina=N mana=N)");
            }
        }
        if (!food.edible()) return error("expected 'food heal=N [stamina=N] [mana=N]' with something above 0");
        current_->def.food = food;
    }

    void error(const std::string& message) {
        errors_.push_back("line " + std::to_string(line_) + ": " + message);
    }

    void startItem(const std::vector<std::string_view>& words) {
        current_ = nullptr;
        if (words.size() != 2) return error("expected 'item <id>'");
        for (const Pending& p : pending_) {
            if (p.def.id == words[1]) return error("item '" + std::string(words[1]) + "' is defined twice");
        }
        Pending item;
        item.def.id = std::string(words[1]);
        item.id = item.def.id;
        item.line = line_;
        pending_.push_back(std::move(item));
        current_ = &pending_.back();
    }

    // tool <kind> [tier=N] [power=N]
    void parseTool(const std::vector<std::string_view>& words) {
        if (words.size() < 2 || words[1].find('=') != std::string_view::npos) {
            return error("expected 'tool <kind> [tier=N] [power=N]'");
        }
        current_->def.tool = std::string(words[1]);
        current_->def.toolPower = 1.0f;
        for (std::size_t i = 2; i < words.size(); ++i) {
            const std::size_t eq = words[i].find('=');
            const std::string_view name = words[i].substr(0, eq);
            const std::string_view value = eq == std::string_view::npos ? std::string_view() : words[i].substr(eq + 1);
            if (name == "tier") {
                const std::optional<int> tier = engine::parseInt(value);
                if (!tier || *tier < 1 || *tier > 99) return error("tool: expected 'tier=<1..99>'");
                current_->def.toolTier = *tier;
            } else if (name == "power") {
                const std::optional<float> power = engine::parseFloat(value);
                if (!power || *power <= 0.0f || *power > 1000.0f) return error("tool: expected 'power=<positive number>'");
                current_->def.toolPower = *power;
            } else {
                return error("tool: unknown setting '" + std::string(words[i]) + "' (tier=N power=N)");
            }
        }
    }

    void parseColor(const std::vector<std::string_view>& words, Legend& legend) {
        if (words.size() != 3 || words[1].size() != 1 || words[1] == ".") {
            return error("expected 'color <one character other than .> <palette color>'");
        }
        const std::optional<engine::Rgb8> rgb = findColor(words[2]);
        if (!rgb) return error("unknown color '" + std::string(words[2]) + "' (see game/palette.h)");
        legend[words[1][0]] = engine::toRgba8(*rgb);
    }

    void parseIconRow(std::string_view text) {
        --rowsLeft_;
        if (text.size() != kIconSize) {
            error("icon rows need exactly 16 characters, this one has " + std::to_string(text.size()));
            text = "................";
        }
        current_->rows.emplace_back(text);
        current_->rowLines.push_back(line_);
    }

    ItemDb& out_;
    std::vector<std::string>& errors_;
    std::vector<Pending> pending_;  // pointers into it stay valid: only the last one is current
    Pending* current_ = nullptr;
    Legend legend_;
    int line_ = 0;
    int rowsLeft_ = 0;
};

}  // namespace

std::string_view categoryName(ItemCategory category) {
    switch (category) {
        case ItemCategory::Material: return "material";
        case ItemCategory::Food: return "food";
        case ItemCategory::Tool: return "tool";
        case ItemCategory::Weapon: return "weapon";
        case ItemCategory::Misc: return "misc";
        case ItemCategory::Armor: return "armor";
    }
    return "misc";
}

std::string_view weaponClassName(WeaponClass weapon) {
    switch (weapon) {
        case WeaponClass::None: return "";
        case WeaponClass::Sword: return "sword";
        case WeaponClass::Axe: return "axe";
        case WeaponClass::Spear: return "spear";
        case WeaponClass::Dagger: return "dagger";
        case WeaponClass::Hammer: return "hammer";
        case WeaponClass::Bow: return "bow";
        case WeaponClass::Staff: return "staff";
        case WeaponClass::Pickaxe: return "pickaxe";
    }
    return "";
}

const QualityDef& defaultQuality(int level) {
    static const std::array<QualityDef, kQualityCount> table = {{
        {-1, "Flawed", Pal::Slate, 0.85f, 0.85f, 0.5f, 0.85f},
        {0, "Common", Pal::Stone, 1.0f, 1.0f, 1.0f, 1.0f},
        {1, "Fine", Pal::Forest, 1.08f, 1.08f, 1.5f, 1.08f},
        {2, "Superior", Pal::Denim, 1.16f, 1.16f, 2.5f, 1.16f},
        {3, "Masterwork", Pal::Violet, 1.28f, 1.28f, 5.0f, 1.28f},
        {4, "Legendary", Pal::Ochre, 1.4f, 1.4f, 10.0f, 1.4f},
    }};
    return table[static_cast<std::size_t>(clampQuality(level) - kMinQuality)];
}

std::array<QualityDef, kQualityCount> ItemDb::defaultQualities() {
    std::array<QualityDef, kQualityCount> out;
    for (int q = kMinQuality; q <= kMaxQuality; ++q) out[static_cast<std::size_t>(q - kMinQuality)] = defaultQuality(q);
    return out;
}

const QualityDef& ItemDb::quality(int level) const {
    return qualities_[static_cast<std::size_t>(clampQuality(level) - kMinQuality)];
}

void ItemDb::setQuality(const QualityDef& def) {
    QualityDef& slot = qualities_[static_cast<std::size_t>(clampQuality(def.level) - kMinQuality)];
    slot = def;
    slot.level = clampQuality(def.level);
}

std::string ItemDb::displayName(std::string_view id, int quality) const {
    if (quality == 0) return std::string(name(id));
    return this->quality(quality).name + " " + std::string(name(id));
}

float ItemDef::groundSize() const {
    if (size > 0.0f) return size;
    switch (category) {
        case ItemCategory::Weapon: return 0.8f;
        case ItemCategory::Tool: return 0.6f;
        case ItemCategory::Food: return 0.32f;
        case ItemCategory::Material: return 0.4f;
        case ItemCategory::Misc: return 0.3f;
        case ItemCategory::Armor: return 0.55f;
    }
    return 0.4f;
}

bool ItemDb::parse(std::string_view text, ItemDb& out, std::vector<std::string>& errors) {
    out = ItemDb{};
    const std::size_t before = errors.size();
    Parser parser(out, errors);
    engine::forEachLine(text, [&](int number, std::string_view line) { parser.parseLine(number, line); });
    parser.finish();
    return errors.size() == before;
}

void ItemDb::add(ItemDef item) {
    const auto found = index_.find(std::string_view(item.id));
    if (found != index_.end()) {
        item.iconLayer = static_cast<int>(found->second);
        items_[found->second] = std::move(item);
        return;
    }
    item.iconLayer = static_cast<int>(items_.size());
    index_.emplace(item.id, items_.size());
    items_.push_back(std::move(item));
}

const ItemDef* ItemDb::find(std::string_view id) const {
    const auto found = index_.find(id);
    return found == index_.end() ? nullptr : &items_[found->second];
}

int ItemDb::maxStack(std::string_view id) const {
    const ItemDef* item = find(id);
    return item ? item->maxStack : 1;
}

std::string_view ItemDb::name(std::string_view id) const {
    const ItemDef* item = find(id);
    return item ? std::string_view(item->name) : id;
}

int ItemDb::iconLayer(std::string_view id) const {
    const ItemDef* item = find(id);
    return item ? item->iconLayer : unknownIconLayer();
}

std::vector<Rgba8> ItemDb::iconPixels() const {
    constexpr std::size_t kPixels = kIconSize * kIconSize;
    std::vector<Rgba8> pixels((items_.size() + 1) * kPixels, kClear);
    for (std::size_t i = 0; i < items_.size(); ++i) {
        std::copy(items_[i].icon.begin(), items_[i].icon.end(), pixels.begin() + static_cast<std::ptrdiff_t>(i * kPixels));
    }
    Rgba8* unknown = pixels.data() + items_.size() * kPixels;
    for (int y = 0; y < kIconSize; ++y) {
        for (int x = 0; x < kIconSize; ++x) {
            const char c = kUnknownIcon[y][x];
            const Pal pal = c == 'b' ? Pal::Black : (c == 'l' ? Pal::LavenderLight : Pal::Violet);
            if (c != '.') unknown[y * kIconSize + x] = engine::toRgba8(color(pal));
        }
    }
    return pixels;
}

void outlineIcon(IconPixels& icon) {
    const Rgba8 ink = engine::toRgba8(color(Pal::Black));
    const IconPixels source = icon;
    const auto opaque = [&](int x, int y) {
        return x >= 0 && y >= 0 && x < kIconSize && y < kIconSize &&
               source[static_cast<std::size_t>(y * kIconSize + x)].a > 0;
    };
    for (int y = 0; y < kIconSize; ++y) {
        for (int x = 0; x < kIconSize; ++x) {
            if (opaque(x, y)) continue;
            if (opaque(x - 1, y) || opaque(x + 1, y) || opaque(x, y - 1) || opaque(x, y + 1)) {
                icon[static_cast<std::size_t>(y * kIconSize + x)] = ink;
            }
        }
    }
}

bool Items::load(const std::string& itemsPath, const std::string& lootPath) {
    const std::optional<std::string> itemsText = engine::readTextFile(itemsPath);
    const std::optional<std::string> lootText = engine::readTextFile(lootPath);
    if (!itemsText || !lootText) return false;

    ItemDb db;
    LootTables loot;
    std::vector<std::string> errors;
    if (!ItemDb::parse(*itemsText, db, errors)) {
        for (const std::string& e : errors) engine::logError("%s %s", itemsPath.c_str(), e.c_str());
    }
    std::vector<std::string> lootErrors;
    if (!LootTables::parse(*lootText, loot, lootErrors) || !loot.validate(db, lootErrors)) {
        for (const std::string& e : lootErrors) engine::logError("%s %s", lootPath.c_str(), e.c_str());
    }
    if (!errors.empty() || !lootErrors.empty()) {
        engine::logError("items not reloaded: fix the errors above and press F5");
        return false;
    }
    if (db.size() == 0) {
        engine::logError("%s defines no items", itemsPath.c_str());
        return false;
    }
    const std::vector<Rgba8> pixels = db.iconPixels();
    icons_.upload(kIconSize, static_cast<int>(db.size()) + 1, pixels.data(), engine::TextureFilter::Pixel);
    engine::logInfo("items: %d items, %d loot tables", static_cast<int>(db.size()), static_cast<int>(loot.size()));
    db_ = std::move(db);
    loot_ = std::move(loot);
    return true;
}

}  // namespace rpg
