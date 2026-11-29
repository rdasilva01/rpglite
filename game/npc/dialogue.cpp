#include "game/npc/dialogue.h"

#include <algorithm>

#include "engine/core/text.h"
#include "engine/math/hash.h"

namespace rpg {
namespace {

constexpr std::string_view kPlaceholders[] = {"name", "settlement", "kind", "role", "goods"};

}  // namespace

bool DialogueDb::parse(std::string_view text, DialogueDb& out, std::vector<std::string>& errors) {
    out = DialogueDb{};
    const std::size_t before = errors.size();
    RoleLines* current = nullptr;
    engine::forEachLine(text, [&](int number, std::string_view raw) {
        const auto error = [&](const std::string& message) {
            errors.push_back("line " + std::to_string(number) + ": " + message);
        };
        const std::string_view line = engine::trim(engine::stripComment(raw));
        if (line.empty()) return;
        const std::vector<std::string_view> words = engine::splitWords(line);
        const std::string_view key = words[0];
        const std::string_view rest = engine::trim(line.substr(key.size()));
        if (key == "role") {
            current = nullptr;
            if (words.size() != 2) return error("expected 'role <id>'");
            const std::string id(words[1]);
            if (out.roles_.contains(id)) return error("role '" + id + "' is defined twice");
            current = &out.roles_[id];
            return;
        }
        if (key != "first" && key != "line") return error("unknown key '" + std::string(key) + "' (role first line)");
        if (!current) return error("'" + std::string(key) + "' before any 'role'");
        if (rest.empty()) return error("expected '" + std::string(key) + " <text>'");
        // Placeholders must be known ones, and braces must close.
        for (std::size_t open = rest.find('{'); open != std::string_view::npos; open = rest.find('{', open + 1)) {
            const std::size_t close = rest.find('}', open);
            if (close == std::string_view::npos) return error("'{' without '}'");
            const std::string_view name = rest.substr(open + 1, close - open - 1);
            bool known = false;
            for (const std::string_view p : kPlaceholders) known = known || p == name;
            if (!known) return error("unknown placeholder '{" + std::string(name) + "}' (name settlement kind role goods)");
        }
        (key == "first" ? current->first : current->lines).emplace_back(rest);
    });
    return errors.size() == before;
}

const RoleLines* DialogueDb::role(std::string_view id) const {
    const auto found = roles_.find(std::string(id));
    return found == roles_.end() ? nullptr : &found->second;
}

std::string DialogueDb::line(std::string_view roleId, std::uint64_t villager, int talk, const DialogueVars& vars) const {
    const RoleLines* own = role(roleId);
    const RoleLines* any = role("any");
    const std::uint32_t h = engine::hashCombine(static_cast<std::uint32_t>(villager), static_cast<std::uint32_t>(villager >> 32));
    if (talk <= 0) {
        const RoleLines* source = own && !own->first.empty() ? own : (any && !any->first.empty() ? any : nullptr);
        if (source) return fillLine(source->first[h % source->first.size()], vars);
    }
    // The role's lines, then the shared ones, as one ring.
    const std::size_t ownCount = own ? own->lines.size() : 0;
    const std::size_t anyCount = any && any != own ? any->lines.size() : 0;
    const std::size_t total = ownCount + anyCount;
    if (total == 0) return {};
    const std::size_t index = (engine::hash32(h) + static_cast<std::size_t>(std::max(talk - 1, 0))) % total;
    return fillLine(index < ownCount ? own->lines[index] : any->lines[index - ownCount], vars);
}

std::string DialogueDb::pick(std::string_view roleId, std::uint32_t seed, const DialogueVars& vars) const {
    const RoleLines* own = role(roleId);
    if (!own) return {};
    const std::vector<std::string>& from = own->lines.empty() ? own->first : own->lines;
    if (from.empty()) return {};
    return fillLine(from[engine::hash32(seed) % from.size()], vars);
}

std::string fillLine(std::string_view text, const DialogueVars& vars) {
    std::string out;
    out.reserve(text.size() + 16);
    std::size_t i = 0;
    while (i < text.size()) {
        const std::size_t open = text.find('{', i);
        if (open == std::string_view::npos) {
            out += text.substr(i);
            break;
        }
        const std::size_t close = text.find('}', open);
        if (close == std::string_view::npos) {
            out += text.substr(i);
            break;
        }
        out += text.substr(i, open - i);
        const std::string_view name = text.substr(open + 1, close - open - 1);
        if (name == "name") {
            out += vars.name;
        } else if (name == "settlement") {
            out += vars.settlement;
        } else if (name == "kind") {
            out += vars.kind;
        } else if (name == "role") {
            out += vars.role;
        } else if (name == "goods") {
            out += vars.goods;
        } else {
            out += text.substr(open, close - open + 1);
        }
        i = close + 1;
    }
    return out;
}

}  // namespace rpg
