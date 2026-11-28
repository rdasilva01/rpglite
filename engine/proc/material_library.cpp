#include "engine/proc/material_library.h"

#include <charconv>
#include <cstdio>
#include <cstring>

namespace engine {
namespace {

constexpr int kMaxPaletteColors = 8;

std::vector<std::string_view> splitWords(std::string_view line) {
    std::vector<std::string_view> words;
    std::size_t i = 0;
    while (i < line.size()) {
        while (i < line.size() && (line[i] == ' ' || line[i] == '\t' || line[i] == '\r')) ++i;
        const std::size_t start = i;
        while (i < line.size() && line[i] != ' ' && line[i] != '\t' && line[i] != '\r') ++i;
        if (i > start) words.push_back(line.substr(start, i - start));
    }
    return words;
}

std::optional<float> parseFloat(std::string_view text) {
    float value = 0.0f;
    const auto [end, ec] = std::from_chars(text.data(), text.data() + text.size(), value);
    if (ec != std::errc() || end != text.data() + text.size()) {
        return std::nullopt;
    }
    return value;
}

std::optional<int> parseInt(std::string_view text) {
    int value = 0;
    const auto [end, ec] = std::from_chars(text.data(), text.data() + text.size(), value);
    if (ec != std::errc() || end != text.data() + text.size()) {
        return std::nullopt;
    }
    return value;
}

std::optional<float> parseDirection(std::string_view text) {
    if (text == "h") return static_cast<float>(PatternDir::Horizontal);
    if (text == "v") return static_cast<float>(PatternDir::Vertical);
    if (text == "/") return static_cast<float>(PatternDir::Slash);
    if (text == "\\") return static_cast<float>(PatternDir::Backslash);
    return std::nullopt;
}

std::string patternNames() {
    std::string names;
    for (int i = 0; i < kPatternKindCount; ++i) {
        names += (i ? " " : "");
        names += patternInfo(static_cast<PatternKind>(i)).name;
    }
    return names;
}

class Parser {
public:
    Parser(const ColorResolver& resolveColor, MaterialLibrary& out, std::vector<std::string>& errors)
        : resolveColor_(resolveColor), out_(out), errors_(errors) {}

    void parseLine(int lineNumber, std::string_view line) {
        line_ = lineNumber;
        if (const std::size_t hash = line.find('#'); hash != std::string_view::npos) {
            line = line.substr(0, hash);
        }
        const std::vector<std::string_view> words = splitWords(line);
        if (words.empty()) {
            return;
        }
        if (words[0] == "size") {
            parseSize(words);
        } else if (words[0] == "palette") {
            parsePalette(words);
        } else if (words[0] == "material") {
            parseMaterial(words);
        } else if (!current_) {
            error("expected 'size', 'palette' or 'material', got '" + std::string(words[0]) + "'");
        } else if (words[0] == "fill") {
            parseFill(words);
        } else {
            parseLayer(words);
        }
    }

private:
    void error(const std::string& message) {
        errors_.push_back("line " + std::to_string(line_) + ": " + message);
    }

    void parseSize(const std::vector<std::string_view>& words) {
        const std::optional<int> size = words.size() == 2 ? parseInt(words[1]) : std::nullopt;
        if (!size || *size < 4 || *size > 256) {
            error("expected 'size <4..256>'");
            return;
        }
        out_.tileSize = *size;
    }

    void parsePalette(const std::vector<std::string_view>& words) {
        current_ = nullptr;
        if (words.size() < 3 || words.size() > 2 + kMaxPaletteColors) {
            error("expected 'palette <name> <color> ...' with 1 to 8 colors");
            return;
        }
        if (findPalette(words[1])) {
            error("palette '" + std::string(words[1]) + "' is defined twice");
            return;
        }
        NamedPalette palette;
        palette.name = std::string(words[1]);
        for (std::size_t i = 2; i < words.size(); ++i) {
            const std::optional<Rgb8> color = resolveColor_(words[i]);
            if (!color) {
                error("unknown color '" + std::string(words[i]) + "' (see game/palette.h)");
                return;
            }
            palette.colorNames.emplace_back(words[i]);
            palette.colors.push_back(*color);
        }
        out_.palettes.push_back(std::move(palette));
    }

    void parseMaterial(const std::vector<std::string_view>& words) {
        current_ = nullptr;
        if (words.size() != 3) {
            error("expected 'material <name> <palette>'");
            return;
        }
        for (const TextureRecipe& existing : out_.materials) {
            if (existing.name == words[1]) {
                error("material '" + std::string(words[1]) + "' is defined twice");
                return;
            }
        }
        const NamedPalette* palette = findPalette(words[2]);
        if (!palette) {
            error("unknown palette '" + std::string(words[2]) + "' (define palettes before materials)");
            return;
        }
        TextureRecipe recipe;
        recipe.name = std::string(words[1]);
        recipe.paletteName = palette->name;
        recipe.palette = palette->colors;
        out_.materials.push_back(std::move(recipe));
        current_ = &out_.materials.back();
    }

    void parseFill(const std::vector<std::string_view>& words) {
        const std::optional<int> slot = words.size() == 2 ? parseSlot(words[1]) : std::nullopt;
        if (!slot) {
            if (words.size() != 2) error("expected 'fill <slot>'");
            return;
        }
        RecipeLayer layer;
        layer.pattern = defaultPattern(PatternKind::Solid);
        layer.rules.push_back({PaintRule::When::All, 0.0f, static_cast<std::uint8_t>(*slot)});
        current_->layers.push_back(std::move(layer));
    }

    // <pattern> [key=value ...] | <rule> ...
    void parseLayer(const std::vector<std::string_view>& words) {
        const std::optional<PatternKind> kind = findPattern(words[0]);
        if (!kind) {
            error("unknown pattern '" + std::string(words[0]) + "' (patterns: " + patternNames() + ")");
            return;
        }
        RecipeLayer layer;
        layer.pattern = defaultPattern(*kind);
        std::size_t i = 1;
        for (; i < words.size() && words[i] != "|"; ++i) {
            if (!parseParam(layer.pattern, words[i])) return;
        }
        if (i == words.size()) {
            error("missing '| <rules>' (for example '| ink:3')");
            return;
        }
        for (++i; i < words.size(); ++i) {
            const std::optional<PaintRule> rule = parseRule(words[i]);
            if (!rule) return;
            layer.rules.push_back(*rule);
        }
        if (layer.rules.empty()) {
            error("no rules after '|'");
            return;
        }
        current_->layers.push_back(std::move(layer));
    }

    bool parseParam(Pattern& pattern, std::string_view word) {
        const std::size_t eq = word.find('=');
        if (eq == std::string_view::npos) {
            error("expected key=value, got '" + std::string(word) + "'");
            return false;
        }
        const std::string_view key = word.substr(0, eq);
        const std::string_view value = word.substr(eq + 1);
        if (key == "seed") {
            const std::optional<int> seed = parseInt(value);
            if (!seed) {
                error("seed must be a whole number");
                return false;
            }
            pattern.seed = static_cast<std::uint32_t>(*seed);
            return true;
        }
        const PatternInfo& info = patternInfo(pattern.kind);
        for (int p = 0; p < kMaxPatternParams; ++p) {
            if (info.params[p].name && key == info.params[p].name) {
                const std::optional<float> number = key == "dir" ? parseDirection(value) : parseFloat(value);
                if (!number) {
                    error("bad value for " + std::string(key) +
                          (key == "dir" ? " (use h, v, / or \\)" : " (expected a number)"));
                    return false;
                }
                pattern.params[p] = *number;
                return true;
            }
        }
        std::string known;
        for (const PatternParam& param : info.params) {
            if (param.name) known += std::string(" ") + param.name;
        }
        error("'" + std::string(info.name) + "' has no parameter '" + std::string(key) + "' (has:" + known +
              " seed)");
        return false;
    }

    // all:N  ink:N  gap:N  v<0.3:N  v>0.7:N
    std::optional<PaintRule> parseRule(std::string_view word) {
        const std::size_t colon = word.rfind(':');
        if (colon == std::string_view::npos) {
            error("expected rule like ink:3, got '" + std::string(word) + "'");
            return std::nullopt;
        }
        const std::optional<int> slot = parseSlot(word.substr(colon + 1));
        if (!slot) return std::nullopt;
        const std::string_view condition = word.substr(0, colon);

        PaintRule rule;
        rule.slot = static_cast<std::uint8_t>(*slot);
        if (condition == "all") {
            rule.when = PaintRule::When::All;
        } else if (condition == "ink") {
            rule.when = PaintRule::When::Ink;
        } else if (condition == "gap") {
            rule.when = PaintRule::When::Gap;
        } else if (condition.size() > 2 && condition[0] == 'v' && (condition[1] == '<' || condition[1] == '>')) {
            const std::optional<float> threshold = parseFloat(condition.substr(2));
            if (!threshold) {
                error("bad threshold in '" + std::string(word) + "'");
                return std::nullopt;
            }
            rule.when = condition[1] == '<' ? PaintRule::When::Below : PaintRule::When::Above;
            rule.threshold = *threshold;
        } else {
            error("unknown rule '" + std::string(condition) + "' (use all, ink, gap, v<X or v>X)");
            return std::nullopt;
        }
        return rule;
    }

    std::optional<int> parseSlot(std::string_view text) {
        const std::optional<int> slot = parseInt(text);
        const int count = static_cast<int>(current_->palette.size());
        if (!slot || *slot < 0 || *slot >= count) {
            error("slot '" + std::string(text) + "' is out of range: palette '" + current_->paletteName + "' has " +
                  std::to_string(count) + " colors (slots 0.." + std::to_string(count - 1) + ")");
            return std::nullopt;
        }
        return slot;
    }

    const NamedPalette* findPalette(std::string_view name) const {
        for (const NamedPalette& palette : out_.palettes) {
            if (palette.name == name) return &palette;
        }
        return nullptr;
    }

    const ColorResolver& resolveColor_;
    MaterialLibrary& out_;
    std::vector<std::string>& errors_;
    TextureRecipe* current_ = nullptr;  // points into out_.materials; only the last one is ever current
    int line_ = 0;
};

}  // namespace

bool parseMaterialLibrary(std::string_view text, const ColorResolver& resolveColor, MaterialLibrary& out,
                          std::vector<std::string>& errors) {
    out = MaterialLibrary{};
    const std::size_t errorsBefore = errors.size();
    Parser parser(resolveColor, out, errors);
    int lineNumber = 0;
    std::size_t start = 0;
    while (start <= text.size()) {
        std::size_t end = text.find('\n', start);
        if (end == std::string_view::npos) end = text.size();
        parser.parseLine(++lineNumber, text.substr(start, end - start));
        start = end + 1;
    }
    return errors.size() == errorsBefore;
}

std::string describePattern(const Pattern& pattern) {
    const PatternInfo& info = patternInfo(pattern.kind);
    std::string text = info.name;
    for (int i = 0; i < kMaxPatternParams; ++i) {
        if (!info.params[i].name) continue;
        char value[32];
        if (std::strcmp(info.params[i].name, "dir") == 0) {
            static constexpr const char* kDirs[] = {"h", "v", "/", "\\"};
            std::snprintf(value, sizeof(value), "%s", kDirs[static_cast<int>(pattern.params[i]) & 3]);
        } else {
            std::snprintf(value, sizeof(value), "%g", static_cast<double>(pattern.params[i]));
        }
        text += std::string(" ") + info.params[i].name + "=" + value;
    }
    return text;
}

}  // namespace engine
